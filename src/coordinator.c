#define _GNU_SOURCE

/*
 * coordinator.c: forks worker processes, routes client requests to them over
 * socketpairs, and recovers crashed or hung workers (respawn + shared reply cache).
 */

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "octofs.h"

#define MAX_WORKERS       16
#define MAX_CLIENTS       256
#define MAX_PENDING       1024  /* requests held by the coordinator     */
#define WORKER_WINDOW     4     /* requests in flight per worker        */
#define DRC_SLOTS         16    /* cache entries per worker (>= window) */
#define HANG_TIMEOUT_MS   2000  /* default; OCTOFS_HANG_TIMEOUT_MS overrides */
#define POLL_TICK_MS      100
#define RAPID_EXIT_MS     2000  /* exit sooner than this = rapid exit   */
#define MAX_RAPID_EXITS   5     /* stop respawning after this many      */
#define SHUTDOWN_WAIT_MS  2000
#define CLIENT_SNDTIMEO_MS 100  /* drop clients that stop reading       */
#define MAX_RETRIES       1     /* re-runs allowed for a request that   */
                                /* was IN_PROGRESS when a worker died   */
#define HANG_FAULT_DELAY_MS 1500 /* OCTOFS_FAULT=hang_on_read: hang at  */
                                /* the first READ after this long       */

#define HDR_SIZE  sizeof(struct octofs_req_hdr)
#define FRAME_MAX (HDR_SIZE + OCTOFS_MAX_PAYLOAD)

_Static_assert(sizeof(struct octofs_req_hdr) == sizeof(struct octofs_resp_hdr),
               "request and response headers must have the same size");
_Static_assert(offsetof(struct octofs_req_hdr, payload_len) ==
               offsetof(struct octofs_resp_hdr, payload_len),
               "payload_len must sit at the same offset in both headers");
_Static_assert(sizeof(struct octofs_create_req) == sizeof(struct octofs_lookup_req),
               "CREATE -> LOOKUP rewrite needs identical payload layout");
_Static_assert(DRC_SLOTS >= WORKER_WINDOW, "DRC must cover the window");

/* ---- Shared duplicate reply cache ------------------------------- */

enum { DRC_EMPTY = 0, DRC_IN_PROGRESS = 1, DRC_DONE = 2 };

struct drc_entry {
    uint32_t state;                     /* DRC_* (atomic stores)   */
    uint32_t pad;
    uint64_t tag;
    struct octofs_resp_hdr hdr;
    char payload[OCTOFS_MAX_PAYLOAD];
};

struct shared_area {
    uint32_t fault_fired;               /* one-shot fault injection */
    struct drc_entry drc[MAX_WORKERS][DRC_SLOTS];
};

/* ---- Coordinator state ------------------------------------------ */

struct frame_buf {                      /* reassembles framed msgs  */
    size_t len;
    char data[FRAME_MAX];
};

struct client {
    int fd;                             /* -1 = free slot           */
    uint32_t gen;                       /* bumped when slot freed   */
    int worker;                         /* affinity                 */
    struct frame_buf in;
};

struct request {
    int next;                           /* worker FIFO / free list  */
    int sent;                           /* 1 = handed to worker     */
    int maybe_done;                     /* re-run after IN_PROGRESS */
    int attempts;                       /* worker deaths while this */
                                        /* request was IN_PROGRESS  */
    int client;
    uint32_t client_gen;
    uint64_t client_req_id;
    int64_t sent_ms;
    struct octofs_req_hdr hdr;          /* hdr.req_id = tag         */
    char payload[OCTOFS_MAX_PAYLOAD];
};

struct worker {
    pid_t pid;                          /* 0 = no process           */
    int sock;                           /* coordinator end, -1 none */
    int eof;                            /* worker closed its end    */
    int killed;                         /* watchdog already fired   */
    int respawn;
    int rapid_exits;
    int64_t started_ms;
    int head, tail;                     /* FIFO of request indices  */
    int inflight;
    struct frame_buf in;
};

static struct worker  workers[MAX_WORKERS];
static struct client  clients[MAX_CLIENTS];
static struct request reqs[MAX_PENDING];
static int free_head = -1;

