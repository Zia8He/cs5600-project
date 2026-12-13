/*
 * bench_client.c: OctoFS benchmark client.
 *
 * One closed-loop client on one TCP connection: it sends an operation,
 * waits for the reply, and immediately sends the next one.  Each
 * operation becomes one CSV row on stdout:
 *
 *     op,type,start_us,latency_us,status
 *
 * start_us is wall-clock time (CLOCK_REALTIME, microseconds) so rows can
 * be lined up with the fault-injection timestamp; latency_us is measured
 * with CLOCK_MONOTONIC.  A one-line summary is printed to stderr.
 *
 * Usage: bench_client [options] <host> <port>
 *   -m MODE   setup | read | write | mixed   (default: read)
 *   -f FILES  number of files f_0 .. f_<FILES-1> (default: 64)
 *   -s BYTES  bytes per read/write, 1..4096 (default: 4096)
 *   -n OPS    number of operations (default: 1000)
 *   -d SECS   run for SECS seconds instead of OPS operations
 *   -r        on a lost connection, reconnect and retry the operation
 *             (fault runs against a server that is restarted)
 *
 * "setup" creates the files and writes BYTES bytes to each one; run it
 * once on a fresh image before read, write or mixed, with the same -f.
 * The other modes look the files up first (not timed), then cycle through
 * them: read and write use offset 0, mixed alternates write and read.
 *
 * Exit status: 0 ok, 1 bad arguments or setup failure, 2 connection lost.
 */

#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "octofs_disk.h"
#include "octofs_proto.h"

#define HDR_SIZE sizeof(struct octofs_req_hdr)
#define RECONNECT_LIMIT_US (10 * 1000000LL)   /* -r gives up after 10 s */

static uint64_t next_req_id = 1;
static char resp_buf[OCTOFS_MAX_PAYLOAD];

static int64_t clock_us(clockid_t clk)
{
    struct timespec ts;
    clock_gettime(clk, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static int parse_int(const char *s, long min, long max, int *out)
{
    char *end;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v < min || v > max)
        return -1;
    *out = (int)v;
    return 0;
}

static int do_connect(const char *host, int port, int quiet)
{
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        fprintf(stderr, "bench: bad IPv4 address '%s'\n", host);
        return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return -1;
    }
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        if (!quiet)
            perror("connect");
        close(fd);
        return -1;
    }
    return fd;
}

