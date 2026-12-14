#define _GNU_SOURCE

#include "octofs.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/*
 * octofs-client — a short-lived RPC client for OctoFS.
 *
 * One invocation performs one filesystem operation against a running server
 * (`octofs baseline ...` or `octofs server ...`).  File and directory handles
 * are passed on the command line as inode + generation numbers, and the
 * results are printed as parseable `key=value` lines so commands can be
 * chained through a shell script.
 *
 * The client owns its own request/response framing: it shares only the wire
 * structs from `octofs_proto.h` with the server, not the server's blocking
 * helpers.  Every response is checked against the request id it was sent with,
 * which is what exercises the server's duplicate-reply-cache echo.
 */

#define DEFAULT_PORT 0   /* no default; host:port are required */

static uint64_t g_next_req_id = 1;

/* ---- CLI usage -------------------------------------------------- */

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage:\n"
            "  %s <host> <port> create <dir_ino> <dir_gen> <name>\n"
            "  %s <host> <port> lookup <dir_ino> <dir_gen> <name>\n"
            "  %s <host> <port> read   <ino> <gen> <offset> <length>\n"
            "  %s <host> <port> write  <ino> <gen> <offset> <data>\n"
            "  %s <host> <port> stat   <ino> <gen>\n"
            "  %s <host> <port> ping\n",
            prog, prog, prog, prog, prog, prog);
    exit(1);
}

/* ---- small number parsing --------------------------------------- */

static int parse_u64(const char *s, uint64_t *out)
{
    char *end;
    errno = 0;
    unsigned long long v = strtoull(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0')
        return -1;
    *out = (uint64_t)v;
    return 0;
}

static int parse_u32(const char *s, uint32_t *out)
{
    uint64_t v;
    if (parse_u64(s, &v) < 0 || v > UINT32_MAX)
        return -1;
    *out = (uint32_t)v;
    return 0;
}

/* ---- transport -------------------------------------------------- */

static int client_connect(const char *host, uint16_t port)
{
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    char portstr[16];
    snprintf(portstr, sizeof(portstr), "%u", port);

    struct addrinfo *res = NULL;
    int rc = getaddrinfo(host, portstr, &hints, &res);
    if (rc != 0) {
        fprintf(stderr, "getaddrinfo: %s\n", gai_strerror(rc));
        return -1;
    }

    int fd = -1;
    for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0)
        perror("connect");
    return fd;
}