static struct shared_area *shm;
static const char *image_path;
static int nworkers;
static int listen_fd = -1;
static uint64_t next_tag = 1;
static int rr_next;
static int64_t t0_ms;
static int64_t hang_timeout_ms = HANG_TIMEOUT_MS;

static struct {
    unsigned long long requests, crashes, respawns, cache_hits,
                       redispatched, hang_kills;
} stats;

static volatile sig_atomic_t got_sigchld = 0;
static volatile sig_atomic_t got_stop = 0;

static void handle_sigchld(int sig) { (void)sig; got_sigchld = 1; }
static void handle_stop(int sig)    { (void)sig; got_stop = 1; }

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Timestamped log line; the timestamps are useful for MTTR traces. */
static void logmsg(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "[%7lld ms] coordinator: ", (long long)(now_ms() - t0_ms));
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

/* ---- Framing helpers -------------------------------------------- */

/* Send header + payload as one buffer (avoids a Nagle stall on TCP). */
static int send_frame(int fd, const void *hdr, const void *payload,
                      uint32_t len)
{
    char buf[FRAME_MAX];
    if (len > OCTOFS_MAX_PAYLOAD)
        return -1;
    memcpy(buf, hdr, HDR_SIZE);
    if (len > 0)
        memcpy(buf + HDR_SIZE, payload, len);

    size_t total = HDR_SIZE + len, off = 0;
    while (off < total) {
        ssize_t n = send(fd, buf + off, total - off, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

/*
 * Read whatever is available without blocking.
 * Returns >0 bytes read, 0 on EOF, -1 if nothing available, -2 on error.
 */
static int buf_fill(int fd, struct frame_buf *b)
{
    if (b->len == sizeof(b->data))
        return -1;
    ssize_t n = recv(fd, b->data + b->len, sizeof(b->data) - b->len,
                     MSG_DONTWAIT);
    if (n > 0) {
        b->len += (size_t)n;
        return (int)n;
    }
    if (n == 0)
        return 0;
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? -1 : -2;
}

/*
 * If a complete frame is at the front of b, copy its header into
 * hdr_out (either header type), point *payload at its payload, and
 * return the frame's total length.  Return 0 if more bytes are
 * needed, -1 if the frame is invalid.
 */
static long buf_frame(const struct frame_buf *b, void *hdr_out,
                      const char **payload)
{
    struct octofs_req_hdr h;
    if (b->len < HDR_SIZE)
        return 0;
    memcpy(&h, b->data, HDR_SIZE);
    if (h.payload_len > OCTOFS_MAX_PAYLOAD)
        return -1;
    size_t total = HDR_SIZE + h.payload_len;
    if (b->len < total)
        return 0;
    memcpy(hdr_out, b->data, HDR_SIZE);
    *payload = b->data + HDR_SIZE;
    return (long)total;
}

static void buf_consume(struct frame_buf *b, size_t n)
{
    memmove(b->data, b->data + n, b->len - n);
    b->len -= n;
}

/* ---- Request pool and worker queues ----------------------------- */

static int req_alloc(void)
{
    int ri = free_head;
    if (ri >= 0) {
        free_head = reqs[ri].next;
        memset(&reqs[ri], 0, offsetof(struct request, payload));
        reqs[ri].next = -1;
    }
    return ri;
}

static void req_free(int ri)
{
    reqs[ri].next = free_head;
    free_head = ri;
}

static void q_push(int wi, int ri)
{
    struct worker *w = &workers[wi];
    reqs[ri].next = -1;
    if (w->tail < 0)
        w->head = ri;
    else
        reqs[w->tail].next = ri;
    w->tail = ri;
}

/* Unlink ri from worker wi's queue. */
static void q_remove(int wi, int ri)
{
    struct worker *w = &workers[wi];
    int prev = -1;
    for (int cur = w->head; cur >= 0; prev = cur, cur = reqs[cur].next) {
        if (cur != ri)
            continue;
        if (prev < 0)
            w->head = reqs[cur].next;
        else
            reqs[prev].next = reqs[cur].next;
        if (w->tail == cur)
            w->tail = prev;
        reqs[cur].next = -1;
        return;
    }
}

static int worker_live(int wi)
{
    return wi >= 0 && workers[wi].pid > 0 && workers[wi].sock >= 0 &&
           !workers[wi].eof;
}

static int pick_live_worker(void)
{
    for (int k = 0; k < nworkers; k++) {
        int wi = (rr_next + k) % nworkers;
        if (worker_live(wi)) {
            rr_next = (wi + 1) % nworkers;
            return wi;
        }
    }
    return -1;
}

/* The client's pinned worker, re-pinned if that slot is gone. */
static int route_client(int ci)
{
    if (!worker_live(clients[ci].worker))
        clients[ci].worker = pick_live_worker();
    return clients[ci].worker;
}

/* Send queued requests until the worker's window is full. */
static void pump_worker(int wi)
{
    struct worker *w = &workers[wi];
    if (!worker_live(wi))
        return;
    for (int ri = w->head; ri >= 0 && w->inflight < WORKER_WINDOW;
         ri = reqs[ri].next) {
        struct request *r = &reqs[ri];
        if (r->sent)
            continue;
        if (send_frame(w->sock, &r->hdr, r->payload, r->hdr.payload_len) < 0) {
            /* Socket is broken: treat as a crash; SIGCHLD does recovery. */
            w->eof = 1;
            kill(w->pid, SIGKILL);
            return;
        }
        r->sent = 1;
        r->sent_ms = now_ms();
        w->inflight++;
    }
}

/* ---- Clients ---------------------------------------------------- */

static void close_client(int ci)
{
    struct client *c = &clients[ci];
    if (c->fd < 0)
        return;
    close(c->fd);
    c->fd = -1;
    c->gen++;            /* replies for old requests are now dropped */
    c->in.len = 0;
}

/* Send a reply for r to its client, if that client is still connected. */
static void deliver(struct request *r, uint32_t status,
                    const void *payload, uint32_t len)
{
    struct client *c = &clients[r->client];
    if (c->fd < 0 || c->gen != r->client_gen)
        return;
    struct octofs_resp_hdr h = { r->client_req_id, status, len };
    if (send_frame(c->fd, &h, payload, len) < 0)
        close_client(r->client);
}

static void accept_client(void)
{
    int fd = accept(listen_fd, NULL, NULL);
    if (fd < 0)
        return;

    int ci = -1;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (clients[i].fd < 0) {
            ci = i;
            break;
        }
    }
    if (ci < 0) {        /* not reached: listen fd is not polled when full */
        close(fd);
        return;
    }

    int one = 1;
    struct timeval tv = { 0, CLIENT_SNDTIMEO_MS * 1000 };
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    clients[ci].fd = fd;
    clients[ci].in.len = 0;
    clients[ci].worker = pick_live_worker();
}

/* Turn complete frames in the client's buffer into queued requests. */
static void client_parse(int ci)
{
    struct client *c = &clients[ci];

    while (c->fd >= 0 && free_head >= 0) {
        struct octofs_req_hdr h;
        const char *payload;
        long len = buf_frame(&c->in, &h, &payload);
        if (len == 0)
            break;
        if (len < 0) {
            logmsg("client %d sent an oversized frame, closing", ci);
            close_client(ci);
            break;
        }

        int ri = req_alloc();
        struct request *r = &reqs[ri];
        r->client = ci;
        r->client_gen = c->gen;
        r->client_req_id = h.req_id;
        r->hdr = h;
        r->hdr.req_id = next_tag++;
        memcpy(r->payload, payload, h.payload_len);
        buf_consume(&c->in, (size_t)len);
        stats.requests++;

        int wi = route_client(ci);
        if (wi < 0) {
            deliver(r, OCTOFS_EIO, NULL, 0);   /* no worker alive at all */
            req_free(ri);
            continue;
        }
        q_push(wi, ri);
        pump_worker(wi);
    }
}

static void client_readable(int ci)
{
    int n = buf_fill(clients[ci].fd, &clients[ci].in);
    if (n == 0 || n == -2) {
        close_client(ci);
        return;
    }
    client_parse(ci);
}

/* ---- Workers ---------------------------------------------------- */

static void worker_main(int wi, int sock)
{
    int img_fd = open(image_path, O_RDWR);
    if (img_fd < 0) {
        perror("worker: open image");
        _exit(2);
    }

    const char *fault = getenv("OCTOFS_FAULT");
    int crash_after_write  = fault && strcmp(fault, "crash_after_write") == 0;
    int crash_after_create = fault && strcmp(fault, "crash_after_create") == 0;
    int hang_on_read       = fault && strcmp(fault, "hang_on_read") == 0;
    int64_t worker_t0 = now_ms();

    static struct octofs_req_hdr req;
    static struct octofs_resp_hdr resp;
    static char req_payload[OCTOFS_MAX_PAYLOAD];
    static char resp_payload[OCTOFS_MAX_PAYLOAD];
    unsigned pos = 0;

    /* recv fails on EOF, i.e. when the coordinator closes our socket. */
    while (octofs_recv_request(sock, &req, req_payload,
                               sizeof(req_payload)) == 0) {
        struct drc_entry *e = &shm->drc[wi][pos++ % DRC_SLOTS];

        __atomic_store_n(&e->state, DRC_EMPTY, __ATOMIC_RELEASE);
        e->tag = req.req_id;
        __atomic_store_n(&e->state, DRC_IN_PROGRESS, __ATOMIC_RELEASE);

        /*
         * Fault injection for the watchdog: stop responding, but stay
         * alive, at the first READ HANG_FAULT_DELAY_MS after this worker
         * started.  The cache entry stays IN_PROGRESS, so once the
         * watchdog kills this worker the READ is redispatched once.
         * fault_fired keeps the replacement worker from hanging again.
         */
        if (hang_on_read && req.op == OCTOFS_READ &&
            now_ms() - worker_t0 >= HANG_FAULT_DELAY_MS &&
            !__atomic_exchange_n(&shm->fault_fired, 1, __ATOMIC_ACQ_REL)) {
            fprintf(stderr, "worker %d (pid %d): injected hang on READ\n",
                    wi, getpid());
            for (;;)
                pause();
        }

        octofs_dispatch(img_fd, &req, req_payload, &resp,
                        resp_payload, sizeof(resp_payload));

        e->hdr = resp;
        memcpy(e->payload, resp_payload, resp.payload_len);
        __atomic_store_n(&e->state, DRC_DONE, __ATOMIC_RELEASE);

        if (crash_after_write && req.op == OCTOFS_WRITE &&
            resp.status == OCTOFS_OK &&
            !__atomic_exchange_n(&shm->fault_fired, 1, __ATOMIC_ACQ_REL)) {
            fprintf(stderr, "worker %d (pid %d): injected crash after "
                    "WRITE, before reply\n", wi, getpid());
            raise(SIGKILL);
        }

        if (crash_after_create && req.op == OCTOFS_CREATE &&
            resp.status == OCTOFS_OK &&
            !__atomic_exchange_n(&shm->fault_fired, 1, __ATOMIC_ACQ_REL)) {
            fprintf(stderr, "worker %d (pid %d): injected crash after "
                    "CREATE, before reply\n", wi, getpid());
            raise(SIGKILL);
        }

        if (octofs_send_response(sock, &resp, resp_payload,
                                 resp.payload_len) < 0)
            break;
    }

    close(img_fd);
    close(sock);
    _exit(0);
}

/* Fork a worker into slot wi.  On failure the slot is left empty. */
static int start_worker(int wi)
{
    struct worker *w = &workers[wi];
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) < 0) {
        perror("socketpair");
        return -1;
    }

    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        close(sv[0]);
        close(sv[1]);
        return -1;
    }

    if (pid == 0) {
        /*
         * Child.  Close every inherited coordinator fd; otherwise a
         * client or another worker would never see EOF when the
         * coordinator closes its copy.
         */
        close(sv[0]);
        if (listen_fd >= 0)
            close(listen_fd);
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (clients[i].fd >= 0)
                close(clients[i].fd);
        for (int i = 0; i < MAX_WORKERS; i++)
            if (workers[i].sock >= 0)
                close(workers[i].sock);

        struct sigaction dfl;
        memset(&dfl, 0, sizeof(dfl));
        dfl.sa_handler = SIG_DFL;
        sigemptyset(&dfl.sa_mask);
        sigaction(SIGCHLD, &dfl, NULL);
        sigaction(SIGTERM, &dfl, NULL);
        sigaction(SIGINT, &dfl, NULL);
        sigaction(SIGPIPE, &dfl, NULL);

        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);

        worker_main(wi, sv[1]);   /* does not return */
    }

    close(sv[1]);
    w->pid = pid;
    w->sock = sv[0];
    w->eof = 0;
    w->killed = 0;
    w->in.len = 0;
    w->inflight = 0;
    w->started_ms = now_ms();
    logmsg("worker %d started (pid %d)", wi, pid);
    return 0;
}

