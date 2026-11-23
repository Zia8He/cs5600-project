#ifndef OCTOFS_H
#define OCTOFS_H

#include "octofs_disk.h"
#include "octofs_proto.h"

#include <stddef.h>

/*
 * OctoFS — Top-level API
 *
 * These are the function signatures the three modules share.
 * Implementations go in separate .c files; for Sprint 2 they are
 * stubs that compile and return OCTOFS_EINVAL or print "not
 * implemented."
 *
 * Modules:
 *   mkfs     — create and initialize a disk image   (Xinyi)
 *   server   — socket accept loop, protocol dispatch (Tyler)
 *   worker   — coordinator + worker process skeleton (Zijuan)
 */

/* ---- mkfs (disk image creation) -------------------------------- */

/*
 * Create a new disk image at 'path' with 'num_blocks' total blocks.
 * Writes the superblock, zeroed bitmap, empty inode table, and a
 * root directory inode.  Returns 0 on success, -1 on error.
 */
int octofs_mkfs(const char *path, uint32_t num_blocks);

/* ---- filesystem operations ------------------------------------- */

/*
 * Each returns an octofs_status code.
 * 'img_fd' is the open file descriptor to the disk image.
 */

int octofs_lookup(int img_fd, const fhandle_t *dir,
                  const char *name, size_t name_len,
                  fhandle_t *out);

int octofs_read(int img_fd, const fhandle_t *fh,
                uint64_t offset, void *buf, uint32_t length,
                uint32_t *bytes_read);

int octofs_write(int img_fd, const fhandle_t *fh,
                 uint64_t offset, const void *buf, uint32_t length,
                 uint32_t *bytes_written);

int octofs_create(int img_fd, const fhandle_t *dir,
                  const char *name, size_t name_len,
                  fhandle_t *out);

int octofs_stat(int img_fd, const fhandle_t *fh,
                struct octofs_stat_resp *out);

/* ---- server (networking) --------------------------------------- */

/*
 * Start listening on 'port'.  Returns the listening socket fd,
 * or -1 on error.
 */
int octofs_server_listen(uint16_t port);

/*
 * Accept one client connection.  Returns the connected socket fd,
 * or -1 on error.
 */
int octofs_server_accept(int listen_fd);

/*
 * Read one full request from 'sock_fd' into 'hdr' and 'payload'.
 * Caller provides a buffer; payload_buf_size is its capacity.
 * Returns 0 on success, -1 on error or disconnect.
 */
int octofs_recv_request(int sock_fd, struct octofs_req_hdr *hdr,
                        void *payload, size_t payload_buf_size);

/*
 * Send a response: header + payload_len bytes from 'payload'.
 * Returns 0 on success, -1 on error.
 */
int octofs_send_response(int sock_fd, const struct octofs_resp_hdr *hdr,
                         const void *payload, size_t payload_len);

/*
 * Dispatch a decoded request to the matching operation
 * (LOOKUP/READ/WRITE/STAT) and fill in the response header/payload.
 * Returns 0 on success, -1 on error.
 */
int octofs_dispatch(int img_fd, const struct octofs_req_hdr *req,
                    const void *req_payload, struct octofs_resp_hdr *resp,
                    void *resp_payload, size_t resp_payload_size);

/* ---- coordinator / workers ------------------------------------- */

/*
 * Start the coordinator: fork worker processes, enter the main
 * loop that accepts connections, routes requests, and monitors
 * workers via SIGCHLD + heartbeat.
 *
 * 'img_path'    — path to the disk image
 * 'port'        — TCP port to listen on
 * 'num_workers' — how many worker processes to spawn
 *
 * Does not return under normal operation.  Returns -1 on fatal
 * startup error.
 */
int octofs_coordinator_run(const char *img_path, uint16_t port,
                           int num_workers);

/* ---- thread-pool baseline server ------------------------------- */

/*
 * Run the thread-pool baseline server: open the image, listen on
 * 'port', and serve clients from a pool of 'num_threads' worker
 * threads that all block on accept().  Does not return under normal
 * operation; returns -1 on startup error.
 */
int octofs_baseline_run(const char *img_path, uint16_t port,
                        int num_threads);

#endif /* OCTOFS_H */