/* Write exactly 'len' bytes, looping over partial writes. */
static int send_all(int fd, const void *buf, size_t len)
{
    const char *p = (const char *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t n = send(fd, p + off, len - off, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

/* Read exactly 'len' bytes, looping over partial reads. */
static int recv_all(int fd, void *buf, size_t len)
{
    char *p = (char *)buf;
    size_t off = 0;
    while (off < len) {
        ssize_t n = recv(fd, p + off, len - off, 0);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;   /* server closed the connection */
        off += (size_t)n;
    }
    return 0;
}

/*
 * Perform one round trip: send a request with the given op and payload, then
 * receive and return the response.  Fails if the echoed request id does not
 * match (an out-of-order or stale reply).
 */
static int client_call(int fd, uint32_t op, const void *payload,
                       uint32_t payload_len,
                       struct octofs_resp_hdr *resp, void *resp_payload,
                       size_t resp_cap)
{
    uint64_t req_id = g_next_req_id++;
    struct octofs_req_hdr hdr;
    hdr.req_id = req_id;
    hdr.op = op;
    hdr.payload_len = payload_len;

    if (payload_len > OCTOFS_MAX_PAYLOAD)
        return -1;

    /* Send header + payload as one write to avoid a Nagle stall. */
    char frame[sizeof(struct octofs_req_hdr) + OCTOFS_MAX_PAYLOAD];
    memcpy(frame, &hdr, sizeof(hdr));
    if (payload_len > 0)
        memcpy(frame + sizeof(hdr), payload, payload_len);
    if (send_all(fd, frame, sizeof(hdr) + payload_len) < 0)
        return -1;

    if (recv_all(fd, resp, sizeof(*resp)) < 0)
        return -1;

    if (resp->req_id != req_id) {
        fprintf(stderr, "client: reply req_id %llu != sent %llu\n",
                (unsigned long long)resp->req_id,
                (unsigned long long)req_id);
        return -1;
    }

    if (resp->payload_len > resp_cap)
        return -1;
    if (resp->payload_len > 0 &&
        recv_all(fd, resp_payload, resp->payload_len) < 0)
        return -1;

    return 0;
}

/* ---- status names ----------------------------------------------- */

static const char *status_name(uint32_t status)
{
    switch (status) {
    case OCTOFS_OK:        return "OK";
    case OCTOFS_ENOTFOUND: return "ENOTFOUND";
    case OCTOFS_EIO:       return "EIO";
    case OCTOFS_ENOSPACE:  return "ENOSPACE";
    case OCTOFS_EINVAL:    return "EINVAL";
    case OCTOFS_ESTALE:    return "ESTALE";
    case OCTOFS_ENOTDIR:   return "ENOTDIR";
    case OCTOFS_EISDIR:    return "EISDIR";
    default:               return "UNKNOWN";
    }
}

/* ---- operations ------------------------------------------------- */

static int op_create(int fd, uint32_t dir_ino, uint32_t dir_gen,
                     const char *name)
{
    size_t name_len = strlen(name);
    if (name_len == 0 || name_len > MAX_FILENAME || strchr(name, '/') != NULL) {
        fprintf(stderr, "client: bad name\n");
        return 1;
    }

    struct {
        struct octofs_create_req req;
        char name[MAX_FILENAME];
    } buf;
    buf.req.dir.ino = dir_ino;
    buf.req.dir.gen = dir_gen;
    buf.req.name_len = (uint32_t)name_len;
    memcpy(buf.name, name, name_len);

    struct octofs_resp_hdr resp;
    struct octofs_create_resp out;
    if (client_call(fd, OCTOFS_CREATE, &buf, sizeof(buf.req) + name_len,
                    &resp, &out, sizeof(out)) < 0)
        return 1;

    printf("status=%s\n", status_name(resp.status));
    if (resp.status == OCTOFS_OK)
        printf("ino=%u gen=%u\n", out.fh.ino, out.fh.gen);
    return resp.status == OCTOFS_OK ? 0 : 1;
}

static int op_lookup(int fd, uint32_t dir_ino, uint32_t dir_gen,
                     const char *name)
{
    size_t name_len = strlen(name);
    if (name_len == 0 || name_len > MAX_FILENAME || strchr(name, '/') != NULL) {
        fprintf(stderr, "client: bad name\n");
        return 1;
    }

    struct {
        struct octofs_lookup_req req;
        char name[MAX_FILENAME];
    } buf;
    buf.req.dir.ino = dir_ino;
    buf.req.dir.gen = dir_gen;
    buf.req.name_len = (uint32_t)name_len;
    memcpy(buf.name, name, name_len);

    struct octofs_resp_hdr resp;
    struct octofs_lookup_resp out;
    if (client_call(fd, OCTOFS_LOOKUP, &buf, sizeof(buf.req) + name_len,
                    &resp, &out, sizeof(out)) < 0)
        return 1;

    printf("status=%s\n", status_name(resp.status));
    if (resp.status == OCTOFS_OK)
        printf("ino=%u gen=%u\n", out.fh.ino, out.fh.gen);
    return resp.status == OCTOFS_OK ? 0 : 1;
}

static int op_read(int fd, uint32_t ino, uint32_t gen, uint64_t offset,
                   uint32_t length)
{
    struct octofs_read_req req;
    req.fh.ino = ino;
    req.fh.gen = gen;
    req.offset = offset;
    req.length = length;
    req.pad = 0;

    char *data = malloc(length ? length : 1);
    if (data == NULL) {
        fprintf(stderr, "client: out of memory\n");
        return 1;
    }

    struct octofs_resp_hdr resp;
    int rc = client_call(fd, OCTOFS_READ, &req, sizeof(req),
                         &resp, data, length);
    if (rc < 0) {
        free(data);
        return 1;
    }

    /*
     * On success, print only the file data so the output can be piped or
     * compared directly.  On failure there is no data, so print the same
     * status line as the other operations (e.g. status=ESTALE for a stale
     * handle).
     */
    if (resp.status != OCTOFS_OK) {
        printf("status=%s\n", status_name(resp.status));
        free(data);
        return 1;
    }
    if (resp.payload_len > 0)
        fwrite(data, 1, resp.payload_len, stdout);
    free(data);
    return 0;
}

static int op_write(int fd, uint32_t ino, uint32_t gen, uint64_t offset,
                    const char *data)
{
    size_t len = strlen(data);
    if (len > OCTOFS_MAX_PAYLOAD - sizeof(struct octofs_write_req)) {
        fprintf(stderr, "client: write too large\n");
        return 1;
    }

    struct {
        struct octofs_write_req req;
        char data[OCTOFS_MAX_PAYLOAD];
    } buf;
    buf.req.fh.ino = ino;
    buf.req.fh.gen = gen;
    buf.req.offset = offset;
    buf.req.length = (uint32_t)len;
    buf.req.pad = 0;
    memcpy(buf.data, data, len);

    struct octofs_resp_hdr resp;
    struct octofs_write_resp out;
    if (client_call(fd, OCTOFS_WRITE, &buf, sizeof(buf.req) + len,
                    &resp, &out, sizeof(out)) < 0)
        return 1;

    (void)out.pad;
    printf("status=%s\n", status_name(resp.status));
    if (resp.status == OCTOFS_OK)
        printf("bytes_written=%u\n", out.bytes_written);
    return resp.status == OCTOFS_OK ? 0 : 1;
}

static int op_stat(int fd, uint32_t ino, uint32_t gen)
{
    struct octofs_stat_req req;
    req.fh.ino = ino;
    req.fh.gen = gen;

    struct octofs_resp_hdr resp;
    struct octofs_stat_resp out;
    if (client_call(fd, OCTOFS_STAT, &req, sizeof(req),
                    &resp, &out, sizeof(out)) < 0)
        return 1;

    printf("status=%s\n", status_name(resp.status));
    if (resp.status == OCTOFS_OK) {
        printf("type=%u perms=%o link_count=%u size=%llu\n",
               out.type, out.permissions, out.link_count,
               (unsigned long long)out.size);
        printf("atime=%lld mtime=%lld ctime=%lld\n",
               (long long)out.atime, (long long)out.mtime,
               (long long)out.ctime);
    }
    return resp.status == OCTOFS_OK ? 0 : 1;
}

/* Convenience "liveness" probe: STAT the root handle. */
static int op_ping(int fd)
{
    return op_stat(fd, ROOT_INODE, ROOT_GEN);
}

/* ---- entry point ------------------------------------------------ */

int main(int argc, char *argv[])
{
    if (argc < 4)
        usage(argv[0]);

    const char *host = argv[1];

    uint64_t port64;
    if (parse_u64(argv[2], &port64) < 0 || port64 == 0 || port64 > UINT16_MAX) {
        fprintf(stderr, "bad port\n");
        return 1;
    }
    uint16_t port = (uint16_t)port64;

    const char *opname = argv[3];

    int fd = client_connect(host, port);
    if (fd < 0)
        return 1;

    int rc = 1;
    if (strcmp(opname, "ping") == 0) {
        if (argc != 4)
            usage(argv[0]);
        rc = op_ping(fd);

    } else if (strcmp(opname, "create") == 0 || strcmp(opname, "lookup") == 0) {
        if (argc != 7)
            usage(argv[0]);
        uint32_t dir_ino, dir_gen;
        if (parse_u32(argv[4], &dir_ino) < 0 || parse_u32(argv[5], &dir_gen) < 0) {
            fprintf(stderr, "bad handle\n");
            rc = 1;
        } else if (strcmp(opname, "create") == 0) {
            rc = op_create(fd, dir_ino, dir_gen, argv[6]);
        } else {
            rc = op_lookup(fd, dir_ino, dir_gen, argv[6]);
        }

    } else if (strcmp(opname, "read") == 0) {
        if (argc != 8)
            usage(argv[0]);
        uint32_t ino, gen, length;
        uint64_t offset;
        if (parse_u32(argv[4], &ino) < 0 || parse_u32(argv[5], &gen) < 0 ||
            parse_u64(argv[6], &offset) < 0 || parse_u32(argv[7], &length) < 0) {
            fprintf(stderr, "bad arguments\n");
        } else {
            rc = op_read(fd, ino, gen, offset, length);
        }

    } else if (strcmp(opname, "write") == 0) {
        if (argc != 8)
            usage(argv[0]);
        uint32_t ino, gen;
        uint64_t offset;
        if (parse_u32(argv[4], &ino) < 0 || parse_u32(argv[5], &gen) < 0 ||
            parse_u64(argv[6], &offset) < 0) {
            fprintf(stderr, "bad arguments\n");
        } else {
            rc = op_write(fd, ino, gen, offset, argv[7]);
        }

    } else if (strcmp(opname, "stat") == 0) {
        if (argc != 6)
            usage(argv[0]);
        uint32_t ino, gen;
        if (parse_u32(argv[4], &ino) < 0 || parse_u32(argv[5], &gen) < 0) {
            fprintf(stderr, "bad handle\n");
        } else {
            rc = op_stat(fd, ino, gen);
        }

    } else {
        usage(argv[0]);
    }

    close(fd);
    return rc;
}