static void worker_reply(int wi, const struct octofs_resp_hdr *h,
                         const char *payload)
{
    struct worker *w = &workers[wi];
    int ri;
    for (ri = w->head; ri >= 0; ri = reqs[ri].next)
        if (reqs[ri].sent && reqs[ri].hdr.req_id == h->req_id)
            break;
    if (ri < 0) {
        logmsg("worker %d replied to unknown tag %llu, ignored",
               wi, (unsigned long long)h->req_id);
        return;
    }

    struct request *r = &reqs[ri];
    w->inflight--;

    /*
     * A CREATE that was IN_PROGRESS when its worker died may already
     * have created the file, so the re-run fails with "exists"
     * (OCTOFS_EINVAL from octofs_create).  Re-run it as a LOOKUP of
     * the same name and return that handle.  Payload layouts match.
     */
    if (r->maybe_done && r->hdr.op == OCTOFS_CREATE &&
        h->status == OCTOFS_EINVAL) {
        r->hdr.op = OCTOFS_LOOKUP;
        r->hdr.req_id = next_tag++;
        r->maybe_done = 0;
        r->sent = 0;
        pump_worker(wi);
        return;
    }

    q_remove(wi, ri);
    deliver(r, h->status, payload, h->payload_len);
    req_free(ri);
    pump_worker(wi);
}

