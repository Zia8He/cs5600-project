#define _POSIX_C_SOURCE 200809L

/*
 * coordinator.c — Coordinator (parent) + worker processes.
 * Owner: Zijuan
 *
 * Architecture:
 *   The coordinator forks N worker processes, then enters a loop
 *   that monitors them via SIGCHLD.  If a worker exits, the
 *   coordinator respawns it unless a shutdown is in progress.
 *
 *   Workers will eventually open the disk image, accept routed
 *   requests, and call the octofs_ops functions.  For Sprint 2
 *   they just sleep in a loop and exit cleanly on SIGTERM.
 *
 * Signal handling:
 *   SIGCHLD and SIGTERM are blocked for the whole run and are only
 *   delivered inside sigsuspend(), which unblocks and sleeps
 *   atomically.  This closes the race where a signal arrives between
 *   the flag check and pause() and is lost.  Workers inherit the
 *   blocked mask and wait the same way.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <sys/wait.h>
#include <errno.h>
#include "octofs.h"

#define MAX_WORKERS      16
#define RAPID_EXIT_SECS  2   /* exit sooner than this after spawn = rapid exit */
#define MAX_RAPID_EXITS  5   /* stop respawning a slot after this many in a row */

/* Per-worker state kept by the coordinator */
struct worker_info {
    pid_t  pid;          /* 0 = slot is empty                      */
    int    respawn;      /* 1 = respawn on exit; 0 = shutting down */
    time_t started;      /* monotonic time of last spawn           */
    int    rapid_exits;  /* consecutive rapid exits                */
};

static volatile sig_atomic_t got_sigchld = 0;
static volatile sig_atomic_t got_sigterm = 0;

static void handle_sigchld(int sig)
{
    (void)sig;
    got_sigchld = 1;
}

static void handle_sigterm(int sig)
{
    (void)sig;
    got_sigterm = 1;
}

static time_t now_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

/* ---- Worker process -------------------------------------------- */

static void worker_main(int worker_id, const char *img_path)
{
    fprintf(stderr, "worker %d (pid %d): started, image=%s\n",
            worker_id, getpid(), img_path);

    /*
     * TODO (Sprint 3):
     *   1. Open the disk image
     *   2. Enter request loop: recv -> dispatch to octofs_ops -> send
     *
     * Note: SIGTERM is blocked here (mask inherited from the
     * coordinator), so a blocking recv() will NOT be interrupted by
     * SIGTERM.  The Sprint 3 loop must unblock it or use
     * pselect()/ppoll() with an unblocked mask.
     *
     * For now, just wait until killed by the coordinator.
     */
    sigset_t wait_mask;
    sigemptyset(&wait_mask);

    while (!got_sigterm) {
        sigsuspend(&wait_mask);  /* atomically unblock + wait */
    }

    fprintf(stderr, "worker %d (pid %d): exiting\n",
            worker_id, getpid());
    exit(0);
}

/* ---- Coordinator ----------------------------------------------- */

static pid_t spawn_worker(int worker_id, const char *img_path)
{
    pid_t pid = fork();
    if (pid < 0) {
        perror("fork");
        return -1;
    }
    if (pid == 0) {
        /* Child: reset signal handlers to default */
        signal(SIGCHLD, SIG_DFL);
        signal(SIGTERM, handle_sigterm);
        worker_main(worker_id, img_path);
        /* worker_main does not return */
        exit(1);
    }
    /* Parent */
    return pid;
}

/* Fork a worker into slot w.  On failure the slot is left empty (pid 0). */
static int start_worker(struct worker_info *w, int worker_id,
                        const char *img_path)
{
    pid_t pid = spawn_worker(worker_id, img_path);
    if (pid < 0) {
        w->pid = 0;
        return -1;
    }
    w->pid = pid;
    w->started = now_mono();
    return 0;
}

/*
 * Reap exited children and respawn if needed.
 * Must loop because SIGCHLD is not queued — multiple children
 * dying at once can produce a single signal (Kerrisk Ch. 26).
 */
