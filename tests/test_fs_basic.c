#include "octofs.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int main(void)
{
    const char *path = "/tmp/octofs_sprint3_basic.img";

    unlink(path);

    assert(octofs_mkfs(path, 1024) == 0);

    int fd = open(path, O_RDWR);
    assert(fd >= 0);

    fhandle_t root = {ROOT_INODE, ROOT_GEN};
    struct octofs_stat_resp st;

    /* Test 1: STAT root directory. */
    assert(octofs_stat(fd, &root, &st) == OCTOFS_OK);
    assert(st.type == INODE_DIR);
    assert(st.size == 2 * sizeof(struct octofs_dirent));
    printf("PASS: STAT root directory\n");

    /* Test 2: LOOKUP ".". */
    fhandle_t found;
    assert(octofs_lookup(fd, &root, ".", 1, &found) == OCTOFS_OK);
    assert(found.ino == ROOT_INODE);
    assert(found.gen == ROOT_GEN);
    printf("PASS: LOOKUP .\n");

    /* Test 3: LOOKUP "..". */
    assert(octofs_lookup(fd, &root, "..", 2, &found) == OCTOFS_OK);
    assert(found.ino == ROOT_INODE);
    printf("PASS: LOOKUP ..\n");

    /* Test 4: Missing file. */
    assert(octofs_lookup(fd, &root, "missing", 7, &found)
           == OCTOFS_ENOTFOUND);
    printf("PASS: LOOKUP missing file\n");

    /* Test 5: Stale file handle. */
    fhandle_t stale = {ROOT_INODE, ROOT_GEN + 1};
    assert(octofs_stat(fd, &stale, &st) == OCTOFS_ESTALE);
    printf("PASS: stale file handle\n");

    close(fd);
    unlink(path);

    printf("All basic filesystem tests passed!\n");
    return 0;
}
