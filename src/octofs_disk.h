#ifndef OCTOFS_DISK_H
#define OCTOFS_DISK_H

#include <stdint.h>

/*
 * OctoFS On-Disk Format
 *
 * Layout (block 0 is byte 0 of the image file):
 *
 *   Block 0              : Superblock
 *   Block 1 .. B         : Block bitmap  (1 bit per block)
 *   Block B+1 .. B+I     : Inode table   (fixed-size inodes, packed)
 *   Block B+I+1 .. end   : Data blocks
 *
 * All multi-byte integers are stored in host byte order.  The disk
 * image is not intended to be portable across architectures.
 */

#define OCTOFS_MAGIC       0x4F43544F  /* "OCTO" in ASCII */
#define OCTOFS_VERSION     1

#define BLOCK_SIZE         4096
#define INODE_SIZE         128
#define INODES_PER_BLOCK   (BLOCK_SIZE / INODE_SIZE)   /* 32 */

#define MAX_FILENAME       255
#define DIRECT_BLOCKS      12
#define ROOT_INODE         1   /* inode 0 is reserved / unused */
#define ROOT_GEN           1   /* initial generation for root inode */

/* ---- mkfs layout formulas -------------------------------------- */
/*
 * Given N = total_blocks:
 *   total_inodes  = N / 4
 *   bitmap_blocks = ceil(N / (BLOCK_SIZE * 8))
 *   inode_blocks  = ceil(total_inodes / INODES_PER_BLOCK)
 *
 * The root directory (inode 1) gets one pre-allocated data block
 * containing "." and ".." entries.
 */
#define DIV_CEIL(a, b) (((a) + (b) - 1) / (b))

/* ---------------- Superblock (fits in one block) ---------------- */

struct octofs_super {
    uint32_t magic;           /* OCTOFS_MAGIC                       */
    uint32_t version;         /* OCTOFS_VERSION                     */
    uint32_t block_size;      /* always BLOCK_SIZE for now          */
    uint32_t total_blocks;    /* total blocks in the image          */
    uint32_t total_inodes;    /* total inodes allocated             */
    uint32_t bitmap_start;    /* first block of block bitmap        */
    uint32_t bitmap_blocks;   /* number of blocks in bitmap         */
    uint32_t inode_start;     /* first block of inode table         */
    uint32_t inode_blocks;    /* number of blocks in inode table    */
    uint32_t data_start;      /* first data block                   */
    uint32_t free_blocks;     /* free block count (bookkeeping)     */
    uint32_t free_inodes;     /* free inode count (bookkeeping)     */
    uint8_t  pad[BLOCK_SIZE - 48];
};

/* ---------------- Inode (128 bytes) ----------------------------- */
/*
 * Fields are ordered by size (8-byte, then 4-byte, then 2-byte) to
 * avoid implicit alignment padding inserted by the compiler.
 */

#define INODE_FREE  0
#define INODE_FILE  1
#define INODE_DIR   2

struct octofs_inode {
    /* 8-byte fields first */
    uint64_t size;            /* file size in bytes                  */
    int64_t  atime;           /* access time   (unix timestamp)      */
    int64_t  mtime;           /* modify time                         */
    int64_t  ctime;           /* change time                         */
    /* 4-byte fields */
    uint32_t direct[DIRECT_BLOCKS];  /* direct block pointers        */
    uint32_t indirect;        /* single-indirect block pointer       */
    uint32_t link_count;
    uint32_t generation;      /* bumped on reuse; part of fhandle    */
    uint32_t uid;
    uint32_t gid;
    /* 2-byte fields */
    uint16_t type;            /* INODE_FREE / INODE_FILE / INODE_DIR */
    uint16_t permissions;     /* rwxrwxrwx as a 9-bit mask           */
    /* explicit pad to exactly INODE_SIZE */
    uint8_t  pad[24];
};

_Static_assert(sizeof(struct octofs_inode) == INODE_SIZE,
               "octofs_inode must be exactly 128 bytes");

/* ---------------- Directory entry ------------------------------- */
/*
 * Directories are regular data stored in an inode's blocks.
 * Each entry is fixed-size for simplicity (no packing).
 */

#define DIRENT_SIZE  264   /* 4 + 4 + 256 = 264 bytes */

struct octofs_dirent {
    uint32_t inode;           /* inode number; 0 = empty slot        */
    uint32_t name_len;        /* length of name (excl. NUL)          */
    char     name[MAX_FILENAME + 1];  /* NUL-terminated              */
};

_Static_assert(sizeof(struct octofs_dirent) == DIRENT_SIZE,
               "octofs_dirent must be exactly 264 bytes");

#endif /* OCTOFS_DISK_H */
