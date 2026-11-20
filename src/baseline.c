#include "octofs.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>

#define MAX_THREADS 64

struct worker_ctx {
    int listen_fd;
    int img_fd;
};

/* Serve one client until it disconnects or a request is malformed. */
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

/* Each worker blocks on accept() and handles one connection at a time. */
static void *worker_loop(void *arg)
{
    struct worker_ctx *ctx = arg;
    for (;;) {
        int cfd = accept(ctx->listen_fd, NULL, NULL);
        if (cfd < 0)
            continue;
        serve_client(cfd, ctx->img_fd);
        close(cfd);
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

    pthread_t tids[MAX_THREADS];
    struct worker_ctx ctxs[MAX_THREADS];

    for (int i = 0; i < num_threads; i++) {
        ctxs[i].listen_fd = listen_fd;
        ctxs[i].img_fd = img_fd;
        if (pthread_create(&tids[i], NULL, worker_loop, &ctxs[i]) != 0) {
            perror("pthread_create");
            close(listen_fd);
            close(img_fd);
            return -1;
        }
    }

    fprintf(stderr, "baseline: %d threads serving %s on port %u\n",
            num_threads, img_path, port);

    for (int i = 0; i < num_threads; i++)
        pthread_join(tids[i], NULL);

    close(listen_fd);
    close(img_fd);
    return 0;
}