/* Read and process replies.  Returns buf_fill()'s result. */
static int worker_read(int wi)
{
    struct worker *w = &workers[wi];
    int n = buf_fill(w->sock, &w->in);
    if (n == 0 || n == -2) {
        /* Worker closed its end: it is exiting or dead.  Make sure
         * SIGCHLD arrives; recovery happens in worker_died(). */
        w->eof = 1;
        if (w->pid > 0)
            kill(w->pid, SIGKILL);
    }

    for (;;) {
        struct octofs_resp_hdr h;
        const char *payload;
        long len = buf_frame(&w->in, &h, &payload);
        if (len == 0)
            break;
        if (len < 0) {
            logmsg("worker %d sent a bad frame, killing it", wi);
            w->in.len = 0;
            w->eof = 1;
            if (w->pid > 0)
                kill(w->pid, SIGKILL);
            break;
        }
        worker_reply(wi, &h, payload);
        buf_consume(&w->in, (size_t)len);
    }
    return n;
}

static struct drc_entry *drc_find(int wi, uint64_t tag)
{
    for (int i = 0; i < DRC_SLOTS; i++) {
        struct drc_entry *e = &shm->drc[wi][i];
        uint32_t st = __atomic_load_n(&e->state, __ATOMIC_ACQUIRE);
        if (st != DRC_EMPTY && e->tag == tag)
            return e;
    }
    return NULL;
}

