/*
 * bench_client.c — OctoFS benchmark client
 *
 * Sends a configurable number of operations (read, write, or mixed)
 * against a running OctoFS server and records per-request latency.
 * Output is CSV on stdout: op_num,op_type,latency_us,status
 *
 * Usage:
 *   bench_client <host> <port> <mode> <num_ops> [data_size]
 *
 *   mode: read | write | mixed | setup
 *   data_size: bytes per write (default 4096, max 4096)
 *
 * The "setup" mode creates <num_ops> files named f_0 .. f_N-1
 * and writes data_size bytes to each.  Run it once before read
 * or mixed benchmarks so the files exist.
 *
 * Build:
 *   gcc -O2 -Wall -Wextra -Isrc -o bench_client benchmarks/bench_client.c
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

/* ---- helpers ---------------------------------------------------- */

static uint64_t next_req_id = 1;

static int64_t now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000LL + ts.tv_nsec / 1000;
}

static int do_connect(const char *host, uint16_t port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, host, &addr.sin_addr) != 1) {
        close(fd);
        return -1;
    }
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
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
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static int recv_all(int fd, void *buf, size_t len)
{
    char *p = buf;
    while (len > 0) {
        ssize_t n = recv(fd, p, len, MSG_WAITALL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Send a request and receive the response.  Returns the status code,
 * or -1 on network error.  resp_payload must hold OCTOFS_MAX_PAYLOAD. */
static int rpc(int fd, uint32_t op, const void *payload, uint32_t plen,
               void *resp_payload, uint32_t *resp_len)
{
    struct octofs_req_hdr req = { next_req_id++, op, plen };
    if (send_all(fd, &req, sizeof(req)) < 0) return -1;
    if (plen > 0 && send_all(fd, payload, plen) < 0) return -1;

    struct octofs_resp_hdr resp;
    if (recv_all(fd, &resp, sizeof(resp)) < 0) return -1;
    if (resp.payload_len > OCTOFS_MAX_PAYLOAD) return -1;
    if (resp.payload_len > 0) {
        if (recv_all(fd, resp_payload, resp.payload_len) < 0) return -1;
    }
    if (resp_len) *resp_len = resp.payload_len;
    return (int)resp.status;
}

/* ---- high-level ops --------------------------------------------- */

static int do_create(int fd, uint32_t dir_ino, uint32_t dir_gen,
                     const char *name, fhandle_t *out)
{
    size_t nlen = strlen(name);
    char buf[sizeof(struct octofs_create_req) + MAX_FILENAME];
    struct octofs_create_req *c = (void *)buf;
    c->dir.ino = dir_ino;
    c->dir.gen = dir_gen;
    c->name_len = (uint32_t)nlen;
    memcpy(buf + sizeof(*c), name, nlen);

    char resp[OCTOFS_MAX_PAYLOAD];
    int rc = rpc(fd, OCTOFS_CREATE, buf, (uint32_t)(sizeof(*c) + nlen),
                 resp, NULL);
    if (rc == 0 && out)
        memcpy(out, resp, sizeof(*out));
    return rc;
}

static int do_lookup(int fd, uint32_t dir_ino, uint32_t dir_gen,
                     const char *name, fhandle_t *out)
{
    size_t nlen = strlen(name);
    char buf[sizeof(struct octofs_lookup_req) + MAX_FILENAME];
    struct octofs_lookup_req *l = (void *)buf;
    l->dir.ino = dir_ino;
    l->dir.gen = dir_gen;
    l->name_len = (uint32_t)nlen;
    memcpy(buf + sizeof(*l), name, nlen);

    char resp[OCTOFS_MAX_PAYLOAD];
    int rc = rpc(fd, OCTOFS_LOOKUP, buf, (uint32_t)(sizeof(*l) + nlen),
                 resp, NULL);
    if (rc == 0 && out)
        memcpy(out, resp, sizeof(*out));
    return rc;
}

static int do_write(int fd, const fhandle_t *fh, uint64_t offset,
                    const void *data, uint32_t len)
{
    char buf[sizeof(struct octofs_write_req) + BLOCK_SIZE];
    struct octofs_write_req *w = (void *)buf;
    w->fh = *fh;
    w->offset = offset;
    w->length = len;
    w->pad = 0;
    memcpy(buf + sizeof(*w), data, len);

    char resp[OCTOFS_MAX_PAYLOAD];
    return rpc(fd, OCTOFS_WRITE, buf, (uint32_t)(sizeof(*w) + len),
               resp, NULL);
}

static int do_read(int fd, const fhandle_t *fh, uint64_t offset,
                   uint32_t len)
{
    struct octofs_read_req r = { *fh, offset, len, 0 };
    char resp[OCTOFS_MAX_PAYLOAD];
    return rpc(fd, OCTOFS_READ, &r, sizeof(r), resp, NULL);
}

/* ---- main ------------------------------------------------------- */

static void usage(const char *prog)
{
    fprintf(stderr,
        "Usage: %s <host> <port> <mode> <num_ops> [data_size]\n"
        "  mode: setup | read | write | mixed\n"
        "  data_size: bytes per write, default 4096, max 4096\n",
        prog);
    exit(1);
}

int main(int argc, char *argv[])
{
    if (argc < 5 || argc > 6)
        usage(argv[0]);

    const char *host = argv[1];
    uint16_t port = (uint16_t)atoi(argv[2]);
    const char *mode = argv[3];
    int num_ops = atoi(argv[4]);
    int data_size = (argc > 5) ? atoi(argv[5]) : BLOCK_SIZE;

    if (num_ops <= 0 || data_size <= 0 || data_size > BLOCK_SIZE) {
        fprintf(stderr, "error: invalid num_ops or data_size\n");
        return 1;
    }

    int fd = do_connect(host, port);
    if (fd < 0) {
        perror("connect");
        return 1;
    }

    /* Fill a data buffer with a repeating pattern. */
    char data[BLOCK_SIZE];
    memset(data, 'A', sizeof(data));

    /* ---- setup mode: create files and write initial data -------- */
    if (strcmp(mode, "setup") == 0) {
        fprintf(stderr, "setup: creating %d files with %d bytes each\n",
                num_ops, data_size);
        for (int i = 0; i < num_ops; i++) {
            char name[64];
            snprintf(name, sizeof(name), "f_%d", i);
            fhandle_t fh;
            int rc = do_create(fd, ROOT_INODE, ROOT_GEN, name, &fh);
            if (rc != 0) {
                /* File may already exist from a previous setup run;
                 * try lookup instead. */
                rc = do_lookup(fd, ROOT_INODE, ROOT_GEN, name, &fh);
                if (rc != 0) {
                    fprintf(stderr, "setup: cannot create/lookup %s "
                            "(status %d)\n", name, rc);
                    close(fd);
                    return 1;
                }
            }
            rc = do_write(fd, &fh, 0, data, (uint32_t)data_size);
            if (rc != 0) {
                fprintf(stderr, "setup: write to %s failed (status %d)\n",
                        name, rc);
                close(fd);
                return 1;
            }
        }
        fprintf(stderr, "setup: done\n");
        close(fd);
        return 0;
    }

    /* ---- benchmark modes ---------------------------------------- */
    int do_reads = (strcmp(mode, "read") == 0 || strcmp(mode, "mixed") == 0);
    int do_writes = (strcmp(mode, "write") == 0 || strcmp(mode, "mixed") == 0);

    if (!do_reads && !do_writes) {
        fprintf(stderr, "error: unknown mode '%s'\n", mode);
        usage(argv[0]);
    }

    /* Resolve file handles up front so lookup cost is not measured. */
    int num_files = num_ops < 256 ? num_ops : 256;
    fhandle_t *handles = calloc((size_t)num_files, sizeof(fhandle_t));
    if (!handles) { perror("calloc"); return 1; }

    for (int i = 0; i < num_files; i++) {
        char name[64];
        snprintf(name, sizeof(name), "f_%d", i);
        int rc = do_lookup(fd, ROOT_INODE, ROOT_GEN, name, &handles[i]);
        if (rc != 0) {
            fprintf(stderr, "error: lookup f_%d failed (status %d). "
                    "Run setup first.\n", i, rc);
            close(fd);
            return 1;
        }
    }

    /* CSV header */
    printf("op_num,op_type,latency_us,status\n");

    int64_t t_start = now_us();

    for (int i = 0; i < num_ops; i++) {
        int fi = i % num_files;
        int is_write;

        if (do_reads && do_writes)
            is_write = (i % 2 == 0);  /* alternate read/write */
        else
            is_write = do_writes;

        int64_t t0 = now_us();
        int rc;

        if (is_write) {
            /* Write data_size bytes at offset 0 */
            rc = do_write(fd, &handles[fi], 0, data, (uint32_t)data_size);
        } else {
            /* Read data_size bytes from offset 0 */
            rc = do_read(fd, &handles[fi], 0, (uint32_t)data_size);
        }

        int64_t t1 = now_us();
        printf("%d,%s,%lld,%d\n", i, is_write ? "write" : "read",
               (long long)(t1 - t0), rc);
    }

    int64_t t_end = now_us();
    double elapsed_s = (double)(t_end - t_start) / 1e6;
    double ops_sec = (double)num_ops / elapsed_s;

    fprintf(stderr, "bench: %d ops in %.3f s = %.1f ops/sec "
            "(mode=%s, data_size=%d)\n",
            num_ops, elapsed_s, ops_sec, mode, data_size);

    free(handles);
    close(fd);
    return 0;
}
