#define _POSIX_C_SOURCE 200809L
#include "octofs.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_THREADS 64
#define MAX_QUEUE   256   /* bounded: producers block when this many wait */

/*
 * The baseline is a centralized producer/consumer thread pool: one acceptor
 * thread and a fixed pool of worker threads are joined by a single shared,
 * bounded FIFO of connected sockets.  The acceptor is the producer; the
 * workers are the consumers.  This is the architecture described in the
 * write-up, and the contrast point for OctoFS: OctoFS partitions this one
 * shared queue into N per-worker private queues.
 */

struct queue {
    int      items[MAX_QUEUE];
    int      head;
    int      tail;
    int      count;
    pthread_mutex_t lock;
    pthread_cond_t  not_full;
    pthread_cond_t  not_empty;
};

struct worker_ctx {
    struct queue    *q;
    int              img_fd;
    volatile int    *running;
};

static void queue_init(struct queue *q)
{
    q->head = q->tail = q->count = 0;
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->not_full, NULL);
    pthread_cond_init(&q->not_empty, NULL);
}

static void queue_destroy(struct queue *q)
{
    pthread_cond_destroy(&q->not_full);
    pthread_cond_destroy(&q->not_empty);
    pthread_mutex_destroy(&q->lock);
}

/* Block until an item can be appended, then append it. */
static void queue_put(struct queue *q, int fd)
{
    pthread_mutex_lock(&q->lock);
    while (q->count == MAX_QUEUE)
        pthread_cond_wait(&q->not_full, &q->lock);
    q->items[q->tail] = fd;
    q->tail = (q->tail + 1) % MAX_QUEUE;
    q->count++;
    pthread_cond_signal(&q->not_empty);
    pthread_mutex_unlock(&q->lock);
}

/* Block until an item is available, then remove and return it.  Returns -1
 * once the queue is shut down (so workers can exit cleanly). */
static int queue_get(struct queue *q, volatile int *running)
{
    int fd;
    pthread_mutex_lock(&q->lock);
    while (q->count == 0 && *running)
        pthread_cond_wait(&q->not_empty, &q->lock);
    if (q->count == 0) {
        pthread_mutex_unlock(&q->lock);
        return -1;
    }
    fd = q->items[q->head];
    q->head = (q->head + 1) % MAX_QUEUE;
    q->count--;
    pthread_cond_signal(&q->not_full);
    pthread_mutex_unlock(&q->lock);
    return fd;
}

/* Wake every blocked consumer/producer so a shutdown can complete. */
static void queue_wake_all(struct queue *q)
{
    pthread_mutex_lock(&q->lock);
    pthread_cond_broadcast(&q->not_empty);
    pthread_cond_broadcast(&q->not_full);
    pthread_mutex_unlock(&q->lock);
}

/* Serve requests from one connection until it disconnects or a request is
 * malformed.  On SIGPIPE (peer closed) just stop; the accept loop and pool
 * keep running. */
static void serve_client(int cfd, int img_fd)
{
    struct octofs_req_hdr hdr;
    char req_payload[OCTOFS_MAX_PAYLOAD];
    char resp_payload[OCTOFS_MAX_PAYLOAD];

    while (octofs_recv_request(cfd, &hdr, req_payload, sizeof(req_payload)) == 0) {
        struct octofs_resp_hdr resp;
        octofs_dispatch(img_fd, &hdr, req_payload, &resp,
                        resp_payload, sizeof(resp_payload));
        if (octofs_send_response(cfd, &resp, resp_payload, resp.payload_len) < 0)
            break;
    }
}

/* Consumer: pull the next connected socket off the shared queue and serve it. */
static void *worker_loop(void *arg)
{
    struct worker_ctx *ctx = arg;

    for (;;) {
        int cfd = queue_get(ctx->q, (volatile int *)ctx->running);
        if (cfd < 0)
            break;
        serve_client(cfd, ctx->img_fd);
        close(cfd);
    }
    return NULL;
}

