#define _POSIX_C_SOURCE 200809L
#include "octofs.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    const char *path = "/tmp/octofs_sprint3_read.img";
    unlink(path);

    assert(octofs_mkfs(path, 1024) == 0);

    int fd = open(path, O_RDWR);
    assert(fd >= 0);

    struct octofs_super sb;
    assert(pread(fd, &sb, sizeof(sb), 0) == sizeof(sb));

    /* Manually initialize inode 2 for READ testing. */
    struct octofs_inode inode = {0};
    inode.type = INODE_FILE;
    inode.permissions = 0644;
    inode.generation = 1;
    inode.link_count = 1;
    inode.size = 11;
    inode.direct[0] = sb.data_start + 1;

    off_t inode_offset = (off_t)sb.inode_start * BLOCK_SIZE
                       + 2 * INODE_SIZE;

    assert(pwrite(fd, &inode, sizeof(inode), inode_offset)
           == sizeof(inode));

    const char *content = "hello world";
    off_t data_offset = (off_t)inode.direct[0] * BLOCK_SIZE;

    assert(pwrite(fd, content, 11, data_offset) == 11);

    fhandle_t fh = {2, 1};
    char buf[32] = {0};
    uint32_t n = 0;

    /* Test 1: Read complete file. */
    assert(octofs_read(fd, &fh, 0, buf, 11, &n) == OCTOFS_OK);
    assert(n == 11);
    assert(memcmp(buf, "hello world", 11) == 0);
    printf("PASS: READ complete file\n");

    /* Test 2: Read from offset. */
    memset(buf, 0, sizeof(buf));
    assert(octofs_read(fd, &fh, 6, buf, 5, &n) == OCTOFS_OK);
    assert(n == 5);
    assert(memcmp(buf, "world", 5) == 0);
    printf("PASS: READ with offset\n");

    /* Test 3: Read beyond EOF. */
    assert(octofs_read(fd, &fh, 100, buf, 10, &n) == OCTOFS_OK);
    assert(n == 0);
    printf("PASS: READ beyond EOF\n");

    /* Test 4: Read from directory. */
    fhandle_t root = {ROOT_INODE, ROOT_GEN};
    assert(octofs_read(fd, &root, 0, buf, 10, &n)
           == OCTOFS_EISDIR);
    printf("PASS: READ directory rejected\n");

    close(fd);
    unlink(path);

    printf("All READ tests passed!\n");
    return 0;
}
