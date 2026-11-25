#define _POSIX_C_SOURCE 200809L

#include "octofs.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    const char *path = "/tmp/octofs_enospace_test.img";

    unlink(path);
    assert(octofs_mkfs(path, 1024) == 0);

    int fd = open(path, O_RDWR);
    assert(fd >= 0);

    fhandle_t root = {ROOT_INODE, ROOT_GEN};
    fhandle_t fh;
    struct octofs_stat_resp st;

    /* Fill the root directory up to the first block boundary. */
    int i = 0;

    while (1) {
        assert(octofs_stat(fd, &root, &st) == OCTOFS_OK);

        if (st.size + sizeof(struct octofs_dirent) > BLOCK_SIZE)
            break;

        char name[32];
        int len = snprintf(name, sizeof(name), "file_%d", i++);

        assert(octofs_create(fd, &root, name, (size_t)len, &fh)
               == OCTOFS_OK);
    }

    struct octofs_super before, after;

    assert(pread(fd, &before, sizeof(before), 0)
           == sizeof(before));

    assert(before.free_inodes > 0);

    /* Simulate a filesystem with no available data blocks. */
    before.free_blocks = 0;

    assert(pwrite(fd, &before, sizeof(before), 0)
           == sizeof(before));

    /* Repeated failed CREATE operations must not leak inodes. */
    for (int j = 0; j < 5; j++) {
        assert(octofs_create(fd, &root, "failed", 6, &fh)
               == OCTOFS_ENOSPACE);

        assert(pread(fd, &after, sizeof(after), 0)
               == sizeof(after));

        assert(after.free_inodes == before.free_inodes);
        assert(after.free_blocks == before.free_blocks);
    }

    puts("PASS: CREATE returns ENOSPACE");
    puts("PASS: No inode leak after repeated failures");
    puts("PASS: Free block count remains unchanged");

    assert(octofs_lookup(fd, &root, "failed", 6, &fh)
           == OCTOFS_ENOTFOUND);

    puts("PASS: Failed CREATE leaves no directory entry");

    struct octofs_stat_resp final_st;

    assert(octofs_stat(fd, &root, &final_st) == OCTOFS_OK);
    assert(final_st.size == st.size);

    puts("PASS: Parent directory size remains unchanged");

    close(fd);
    unlink(path);

    puts("All ENOSPACE regression tests passed!");

    return 0;
}