static volatile int g_running = 1;
static int g_listen_fd = -1;

/* shutdown() is async-signal-safe; on Linux it wakes the acceptor's
 * blocked accept() with EINVAL, so the accept loop sees g_running == 0. */
static void handle_sigterm(int sig)
{
    (void)sig;
    g_running = 0;
    if (g_listen_fd >= 0)
        shutdown(g_listen_fd, SHUT_RDWR);
}

/*
 * Producer: accept connections and enqueue them onto the shared bounded
 * queue.  A slow worker applies back pressure (blocking on the "queue full"
 * condition) rather than letting the connection queue grow without bound.
 */
struct acceptor_ctx {
    struct queue *q;
    int           listen_fd;
};

static void *accept_loop(void *arg)
{
    struct acceptor_ctx *actx = arg;

    while (g_running) {
        int cfd = accept(actx->listen_fd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EINTR)
                continue;
            if (!g_running)
                break;
            continue;   /* e.g. ECONNABORTED: keep accepting */
        }
        /* Same as the coordinator: no Nagle delay on replies. */
        int one = 1;
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        queue_put(actx->q, cfd);
    }
    return NULL;
}

int octofs_baseline_run(const char *img_path, uint16_t port, int num_threads)
{
    if (num_threads < 1 || num_threads > MAX_THREADS) {
        fprintf(stderr, "baseline: threads must be in [1, %d]\n", MAX_THREADS);
        return -1;
    }

    int img_fd = open(img_path, O_RDWR);
    if (img_fd < 0) {
        perror("open");
        return -1;
    }

    int listen_fd = octofs_server_listen(port);
    if (listen_fd < 0) {
        close(img_fd);
        return -1;
    }

    /* SIGPIPE must not terminate the whole process: an octofs_send_response()
     * on a half-closed socket returns -1 instead of raising it. */
    signal(SIGPIPE, SIG_IGN);
    g_listen_fd = listen_fd;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = handle_sigterm;   /* no SA_RESTART, no SA_RESETHAND */
    sigemptyset(&sa.sa_mask);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    struct queue q;
    queue_init(&q);

    struct acceptor_ctx actx;
    actx.q = &q;
    actx.listen_fd = listen_fd;

    pthread_t acceptor;
    if (pthread_create(&acceptor, NULL, accept_loop, &actx) != 0) {
        perror("pthread_create (acceptor)");
        close(listen_fd);
        close(img_fd);
        queue_destroy(&q);
        return -1;
    }

    pthread_t tids[MAX_THREADS];
    struct worker_ctx ctxs[MAX_THREADS];
    int started = 0;
    for (int i = 0; i < num_threads && started >= 0; i++) {
        ctxs[i].q = &q;
        ctxs[i].img_fd = img_fd;
        ctxs[i].running = &g_running;
        if (pthread_create(&tids[i], NULL, worker_loop, &ctxs[i]) != 0) {
            perror("pthread_create");
            started = -1;
            break;
        }
        started++;
    }

    if (started < 0) {
        g_running = 0;
        close(listen_fd);
        queue_wake_all(&q);
        pthread_join(acceptor, NULL);
        for (int i = 0; i < started; i++)
            pthread_join(tids[i], NULL);
        close(img_fd);
        queue_destroy(&q);
        return -1;
    }

    fprintf(stderr, "baseline: %d threads serving %s on port %u "
                    "(shared bounded queue, capacity %d)\n",
            num_threads, img_path, port, MAX_QUEUE);

    pthread_join(acceptor, NULL);

    /* Shutdown: wake the workers with an empty queue so they see a stopped
     * producer, then drain any sockets still queued. */
    g_running = 0;
    close(listen_fd);
    queue_wake_all(&q);

    int fd;
    while ((fd = queue_get(&q, &g_running)) >= 0)
        close(fd);

    for (int i = 0; i < num_threads; i++)
        pthread_join(tids[i], NULL);

    close(img_fd);
    queue_destroy(&q);
    return 0;
}
