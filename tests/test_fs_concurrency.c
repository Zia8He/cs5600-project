#define _POSIX_C_SOURCE 200809L

#include "octofs.h"

#include <assert.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

/* Acquire or release a whole-image lock. */
static void set_lock(int fd, short type)
{
    struct flock lk = {0};
    lk.l_type = type;
    lk.l_whence = SEEK_SET;

    assert(fcntl(fd, F_SETLKW, &lk) == 0);
}

/* Verify that a filesystem operation respects image locks. */
static void test_lock(int fd, fhandle_t root, fhandle_t fh,
                      int op, short type, int blocked)
{
    int ready[2], done[2];

    assert(pipe(ready) == 0);
    assert(pipe(done) == 0);

    set_lock(fd, type);

    pid_t pid = fork();
    assert(pid >= 0);

    if (pid == 0) {
        close(ready[0]);
        close(done[0]);

        assert(write(ready[1], "R", 1) == 1);

        int rc;
        uint32_t n;
        char buf[32];
        fhandle_t found;
        struct octofs_stat_resp st;

        if (op == 0) {
            rc = octofs_read(fd, &fh, 0, buf, sizeof(buf), &n);
        } else if (op == 1) {
            rc = octofs_lookup(fd, &root, "hello.txt", 9, &found);
        } else if (op == 2) {
            rc = octofs_stat(fd, &fh, &st);
        } else if (op == 3) {
            rc = octofs_write(fd, &fh, 0, "hello", 5, &n);
        } else {
            rc = octofs_create(fd, &root, "new.txt", 7, &found);
        }

        assert(rc == OCTOFS_OK);
        assert(write(done[1], "D", 1) == 1);

        close(ready[1]);
        close(done[1]);
        _exit(0);
    }

    close(ready[1]);
    close(done[1]);

    char c;
    assert(read(ready[0], &c, 1) == 1);

    struct pollfd pfd = {
        .fd = done[0],
        .events = POLLIN
    };

    if (blocked) {
        /* Operation must wait while a conflicting lock exists. */
        assert(poll(&pfd, 1, 300) == 0);

        set_lock(fd, F_UNLCK);

        /* Operation must finish after the lock is released. */
        assert(poll(&pfd, 1, 5000) == 1);
    } else {
        /* Compatible shared locks must not block each other. */
        assert(poll(&pfd, 1, 5000) == 1);

        set_lock(fd, F_UNLCK);
    }

    assert(read(done[0], &c, 1) == 1);

    int status;
    assert(waitpid(pid, &status, 0) == pid);
    assert(WIFEXITED(status));
    assert(WEXITSTATUS(status) == 0);

    close(ready[0]);
    close(done[0]);
}

int main(void)
{
    const char *path = "/tmp/octofs_concurrency_test.img";

    unlink(path);
    assert(octofs_mkfs(path, 1024) == 0);

    int fd = open(path, O_RDWR);
    assert(fd >= 0);

    fhandle_t root = {ROOT_INODE, ROOT_GEN};
    fhandle_t fh;

    assert(octofs_create(fd, &root, "hello.txt", 9, &fh)
           == OCTOFS_OK);

    uint32_t n;
    assert(octofs_write(fd, &fh, 0, "hello", 5, &n)
           == OCTOFS_OK);

    /* Exclusive locks block read-only operations. */
    test_lock(fd, root, fh, 0, F_WRLCK, 1);
    puts("PASS: READ waits for exclusive lock");

    test_lock(fd, root, fh, 1, F_WRLCK, 1);
    puts("PASS: LOOKUP waits for exclusive lock");

    test_lock(fd, root, fh, 2, F_WRLCK, 1);
    puts("PASS: STAT waits for exclusive lock");

    /* Multiple processes can hold shared locks. */
    test_lock(fd, root, fh, 0, F_RDLCK, 0);
    puts("PASS: READ allows concurrent shared locks");

    test_lock(fd, root, fh, 1, F_RDLCK, 0);
    puts("PASS: LOOKUP allows concurrent shared locks");

    test_lock(fd, root, fh, 2, F_RDLCK, 0);
    puts("PASS: STAT allows concurrent shared locks");

    /* Shared locks block modifying operations. */
    test_lock(fd, root, fh, 3, F_RDLCK, 1);
    puts("PASS: WRITE waits for shared lock");

    test_lock(fd, root, fh, 4, F_RDLCK, 1);
    puts("PASS: CREATE waits for shared lock");

    close(fd);
    unlink(path);

    puts("All concurrency tests passed!");

    return 0;
}
