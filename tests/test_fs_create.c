#define _POSIX_C_SOURCE 200809L
#include "octofs.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(void) {
    const char *path = "/tmp/octofs_create_test.img";
    unlink(path);
    assert(octofs_mkfs(path, 1024) == 0);
    int fd = open(path, O_RDWR);
    assert(fd >= 0);
    fhandle_t root = {ROOT_INODE, ROOT_GEN};
    fhandle_t fh, found;
    assert(octofs_create(fd, &root, "hello.txt", 9, &fh) == OCTOFS_OK);
    assert(octofs_lookup(fd, &root, "hello.txt", 9, &found) == OCTOFS_OK);
    assert(found.ino == fh.ino && found.gen == fh.gen);
    puts("PASS: CREATE and LOOKUP");
    assert(octofs_create(fd, &root, "hello.txt", 9, &found) == OCTOFS_EINVAL);
    puts("PASS: duplicate name rejected");
    const char *msg = "OctoFS Sprint 3";
    uint32_t n;
    assert(octofs_write(fd, &fh, 0, msg, (uint32_t)strlen(msg), &n) == OCTOFS_OK);
    char buf[64] = {0};
    assert(octofs_read(fd, &fh, 0, buf, sizeof(buf), &n) == OCTOFS_OK);
    assert(n == strlen(msg) && strcmp(buf, msg) == 0);
    puts("PASS: CREATE + WRITE + READ");
    struct octofs_stat_resp st;
    assert(octofs_stat(fd, &fh, &st) == OCTOFS_OK && st.size == strlen(msg));
    puts("PASS: CREATE + STAT");
    /* 20 entries force a directory entry to straddle a block boundary. */
    for (int i = 0; i < 24; ++i) {
        char name[32];
        int len = snprintf(name, sizeof(name), "file_%02d", i);
        assert(octofs_create(fd, &root, name, (size_t)len, &fh) == OCTOFS_OK);
        assert(octofs_lookup(fd, &root, name, (size_t)len, &found) == OCTOFS_OK);
        assert(fh.ino == found.ino);
    }
    puts("PASS: directory growth across blocks");
    close(fd);
    unlink(path);
    puts("All CREATE integration tests passed!");
    return 0;
}