/* Called from reap_children() once a worker has been waitpid()ed. */
static void worker_died(int wi, int status)
{
    struct worker *w = &workers[wi];
    pid_t old = w->pid;

    if (WIFSIGNALED(status))
        logmsg("worker %d (pid %d) killed by signal %d",
               wi, old, WTERMSIG(status));
    else
        logmsg("worker %d (pid %d) exited with status %d",
               wi, old, WEXITSTATUS(status));
    stats.crashes++;

    /* 1. Replies already in the socket buffer still count. */
    w->pid = 0;          /* pump_worker() now refuses to send here */
    if (w->sock >= 0) {
        while (worker_read(wi) > 0)
            ;
        close(w->sock);
        w->sock = -1;
    }
    w->in.len = 0;
    w->inflight = 0;

    /* 2. Respawn, unless shutting down or the slot is crash-looping. */
    if (now_ms() - w->started_ms < RAPID_EXIT_MS)
        w->rapid_exits++;
    else
        w->rapid_exits = 0;
    if (w->rapid_exits >= MAX_RAPID_EXITS) {
        logmsg("worker %d exited %d times right after starting, "
               "not respawning", wi, w->rapid_exits);
        w->respawn = 0;
    }
    if (w->respawn && !got_stop) {
        if (start_worker(wi) == 0) {
            stats.respawns++;
        } else {
            logmsg("respawn of worker %d failed, slot left empty", wi);
            w->respawn = 0;
        }
    }

    /* 3 + 4. Reply-cache lookup, then redispatch what is left. */
    int list = w->head;
    w->head = w->tail = -1;
    int hits = 0, again = 0;

    for (int ri = list, nxt; ri >= 0; ri = nxt) {
        nxt = reqs[ri].next;
        struct request *r = &reqs[ri];

        if (r->sent) {
            struct drc_entry *e = drc_find(wi, r->hdr.req_id);
            if (e && e->state == DRC_DONE) {
                deliver(r, e->hdr.status, e->payload, e->hdr.payload_len);
                req_free(ri);
                hits++;
                continue;
            }
            if (e && e->state == DRC_IN_PROGRESS) {
                /*
                 * This request was executing when the worker died, so it
                 * may be what killed it (a "query of death").  Requests
                 * queued behind it never started and are not counted.
                 * Fail it after MAX_RETRIES re-runs instead of letting it
                 * crash every worker in turn.  The same path covers a
                 * request that hangs and is killed by the watchdog.
                 */
                if (++r->attempts > MAX_RETRIES) {
                    logmsg("request tag %llu was in progress at %d worker "
                           "deaths, failing it with EIO",
                           (unsigned long long)r->hdr.req_id, r->attempts);
                    deliver(r, OCTOFS_EIO, NULL, 0);
                    req_free(ri);
                    continue;
                }
                r->maybe_done = 1;
            }
            r->sent = 0;
            again++;
        }

        int target;
        if (worker_live(wi))
            target = wi;
        else if (clients[r->client].fd >= 0 &&
                 clients[r->client].gen == r->client_gen)
            target = route_client(r->client);
        else
            target = pick_live_worker();

        if (target < 0) {
            deliver(r, OCTOFS_EIO, NULL, 0);
            req_free(ri);
            continue;
        }
        q_push(target, ri);
    }

    /* The new worker has not been sent anything yet, so clearing its
     * cache slot cannot race with it. */
    memset(shm->drc[wi], 0, sizeof(shm->drc[wi]));

    stats.cache_hits += (unsigned long long)hits;
    stats.redispatched += (unsigned long long)again;
    if (hits || again)
        logmsg("worker %d recovery: %d reply-cache hit(s), "
               "%d request(s) redispatched", wi, hits, again);

    for (int i = 0; i < nworkers; i++)
        pump_worker(i);
}