static void reap_children(struct worker_info *workers, int num_workers,
                          const char *img_path)
{
    pid_t pid;
    int status;

    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        for (int i = 0; i < num_workers; i++) {
            if (workers[i].pid != pid)
                continue;

            if (WIFEXITED(status)) {
                fprintf(stderr, "coordinator: worker %d (pid %d) "
                        "exited with status %d\n",
                        i, pid, WEXITSTATUS(status));
            } else if (WIFSIGNALED(status)) {
                fprintf(stderr, "coordinator: worker %d (pid %d) "
                        "killed by signal %d\n",
                        i, pid, WTERMSIG(status));
            }

            workers[i].pid = 0;

            /* Crash-loop guard: give up on a slot that keeps dying at startup */
            if (now_mono() - workers[i].started < RAPID_EXIT_SECS)
                workers[i].rapid_exits++;
            else
                workers[i].rapid_exits = 0;

            if (workers[i].rapid_exits >= MAX_RAPID_EXITS) {
                fprintf(stderr, "coordinator: worker %d exited %d times "
                        "right after starting, not respawning\n",
                        i, workers[i].rapid_exits);
                workers[i].respawn = 0;
            }

            /* Never respawn once SIGTERM has been received */
            if (workers[i].respawn && !got_sigterm) {
                fprintf(stderr, "coordinator: respawning worker %d\n", i);
                if (start_worker(&workers[i], i, img_path) < 0) {
                    fprintf(stderr, "coordinator: respawn of worker %d "
                            "failed, slot left empty\n", i);
                    workers[i].respawn = 0;
                }
            }
            break;
        }
    }
}

static void shutdown_workers(struct worker_info *workers, int num_workers)
{
    for (int i = 0; i < num_workers; i++) {
        workers[i].respawn = 0;
        if (workers[i].pid > 0) {
            kill(workers[i].pid, SIGTERM);
        }
    }

    /* Wait for all workers to exit; retry if interrupted by a signal */
    for (int i = 0; i < num_workers; i++) {
        if (workers[i].pid > 0) {
            while (waitpid(workers[i].pid, NULL, 0) < 0 && errno == EINTR)
                ;
            workers[i].pid = 0;
        }
    }
}

int octofs_coordinator_run(const char *img_path, uint16_t port,
                           int num_workers)
{
    if (num_workers > MAX_WORKERS) {
        fprintf(stderr, "coordinator: max %d workers\n", MAX_WORKERS);
        return -1;
    }

    fprintf(stderr, "coordinator (pid %d): image=%s port=%u workers=%d\n",
            getpid(), img_path, port, num_workers);

    /* Install signal handlers */
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sigemptyset(&sa.sa_mask);

    sa.sa_handler = handle_sigchld;
    sa.sa_flags = SA_RESTART | SA_NOCLDSTOP;
    sigaction(SIGCHLD, &sa, NULL);

    sa.sa_handler = handle_sigterm;
    sa.sa_flags = 0;
    sigaction(SIGTERM, &sa, NULL);

    /*
     * Block SIGCHLD and SIGTERM before forking.  They stay pending
     * until sigsuspend() below, so none can slip in between the
     * flag check and the wait.
     */
    sigset_t block, orig, wait_mask;
    sigemptyset(&block);
    sigaddset(&block, SIGCHLD);
    sigaddset(&block, SIGTERM);
    sigprocmask(SIG_BLOCK, &block, &orig);

    wait_mask = orig;
    sigdelset(&wait_mask, SIGCHLD);
    sigdelset(&wait_mask, SIGTERM);

    /* Spawn workers */
    struct worker_info workers[MAX_WORKERS];
    memset(workers, 0, sizeof(workers));

    for (int i = 0; i < num_workers; i++) {
        workers[i].respawn = 1;
        if (start_worker(&workers[i], i, img_path) < 0) {
            fprintf(stderr, "coordinator: failed to spawn worker %d\n", i);
            shutdown_workers(workers, num_workers);
            sigprocmask(SIG_SETMASK, &orig, NULL);
            return -1;
        }
    }

    /*
     * TODO (Sprint 3):
     *   - Call octofs_server_listen(port) to bind the socket
     *   - Accept connections and route requests to workers
     *   - Implement heartbeat-based hang detection
     *   - Implement duplicate reply cache
     *
     * For now, just sit in a loop monitoring workers.
     */
    (void)port;

    fprintf(stderr, "coordinator: all workers running, entering main loop\n");

    while (!got_sigterm) {
        sigsuspend(&wait_mask);  /* atomically unblock + wait */

        if (got_sigchld) {
            got_sigchld = 0;
            reap_children(workers, num_workers, img_path);
        }
    }

    fprintf(stderr, "coordinator: shutting down\n");
    shutdown_workers(workers, num_workers);
    sigprocmask(SIG_SETMASK, &orig, NULL);
    fprintf(stderr, "coordinator: all workers stopped, exiting\n");

    return 0;
}
