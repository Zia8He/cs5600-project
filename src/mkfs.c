#define _POSIX_C_SOURCE 200809L
#include "octofs.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int octofs_mkfs(const char *path, uint32_t num_blocks)
{
    if (path == NULL || num_blocks == 0) {
        return -1;
    }

    uint32_t total_inodes = num_blocks / 4;
    uint32_t bitmap_blocks = DIV_CEIL(num_blocks, BLOCK_SIZE * 8);
    uint32_t inode_blocks = DIV_CEIL(total_inodes, INODES_PER_BLOCK);
    uint32_t data_start = 1 + bitmap_blocks + inode_blocks;

    // Need two inodes and at least one data block.
    if (total_inodes <= ROOT_INODE || data_start >= num_blocks) {
        return -1;
    }

    int fd = open(path, O_RDWR | O_CREAT | O_EXCL, 0644);
    if (fd < 0) {
        perror("open");
        return -1;
    }

    int result = -1;
    off_t image_size = (off_t)num_blocks * BLOCK_SIZE;

    // Allocate the disk image.
    if (ftruncate(fd, image_size) < 0) {
        perror("ftruncate");
        goto cleanup;
    }

    // Initialize the superblock.
    struct octofs_super sb = {0};
    sb.magic = OCTOFS_MAGIC;
    sb.version = OCTOFS_VERSION;
    sb.block_size = BLOCK_SIZE;
    sb.total_blocks = num_blocks;
    sb.total_inodes = total_inodes;
    sb.bitmap_start = 1;
    sb.bitmap_blocks = bitmap_blocks;
    sb.inode_start = 1 + bitmap_blocks;
    sb.inode_blocks = inode_blocks;
    sb.data_start = data_start;
    sb.free_blocks = num_blocks - data_start - 1;
    sb.free_inodes = total_inodes - 2;

    if (pwrite(fd, &sb, sizeof(sb), 0) != sizeof(sb)) {
        perror("write superblock");
        goto cleanup;
    }


    for (uint32_t block = 0; block <= data_start; block++) {
        uint32_t bitmap_block = block / (BLOCK_SIZE * 8);
        uint32_t byte_index = (block / 8) % BLOCK_SIZE;
        uint32_t bit_index = block % 8;

        if (bitmap_block != (block == 0 ? 0 :
                            (block - 1) / (BLOCK_SIZE * 8))) {
            // No action needed; bitmap blocks are handled below.
        }

        off_t offset = (off_t)(sb.bitmap_start + bitmap_block)
                       * BLOCK_SIZE + byte_index;

        uint8_t value = 0;
        if (pread(fd, &value, 1, offset) != 1) {
            perror("read bitmap");
            goto cleanup;
        }

        value |= (uint8_t)(1U << bit_index);

        if (pwrite(fd, &value, 1, offset) != 1) {
            perror("write bitmap");
            goto cleanup;
        }
    }

    // Initialize root directory inode.
    struct octofs_inode root = {0};
    root.type = INODE_DIR;
    root.permissions = 0755;
    root.link_count = 2;
    root.generation = ROOT_GEN;
    root.size = 2 * sizeof(struct octofs_dirent);
    root.direct[0] = data_start;

    time_t now = time(NULL);
    root.atime = now;
    root.mtime = now;
    root.ctime = now;

    off_t inode_offset = (off_t)sb.inode_start * BLOCK_SIZE
                         + ROOT_INODE * INODE_SIZE;

    if (pwrite(fd, &root, sizeof(root), inode_offset)
        != sizeof(root)) {
        perror("write root inode");
        goto cleanup;
    }

    // Add "." and ".." directory entries.
    struct octofs_dirent entries[2] = {0};

    entries[0].inode = ROOT_INODE;
    entries[0].name_len = 1;
    strcpy(entries[0].name, ".");

    entries[1].inode = ROOT_INODE;
    entries[1].name_len = 2;
    strcpy(entries[1].name, "..");

    off_t dir_offset = (off_t)data_start * BLOCK_SIZE;

    if (pwrite(fd, entries, sizeof(entries), dir_offset)
        != sizeof(entries)) {
        perror("write root directory");
        goto cleanup;
    }

    result = 0;

cleanup:
    close(fd);

    // Remove incomplete images if initialization failed.
    if (result != 0) {
        unlink(path);
    }

    return result;
}