/*
 * Reap exited children.  Must loop: SIGCHLD is not queued, so several
 * children dying at once can produce a single signal (Kerrisk Ch. 26).
 */
static void reap_children(void)
{
    pid_t pid;
    int status;
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (int i = 0; i < nworkers; i++) {
            if (workers[i].pid == pid) {
                worker_died(i, status);
                break;
            }
        }
    }
}

/* Kill any worker whose oldest in-flight request is too old. */
static void watchdog(void)
{
    int64_t now = now_ms();
    for (int wi = 0; wi < nworkers; wi++) {
        struct worker *w = &workers[wi];
        if (w->pid <= 0 || w->killed || w->inflight == 0)
            continue;
        int64_t oldest = now;
        for (int ri = w->head; ri >= 0; ri = reqs[ri].next)
            if (reqs[ri].sent && reqs[ri].sent_ms < oldest)
                oldest = reqs[ri].sent_ms;
        if (now - oldest > hang_timeout_ms) {
            logmsg("worker %d (pid %d) made no progress for %lld ms, "
                   "killing it", wi, w->pid, (long long)(now - oldest));
            w->killed = 1;
            stats.hang_kills++;
            kill(w->pid, SIGKILL);
        }
    }
}

/* ---- Shutdown --------------------------------------------------- */