static int send_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static int recv_all(int fd, void *buf, size_t len)
{
    char *p = buf;
    while (len > 0) {
        ssize_t n = recv(fd, p, len, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

/*
 * One round trip.  Header and payload go out in a single send() so each
 * request is one TCP segment.  Returns the server's status code (>= 0),
 * or -1 if the connection failed or the reply did not echo our req_id.
 */
static int rpc(int fd, uint32_t op, const void *payload, uint32_t plen)
{
    char frame[HDR_SIZE + OCTOFS_MAX_PAYLOAD];
    struct octofs_req_hdr req = { next_req_id++, op, plen };
    struct octofs_resp_hdr resp;

    if (plen > OCTOFS_MAX_PAYLOAD)
        return -1;
    memcpy(frame, &req, HDR_SIZE);
    memcpy(frame + HDR_SIZE, payload, plen);
    if (send_all(fd, frame, HDR_SIZE + plen) < 0 ||
        recv_all(fd, &resp, sizeof(resp)) < 0)
        return -1;
    if (resp.req_id != req.req_id || resp.payload_len > sizeof(resp_buf))
        return -1;
    if (resp.payload_len > 0 && recv_all(fd, resp_buf, resp.payload_len) < 0)
        return -1;
    return (int)resp.status;
}

/* LOOKUP and CREATE in the root directory (same payload layout). */
static int name_op(int fd, uint32_t op, const char *name, fhandle_t *out)
{
    char buf[sizeof(struct octofs_lookup_req) + MAX_FILENAME];
    struct octofs_lookup_req req;
    size_t nlen = strlen(name);

    req.dir.ino = ROOT_INODE;
    req.dir.gen = ROOT_GEN;
    req.name_len = (uint32_t)nlen;
    memcpy(buf, &req, sizeof(req));
    memcpy(buf + sizeof(req), name, nlen);

    int rc = rpc(fd, op, buf, (uint32_t)(sizeof(req) + nlen));
    if (rc == OCTOFS_OK)
        memcpy(out, resp_buf, sizeof(*out));
    return rc;
}

static int do_write(int fd, const fhandle_t *fh, const char *data,
                    uint32_t len)
{
    char buf[sizeof(struct octofs_write_req) + BLOCK_SIZE];
    struct octofs_write_req req = { *fh, 0, len, 0 };

    memcpy(buf, &req, sizeof(req));
    memcpy(buf + sizeof(req), data, len);
    return rpc(fd, OCTOFS_WRITE, buf, (uint32_t)(sizeof(req) + len));
}

static int do_read(int fd, const fhandle_t *fh, uint32_t len)
{
    struct octofs_read_req req = { *fh, 0, len, 0 };
    return rpc(fd, OCTOFS_READ, &req, sizeof(req));
}

static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s [-m setup|read|write|mixed] [-f files] [-s bytes]\n"
            "          [-n ops | -d seconds] [-r] <host> <port>\n", prog);
    exit(1);
}

int main(int argc, char *argv[])
{
    const char *mode = "read";
    int files = 64, size = BLOCK_SIZE, ops = 1000, secs = 0, port, opt;
    int reconnect = 0;

    while ((opt = getopt(argc, argv, "m:f:s:n:d:r")) != -1) {
        int bad = 0;
        switch (opt) {
        case 'm': mode = optarg; break;
        case 'f': bad = parse_int(optarg, 1, 100000, &files); break;
        case 's': bad = parse_int(optarg, 1, BLOCK_SIZE, &size); break;
        case 'n': bad = parse_int(optarg, 1, 100000000, &ops); break;
        case 'd': bad = parse_int(optarg, 1, 3600, &secs); break;
        case 'r': reconnect = 1; break;
        default:  bad = 1; break;
        }
        if (bad)
            usage(argv[0]);
    }
    if (argc - optind != 2 || parse_int(argv[optind + 1], 1, 65535, &port) < 0)
        usage(argv[0]);

    int is_setup = strcmp(mode, "setup") == 0;
    int reads = strcmp(mode, "read") == 0 || strcmp(mode, "mixed") == 0;
    int writes = strcmp(mode, "write") == 0 || strcmp(mode, "mixed") == 0;
    if (!is_setup && !reads && !writes)
        usage(argv[0]);

    const char *host = argv[optind];
    int fd = do_connect(host, port, 0);
    if (fd < 0)
        return 1;

    static char data[BLOCK_SIZE];
    memset(data, 'A', sizeof(data));

    fhandle_t *fh = calloc((size_t)files, sizeof(*fh));
    if (fh == NULL) {
        perror("calloc");
        return 1;
    }

    /* Create (setup) or look up (other modes) every file.  Not timed. */
    for (int i = 0; i < files; i++) {
        char name[32];
        snprintf(name, sizeof(name), "f_%d", i);
        int rc;
        if (is_setup) {
            rc = name_op(fd, OCTOFS_CREATE, name, &fh[i]);
            if (rc == OCTOFS_EINVAL)            /* already exists */
                rc = name_op(fd, OCTOFS_LOOKUP, name, &fh[i]);
            if (rc == OCTOFS_OK)
                rc = do_write(fd, &fh[i], data, (uint32_t)size);
        } else {
            rc = name_op(fd, OCTOFS_LOOKUP, name, &fh[i]);
        }
        if (rc != OCTOFS_OK) {
            fprintf(stderr, "bench: %s %s failed (status %d)%s\n",
                    is_setup ? "setup of" : "lookup of", name, rc,
                    is_setup ? "" : "; run setup with the same -f first");
            return 1;
        }
    }
    if (is_setup) {
        fprintf(stderr, "setup: %d files x %d bytes\n", files, size);
        free(fh);
        close(fd);
        return 0;
    }

    printf("op,type,start_us,latency_us,status\n");
    int64_t t_begin = clock_us(CLOCK_MONOTONIC);
    int64_t deadline = t_begin + (int64_t)secs * 1000000;
    int done = 0, errors = 0, lost = 0, reconnects = 0;
    const struct timespec retry_gap = { 0, 200 * 1000 };   /* 200 us */

    for (int i = 0;
         secs > 0 ? clock_us(CLOCK_MONOTONIC) < deadline : i < ops; i++) {
        int is_write = (reads && writes) ? (i % 2 == 0) : writes;
        const fhandle_t *h = &fh[i % files];

        int64_t wall = clock_us(CLOCK_REALTIME);
        int64_t t0 = clock_us(CLOCK_MONOTONIC);
        int rc = is_write ? do_write(fd, h, data, (uint32_t)size)
                          : do_read(fd, h, (uint32_t)size);
        if (rc < 0 && reconnect) {
            /*
             * The server is gone.  Reconnect and retry this operation
             * until it succeeds.  File handles stay valid across a server
             * restart (the protocol is stateless), so no new LOOKUP is
             * needed.  The row's latency then covers the whole outage.
             */
            int64_t give_up = clock_us(CLOCK_MONOTONIC) + RECONNECT_LIMIT_US;
            close(fd);
            fd = -1;
            while (rc < 0 && clock_us(CLOCK_MONOTONIC) < give_up) {
                if (fd < 0) {
                    fd = do_connect(host, port, 1);
                    if (fd < 0) {
                        nanosleep(&retry_gap, NULL);
                        continue;
                    }
                    reconnects++;
                }
                rc = is_write ? do_write(fd, h, data, (uint32_t)size)
                              : do_read(fd, h, (uint32_t)size);
                if (rc < 0) {
                    close(fd);
                    fd = -1;
                }
            }
        }
        int64_t lat = clock_us(CLOCK_MONOTONIC) - t0;

        if (rc < 0) {
            fprintf(stderr, "bench: connection lost at op %d\n", i);
            lost = 1;
            break;
        }
        printf("%d,%s,%lld,%lld,%d\n", i, is_write ? "write" : "read",
               (long long)wall, (long long)lat, rc);
        done++;
        errors += (rc != OCTOFS_OK);
    }

    double elapsed = (double)(clock_us(CLOCK_MONOTONIC) - t_begin) / 1e6;
    fprintf(stderr, "bench: %d ops in %.3f s = %.1f ops/sec "
            "(mode=%s size=%d files=%d errors=%d)",
            done, elapsed, elapsed > 0 ? done / elapsed : 0.0,
            mode, size, files, errors);
    if (reconnect)
        fprintf(stderr, " reconnects=%d", reconnects);
    fputc('\n', stderr);
    free(fh);
    if (fd >= 0)
        close(fd);
    return lost ? 2 : 0;
}
