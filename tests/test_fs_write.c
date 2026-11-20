#define _POSIX_C_SOURCE 200809L
#include "octofs.h"
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void) {
    const char *path = "/tmp/octofs_sprint3_write.img";
    unlink(path);
    assert(octofs_mkfs(path, 1024) == 0);
    int fd = open(path, O_RDWR);
    assert(fd >= 0);
    struct octofs_super sb;
    assert(pread(fd, &sb, sizeof(sb), 0) == sizeof(sb));
    struct octofs_inode ino = {0};
    ino.type = INODE_FILE;
    ino.permissions = 0644;
    ino.generation = 1;
    ino.link_count = 1;
    assert(pwrite(fd, &ino, sizeof(ino), (off_t)sb.inode_start * BLOCK_SIZE + 2 * INODE_SIZE) == sizeof(ino));
    fhandle_t fh = {2, 1};
    uint32_t n = 0;
    char buf[BLOCK_SIZE * 2 + 17];
    memset(buf, 'A', sizeof(buf));
    assert(octofs_write(fd, &fh, 0, buf, sizeof(buf), &n) == OCTOFS_OK);
    assert(n == sizeof(buf));
    char got[sizeof(buf)];
    assert(octofs_read(fd, &fh, 0, got, sizeof(got), &n) == OCTOFS_OK);
    assert(n == sizeof(got) && memcmp(buf, got, sizeof(buf)) == 0);
    puts("PASS: multi-block WRITE + READ");
    assert(octofs_write(fd, &fh, DIRECT_BLOCKS * BLOCK_SIZE + 9, "xyz", 3, &n) == OCTOFS_OK);
    assert(n == 3);
    assert(octofs_read(fd, &fh, DIRECT_BLOCKS * BLOCK_SIZE + 9, got, 3, &n) == OCTOFS_OK);
    assert(n == 3 && memcmp(got, "xyz", 3) == 0);
    puts("PASS: indirect WRITE + READ");
    assert(octofs_read(fd, &fh, 3 * BLOCK_SIZE, got, 32, &n) == OCTOFS_OK);
    assert(n == 32);
    for (uint32_t i = 0; i < n; i++) assert(got[i] == 0);
    puts("PASS: sparse hole zero-fill");
    struct octofs_stat_resp st;
    assert(octofs_stat(fd, &fh, &st) == OCTOFS_OK);
    assert(st.size == DIRECT_BLOCKS * BLOCK_SIZE + 12);
    puts("PASS: STAT size after WRITE");
    close(fd);
    unlink(path);
    puts("All WRITE tests passed!");
    return 0;
}