static void shutdown_all(void)
{
    if (listen_fd >= 0) {
        close(listen_fd);
        listen_fd = -1;
    }
    for (int i = 0; i < MAX_CLIENTS; i++)
        close_client(i);

    /* Closing the socket makes the worker's recv() see EOF. */
    for (int i = 0; i < nworkers; i++) {
        workers[i].respawn = 0;
        if (workers[i].sock >= 0) {
            close(workers[i].sock);
            workers[i].sock = -1;
        }
    }

    int64_t deadline = now_ms() + SHUTDOWN_WAIT_MS;
    for (;;) {
        int alive = 0;
        for (int i = 0; i < nworkers; i++) {
            if (workers[i].pid <= 0)
                continue;
            pid_t r = waitpid(workers[i].pid, NULL, WNOHANG);
            if (r == workers[i].pid || (r < 0 && errno == ECHILD))
                workers[i].pid = 0;
            else
                alive++;
        }
        if (alive == 0)
            break;
        if (now_ms() >= deadline) {
            for (int i = 0; i < nworkers; i++) {
                if (workers[i].pid > 0) {
                    logmsg("worker %d did not exit, sending SIGKILL", i);
                    kill(workers[i].pid, SIGKILL);
                    while (waitpid(workers[i].pid, NULL, 0) < 0 &&
                           errno == EINTR)
                        ;
                    workers[i].pid = 0;
                }
            }
            break;
        }
        struct timespec ts = { 0, 10 * 1000000L };
        nanosleep(&ts, NULL);
    }
}

/* ---- Entry point ------------------------------------------------ */

int octofs_coordinator_run(const char *img_path, uint16_t port,
                           int num_workers)
{
    if (num_workers < 1 || num_workers > MAX_WORKERS) {
        fprintf(stderr, "coordinator: workers must be in [1, %d]\n",
                MAX_WORKERS);
        return -1;
    }

    t0_ms = now_ms();
    image_path = img_path;
    nworkers = num_workers;

    /* Demo knob: a longer watchdog leaves time to kill a hung worker
     * by hand (with OCTOFS_FAULT=hang_on_read). */
    const char *ht = getenv("OCTOFS_HANG_TIMEOUT_MS");
    if (ht) {
        char *end;
        long long v = strtoll(ht, &end, 10);
        if (end == ht || *end != '\0' || v < 1) {
            fprintf(stderr, "coordinator: bad OCTOFS_HANG_TIMEOUT_MS\n");
            return -1;
        }
        hang_timeout_ms = v;
    }

    /* Fail fast instead of letting every worker crash-loop. */
    int probe = open(img_path, O_RDWR);
    if (probe < 0) {
        perror("coordinator: open image");
        return -1;
    }
    close(probe);

    shm = mmap(NULL, sizeof(*shm), PROT_READ | PROT_WRITE,
               MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shm == MAP_FAILED) {
        perror("mmap");
        return -1;
    }
    memset(shm, 0, sizeof(*shm));

    for (int i = 0; i < MAX_CLIENTS; i++)
        clients[i].fd = -1;
    for (int i = 0; i < MAX_WORKERS; i++) {
        workers[i].sock = -1;
        workers[i].head = workers[i].tail = -1;
    }
    for (int i = 0; i < MAX_PENDING; i++)
        reqs[i].next = (i + 1 < MAX_PENDING) ? i + 1 : -1;
    free_head = 0;

    listen_fd = octofs_server_listen(port);
    if (listen_fd < 0) {
        perror("coordinator: listen");
        munmap(shm, sizeof(*shm));
        return -1;
    }

    /* Signal handlers. */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);

    sa.sa_handler = handle_sigchld;
    sa.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa, NULL);

    sa.sa_handler = handle_stop;
    sa.sa_flags = 0;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    sa.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &sa, NULL);

    /* Block before forking; deliver only inside ppoll(). */
    sigset_t block, orig, wait_mask;
    sigemptyset(&block);
    sigaddset(&block, SIGCHLD);
    sigaddset(&block, SIGTERM);
    sigaddset(&block, SIGINT);
    sigprocmask(SIG_BLOCK, &block, &orig);
    wait_mask = orig;
    sigdelset(&wait_mask, SIGCHLD);
    sigdelset(&wait_mask, SIGTERM);
    sigdelset(&wait_mask, SIGINT);

    for (int i = 0; i < num_workers; i++) {
        workers[i].respawn = 1;
        if (start_worker(i) < 0) {
            logmsg("failed to spawn worker %d", i);
            shutdown_all();
            sigprocmask(SIG_SETMASK, &orig, NULL);
            munmap(shm, sizeof(*shm));
            return -1;
        }
    }

    logmsg("serving %s on port %u with %d workers", img_path, port,
           num_workers);

    enum { K_LISTEN, K_CLIENT, K_WORKER };
    static struct pollfd pfd[1 + MAX_CLIENTS + MAX_WORKERS];
    static int kind[1 + MAX_CLIENTS + MAX_WORKERS];
    static int idx[1 + MAX_CLIENTS + MAX_WORKERS];

    while (!got_stop) {
        int n = 0;
        int nclients = 0;
        for (int i = 0; i < MAX_CLIENTS; i++)
            nclients += clients[i].fd >= 0;

        if (nclients < MAX_CLIENTS) {
            pfd[n] = (struct pollfd){ listen_fd, POLLIN, 0 };
            kind[n] = K_LISTEN; idx[n] = 0; n++;
        }
        /* No POLLIN on clients while the request pool is full:
         * that is the coordinator's backpressure. */
        if (free_head >= 0) {
            for (int i = 0; i < MAX_CLIENTS; i++) {
                if (clients[i].fd < 0 ||
                    clients[i].in.len == sizeof(clients[i].in.data))
                    continue;
                pfd[n] = (struct pollfd){ clients[i].fd, POLLIN, 0 };
                kind[n] = K_CLIENT; idx[n] = i; n++;
            }
        }
        for (int i = 0; i < nworkers; i++) {
            if (workers[i].sock < 0 || workers[i].eof)
                continue;
            pfd[n] = (struct pollfd){ workers[i].sock, POLLIN, 0 };
            kind[n] = K_WORKER; idx[n] = i; n++;
        }

#ifdef __linux__
        struct timespec tick = { 0, POLL_TICK_MS * 1000000L };
        int ready = ppoll(pfd, (nfds_t)n, &tick, &wait_mask);
#else
        /* No ppoll() on macOS/BSD: unblock, poll, re-block. A signal that
         * lands between the unblock and poll() just sets its flag and is
         * handled after at most one POLL_TICK_MS, so the race is bounded. */
        sigset_t saved;
        sigprocmask(SIG_SETMASK, &wait_mask, &saved);
        int ready = poll(pfd, (nfds_t)n, POLL_TICK_MS);
        int poll_errno = errno;
        sigprocmask(SIG_SETMASK, &saved, NULL);
        errno = poll_errno;
#endif
        if (ready < 0 && errno != EINTR) {
            perror("ppoll");
            break;
        }

        if (got_sigchld) {
            got_sigchld = 0;
            reap_children();
        }

        if (ready > 0) {
            for (int k = 0; k < n; k++) {
                if (pfd[k].revents == 0)
                    continue;
                int i = idx[k];
                switch (kind[k]) {
                case K_LISTEN:
                    accept_client();
                    break;
                case K_CLIENT:
                    /* fd check: the slot may have changed this round */
                    if (clients[i].fd == pfd[k].fd)
                        client_readable(i);
                    break;
                case K_WORKER:
                    if (workers[i].sock == pfd[k].fd && !workers[i].eof)
                        worker_read(i);
                    break;
                }
            }
        }

        /* Frames left in client buffers while the pool was full. */
        for (int i = 0; i < MAX_CLIENTS && free_head >= 0; i++)
            if (clients[i].fd >= 0 && clients[i].in.len > 0)
                client_parse(i);

        watchdog();
    }

    logmsg("shutting down");
    shutdown_all();
    sigprocmask(SIG_SETMASK, &orig, NULL);
    munmap(shm, sizeof(*shm));

    logmsg("stats: requests=%llu crashes=%llu respawns=%llu "
           "cache_hits=%llu redispatched=%llu hang_kills=%llu",
           stats.requests, stats.crashes, stats.respawns,
           stats.cache_hits, stats.redispatched, stats.hang_kills);
    return 0;
}