#define _POSIX_C_SOURCE 200809L
#include "octofs.h"

#include <stdint.h>
#include <fcntl.h>
#include <time.h>
#include <string.h>
#include <unistd.h>

/* Read and validate the filesystem superblock. */
static int read_super(int fd, struct octofs_super *sb)
{
    if (fd < 0 || sb == NULL) {
        return OCTOFS_EINVAL;
    }

    if (pread(fd, sb, sizeof(*sb), 0) != sizeof(*sb)) {
        return OCTOFS_EIO;
    }

    if (sb->magic != OCTOFS_MAGIC ||
        sb->version != OCTOFS_VERSION ||
        sb->block_size != BLOCK_SIZE ||
        sb->total_inodes <= ROOT_INODE ||
        sb->data_start >= sb->total_blocks ||
        sb->bitmap_start != 1 ||
        sb->bitmap_blocks == 0 ||
        sb->inode_start != sb->bitmap_start + sb->bitmap_blocks ||
        sb->inode_blocks == 0 ||
        sb->data_start != sb->inode_start + sb->inode_blocks ||
        (uint64_t)sb->inode_blocks * INODES_PER_BLOCK <
            sb->total_inodes) {
        return OCTOFS_EIO;
    }

    return OCTOFS_OK;
}

/* Read an inode from the inode table. */
static int read_inode(int fd, const struct octofs_super *sb,
                      uint32_t ino, struct octofs_inode *inode)
{
    if (ino == 0 || ino >= sb->total_inodes) {
        return OCTOFS_ENOTFOUND;
    }

    off_t offset = (off_t)sb->inode_start * BLOCK_SIZE
                 + (off_t)ino * INODE_SIZE;

    if (pread(fd, inode, sizeof(*inode), offset) != sizeof(*inode)) {
        return OCTOFS_EIO;
    }

    if (inode->type == INODE_FREE) {
        return OCTOFS_ENOTFOUND;
    }

    return OCTOFS_OK;
}

/* Validate the inode number and generation in a file handle. */
static int get_inode(int fd, const struct octofs_super *sb,
                     const fhandle_t *fh, struct octofs_inode *inode)
{
    if (fh == NULL || inode == NULL) {
        return OCTOFS_EINVAL;
    }

    int status = read_inode(fd, sb, fh->ino, inode);
    if (status != OCTOFS_OK) {
        return status;
    }

    if (inode->generation != fh->gen) {
        return OCTOFS_ESTALE;
    }

    return OCTOFS_OK;
}

/* Translate a logical block number into a disk block number. */
static int get_block(int fd, const struct octofs_super *sb,
                     const struct octofs_inode *inode,
                     uint64_t index, uint32_t *block)
{
    if (index < DIRECT_BLOCKS) {
        *block = inode->direct[index];
    } else {
        index -= DIRECT_BLOCKS;

        if (index >= BLOCK_SIZE / sizeof(uint32_t)) {
            return OCTOFS_EINVAL;
        }

        if (inode->indirect == 0) {
            *block = 0;
            return OCTOFS_OK;
        }

        if (inode->indirect < sb->data_start ||
            inode->indirect >= sb->total_blocks) {
            return OCTOFS_EIO;
        }

        off_t offset = (off_t)inode->indirect * BLOCK_SIZE
                     + (off_t)index * sizeof(uint32_t);

        if (pread(fd, block, sizeof(*block), offset) != sizeof(*block)) {
            return OCTOFS_EIO;
        }
    }

    if (*block != 0 &&
        (*block < sb->data_start || *block >= sb->total_blocks)) {
        return OCTOFS_EIO;
    }

    return OCTOFS_OK;
}

static int stat_internal(int img_fd, const fhandle_t *fh,
                struct octofs_stat_resp *out)
{
    if (fh == NULL || out == NULL) {
        return OCTOFS_EINVAL;
    }

    struct octofs_super sb;
    int status = read_super(img_fd, &sb);
    if (status != OCTOFS_OK) {
        return status;
    }

    struct octofs_inode inode;
    status = get_inode(img_fd, &sb, fh, &inode);
    if (status != OCTOFS_OK) {
        return status;
    }

    memset(out, 0, sizeof(*out));
    out->type = inode.type;
    out->permissions = inode.permissions;
    out->link_count = inode.link_count;
    out->size = inode.size;
    out->atime = inode.atime;
    out->mtime = inode.mtime;
    out->ctime = inode.ctime;

    return OCTOFS_OK;
}

static int lookup_internal(int img_fd, const fhandle_t *dir,
                  const char *name, size_t name_len,
                  fhandle_t *out)
{
    if (dir == NULL || name == NULL || out == NULL ||
        name_len == 0 || name_len > MAX_FILENAME ||
        memchr(name, '\0', name_len) != NULL ||
        memchr(name, '/', name_len) != NULL) {
        return OCTOFS_EINVAL;
    }

    struct octofs_super sb;
    int status = read_super(img_fd, &sb);
    if (status != OCTOFS_OK) {
        return status;
    }

    struct octofs_inode parent;
    status = get_inode(img_fd, &sb, dir, &parent);
    if (status != OCTOFS_OK) {
        return status;
    }

    if (parent.type != INODE_DIR) {
        return OCTOFS_ENOTDIR;
    }

    uint64_t entries = parent.size / sizeof(struct octofs_dirent);

    if (parent.size % sizeof(struct octofs_dirent) != 0) {
        return OCTOFS_EIO;
    }

    for (uint64_t i = 0; i < entries; i++) {
        uint64_t pos = i * sizeof(struct octofs_dirent);
        uint64_t index = pos / BLOCK_SIZE;
        uint32_t block;

        status = get_block(img_fd, &sb, &parent, index, &block);
        if (status != OCTOFS_OK) {
            return status;
        }

        if (block == 0) {
            return OCTOFS_EIO;
        }

        struct octofs_dirent entry;
        size_t inside = (size_t)(pos % BLOCK_SIZE);
        off_t offset = (off_t)block * BLOCK_SIZE + (off_t)inside;

        /* A directory entry may cross a block boundary. */
        if (inside + sizeof(entry) <= BLOCK_SIZE) {
            if (pread(img_fd, &entry, sizeof(entry), offset)
                != sizeof(entry)) {
                return OCTOFS_EIO;
            }
        } else {
            size_t first = BLOCK_SIZE - inside;
            uint32_t next_block;

            status = get_block(img_fd, &sb, &parent,
                               index + 1, &next_block);
            if (status != OCTOFS_OK) {
                return status;
            }

            if (next_block == 0) {
                return OCTOFS_EIO;
            }

            if (pread(img_fd, &entry, first, offset) != (ssize_t)first ||
                pread(img_fd, (char *)&entry + first,
                      sizeof(entry) - first,
                      (off_t)next_block * BLOCK_SIZE)
                      != (ssize_t)(sizeof(entry) - first)) {
                return OCTOFS_EIO;
            }
        }

        if (entry.inode == 0) {
            continue;
        }

        if (entry.name_len > MAX_FILENAME) {
            return OCTOFS_EIO;
        }

        if (entry.name_len == name_len &&
            memcmp(entry.name, name, name_len) == 0) {
            struct octofs_inode target;

            status = read_inode(img_fd, &sb, entry.inode, &target);
            if (status != OCTOFS_OK) {
                return status;
            }

            out->ino = entry.inode;
            out->gen = target.generation;
            return OCTOFS_OK;
        }
    }

    return OCTOFS_ENOTFOUND;
}

/* Internal READ implementation; caller holds the image lock. */
static int read_internal(int img_fd, const fhandle_t *fh,
                uint64_t offset, void *buf, uint32_t length,
                uint32_t *bytes_read)
{
    if (fh == NULL || bytes_read == NULL ||
        (length > 0 && buf == NULL)) {
        return OCTOFS_EINVAL;
    }

    *bytes_read = 0;

    struct octofs_super sb;
    int status = read_super(img_fd, &sb);
    if (status != OCTOFS_OK) {
        return status;
    }

    struct octofs_inode inode;
    status = get_inode(img_fd, &sb, fh, &inode);
    if (status != OCTOFS_OK) {
        return status;
    }

    if (inode.type != INODE_FILE) {
        return inode.type == INODE_DIR ?
               OCTOFS_EISDIR : OCTOFS_EINVAL;
    }

    if (offset >= inode.size || length == 0) {
        return OCTOFS_OK;
    }

    uint64_t available = inode.size - offset;
    uint64_t remaining = length;

    if (remaining > available) {
        remaining = available;
    }

    uint64_t max_size =
        (DIRECT_BLOCKS + BLOCK_SIZE / sizeof(uint32_t))
        * (uint64_t)BLOCK_SIZE;

    if (inode.size > max_size) {
        return OCTOFS_EIO;
    }

    while (remaining > 0) {
        uint64_t pos = offset + *bytes_read;
        uint64_t index = pos / BLOCK_SIZE;
        uint32_t inside = (uint32_t)(pos % BLOCK_SIZE);

        uint32_t chunk = BLOCK_SIZE - inside;
        if (chunk > remaining) {
            chunk = (uint32_t)remaining;
        }

        uint32_t block;
        status = get_block(img_fd, &sb, &inode, index, &block);
        if (status != OCTOFS_OK) {
            return status;
        }

        char *dst = (char *)buf + *bytes_read;

        if (block == 0) {
            /* Unallocated blocks read as zero-filled holes. */
            memset(dst, 0, chunk);
        } else {
            off_t disk_offset =
                (off_t)block * BLOCK_SIZE + inside;

            if (pread(img_fd, dst, chunk, disk_offset)
                != (ssize_t)chunk) {
                return OCTOFS_EIO;
            }
        }

        *bytes_read += chunk;
        remaining -= chunk;
    }

    return OCTOFS_OK;
}

/* Advisory whole-image lock: shared across worker processes. */
static int lock_image(int fd, short type)
{
    struct flock lk = {0};
    lk.l_type = type;
    lk.l_whence = SEEK_SET;
    return fcntl(fd, F_SETLKW, &lk) == 0 ? OCTOFS_OK : OCTOFS_EIO;
}

static void unlock_image(int fd)
{
    struct flock lk = {0};
    lk.l_type = F_UNLCK;
    lk.l_whence = SEEK_SET;
    (void)fcntl(fd, F_SETLK, &lk);
}

static int write_inode(int fd, const struct octofs_super *sb,
                       uint32_t ino, const struct octofs_inode *inode)
{
    off_t pos = (off_t)sb->inode_start * BLOCK_SIZE +
                (off_t)ino * INODE_SIZE;
    return pwrite(fd, inode, sizeof(*inode), pos) == sizeof(*inode)
           ? OCTOFS_OK : OCTOFS_EIO;
}

/* Bitmap bit 1 means allocated. The caller holds the image lock. */
static int allocate_block(int fd, struct octofs_super *sb, uint32_t *result)
{
    if (sb->free_blocks == 0) return OCTOFS_ENOSPACE;

    uint8_t bitmap[BLOCK_SIZE];
    uint32_t cached = UINT32_MAX;
    for (uint32_t b = sb->data_start; b < sb->total_blocks; b++) {
        uint32_t bm = b / (BLOCK_SIZE * 8U);
        if (bm >= sb->bitmap_blocks) return OCTOFS_EIO;
        if (bm != cached) {
            off_t pos = (off_t)(sb->bitmap_start + bm) * BLOCK_SIZE;
            if (pread(fd, bitmap, sizeof(bitmap), pos) != sizeof(bitmap))
                return OCTOFS_EIO;
            cached = bm;
        }
        uint32_t byte = (b / 8U) % BLOCK_SIZE;
        uint8_t mask = (uint8_t)(1U << (b % 8U));
        if ((bitmap[byte] & mask) != 0) continue;

        /* Initialize before publishing the allocation. */
        char zeros[BLOCK_SIZE] = {0};
        if (pwrite(fd, zeros, sizeof(zeros), (off_t)b * BLOCK_SIZE)
            != sizeof(zeros)) return OCTOFS_EIO;

        bitmap[byte] |= mask;
        off_t bm_pos = (off_t)(sb->bitmap_start + bm) * BLOCK_SIZE + byte;
        if (pwrite(fd, &bitmap[byte], 1, bm_pos) != 1) return OCTOFS_EIO;
        sb->free_blocks--;
        if (pwrite(fd, sb, sizeof(*sb), 0) != sizeof(*sb)) return OCTOFS_EIO;
        *result = b;
        return OCTOFS_OK;
    }
    return OCTOFS_ENOSPACE;
}

/* Resolve a file block, allocating it if absent. Caller holds lock. */
static int ensure_block(int fd, struct octofs_super *sb, uint32_t ino,
                        struct octofs_inode *inode, uint64_t index,
                        uint32_t *result)
{
    if (index >= DIRECT_BLOCKS + BLOCK_SIZE / sizeof(uint32_t))
        return OCTOFS_EINVAL;
    if (index < DIRECT_BLOCKS) {
        uint32_t *slot = &inode->direct[index];
        if (*slot == 0) {
            uint32_t b;
            int rc = allocate_block(fd, sb, &b);
            if (rc != OCTOFS_OK) return rc;
            *slot = b;
            rc = write_inode(fd, sb, ino, inode);
            if (rc != OCTOFS_OK) return rc;
        }
        *result = *slot;
        return OCTOFS_OK;
    }

    index -= DIRECT_BLOCKS;
    if (inode->indirect == 0) {
        uint32_t b;
        int rc = allocate_block(fd, sb, &b);
        if (rc != OCTOFS_OK) return rc;
        inode->indirect = b;
        rc = write_inode(fd, sb, ino, inode);
        if (rc != OCTOFS_OK) return rc;
    }
    if (inode->indirect < sb->data_start ||
        inode->indirect >= sb->total_blocks) return OCTOFS_EIO;

    off_t slot_pos = (off_t)inode->indirect * BLOCK_SIZE +
                     (off_t)index * sizeof(uint32_t);
    uint32_t b = 0;
    if (pread(fd, &b, sizeof(b), slot_pos) != sizeof(b)) return OCTOFS_EIO;
    if (b == 0) {
        int rc = allocate_block(fd, sb, &b);
        if (rc != OCTOFS_OK) return rc;
        if (pwrite(fd, &b, sizeof(b), slot_pos) != sizeof(b))
            return OCTOFS_EIO;
    }
    if (b < sb->data_start || b >= sb->total_blocks) return OCTOFS_EIO;
    *result = b;
    return OCTOFS_OK;
}

int octofs_write(int img_fd, const fhandle_t *fh,
                 uint64_t offset, const void *buf, uint32_t length,
                 uint32_t *bytes_written)
{
    if (fh == NULL || bytes_written == NULL ||
        (length > 0 && buf == NULL)) return OCTOFS_EINVAL;
    *bytes_written = 0;

    const uint64_t max_size =
        (DIRECT_BLOCKS + BLOCK_SIZE / sizeof(uint32_t)) * (uint64_t)BLOCK_SIZE;
    if (offset > max_size || (uint64_t)length > max_size - offset)
        return OCTOFS_EINVAL;

    int rc = lock_image(img_fd, F_WRLCK);
    if (rc != OCTOFS_OK) return rc;

    struct octofs_super sb;
    rc = read_super(img_fd, &sb);
    if (rc != OCTOFS_OK) goto done;
    struct octofs_inode inode;
    rc = get_inode(img_fd, &sb, fh, &inode);
    if (rc != OCTOFS_OK) goto done;
    if (inode.type != INODE_FILE) {
        rc = inode.type == INODE_DIR ? OCTOFS_EISDIR : OCTOFS_EINVAL;
        goto done;
    }
    if (length == 0) goto done;

    while (*bytes_written < length) {
        uint64_t pos = offset + *bytes_written;
        uint64_t index = pos / BLOCK_SIZE;
        uint32_t inside = (uint32_t)(pos % BLOCK_SIZE);
        uint32_t chunk = BLOCK_SIZE - inside;
        if (chunk > length - *bytes_written)
            chunk = length - *bytes_written;

        uint32_t block;
        rc = ensure_block(img_fd, &sb, fh->ino, &inode, index, &block);
        if (rc != OCTOFS_OK) break;
        off_t disk_pos = (off_t)block * BLOCK_SIZE + inside;
        if (pwrite(img_fd, (const char *)buf + *bytes_written,
                   chunk, disk_pos) != (ssize_t)chunk) {
            rc = OCTOFS_EIO;
            break;
        }
        *bytes_written += chunk;
        /* Publish successfully written bytes even after partial failure. */
        if (pos + chunk > inode.size) inode.size = pos + chunk;
        inode.mtime = inode.ctime = (int64_t)time(NULL);
        int save_rc = write_inode(img_fd, &sb, fh->ino, &inode);
        if (save_rc != OCTOFS_OK) {
            rc = save_rc;
            break;
        }
    }
done:
    unlock_image(img_fd);
    return rc;
}

/* CREATE is serialized with WRITE using the image-wide advisory lock. */
int octofs_create(int img_fd, const fhandle_t *dir, const char *name,
                  size_t name_len, fhandle_t *out)
{
    if (!dir || !name || !out || name_len == 0 ||
        name_len > MAX_FILENAME || memchr(name, 0, name_len) ||
        memchr(name, '/', name_len) ||
        (name_len == 1 && name[0] == '.') ||
        (name_len == 2 && name[0] == '.' && name[1] == '.'))
        return OCTOFS_EINVAL;
    int rc = lock_image(img_fd, F_WRLCK);
    if (rc != OCTOFS_OK) return rc;
    struct octofs_super sb;
    struct octofs_inode parent, child;
    uint32_t ino = 0;
    rc = read_super(img_fd, &sb);
    if (rc != OCTOFS_OK) goto done;
    rc = get_inode(img_fd, &sb, dir, &parent);
    if (rc != OCTOFS_OK) goto done;
    if (parent.type != INODE_DIR) { rc = OCTOFS_ENOTDIR; goto done; }
    fhandle_t existing;
    rc = lookup_internal(img_fd, dir, name, name_len, &existing);
    if (rc == OCTOFS_OK) { rc = OCTOFS_EINVAL; goto done; }
    if (rc != OCTOFS_ENOTFOUND) goto done;
    if (sb.free_inodes == 0) { rc = OCTOFS_ENOSPACE; goto done; }
    if (parent.size % sizeof(struct octofs_dirent)) { rc = OCTOFS_EIO; goto done; }
    /* Scan for a reusable empty directory slot. */
    uint64_t entry_pos = parent.size;
    for (uint64_t pos = 0; pos < parent.size; pos += sizeof(struct octofs_dirent)) {
        uint32_t block;
        rc = get_block(img_fd, &sb, &parent, pos / BLOCK_SIZE, &block);
        if (rc != OCTOFS_OK) goto done;
        if (!block) { rc = OCTOFS_EIO; goto done; }
        uint32_t old_ino;
        size_t inside = (size_t)(pos % BLOCK_SIZE);
        if (inside + sizeof(old_ino) > BLOCK_SIZE) { rc = OCTOFS_EIO; goto done; }
        if (pread(img_fd, &old_ino, sizeof(old_ino),
                  (off_t)block * BLOCK_SIZE + inside) != sizeof(old_ino)) {
            rc = OCTOFS_EIO; goto done;
        }
        if (!old_ino) { entry_pos = pos; break; }
    }
    const uint64_t max_size =
        (DIRECT_BLOCKS + BLOCK_SIZE / sizeof(uint32_t)) * (uint64_t)BLOCK_SIZE;
    if (entry_pos > max_size || sizeof(struct octofs_dirent) > max_size - entry_pos) {
        rc = OCTOFS_ENOSPACE; goto done;
    }
    /* Reserve a free inode; generation is incremented on reuse. */
    for (uint32_t i = ROOT_INODE + 1; i < sb.total_inodes; i++) {
        off_t off = (off_t)sb.inode_start * BLOCK_SIZE + (off_t)i * INODE_SIZE;
        if (pread(img_fd, &child, sizeof(child), off) != sizeof(child)) {
            rc = OCTOFS_EIO; goto done;
        }
        if (child.type == INODE_FREE) { ino = i; break; }
    }
    if (!ino) { rc = OCTOFS_ENOSPACE; goto done; }
    uint32_t gen = child.generation + 1;
    if (!gen) gen = 1;
    memset(&child, 0, sizeof(child));
    child.type = INODE_FILE;
    child.permissions = 0644;
    child.link_count = 1;
    child.generation = gen;
    child.atime = child.mtime = child.ctime = (int64_t)time(NULL);
    /* Reserve directory blocks before committing the child inode. */
    uint64_t first_block = entry_pos / BLOCK_SIZE;
    uint64_t last_block =
        (entry_pos + sizeof(struct octofs_dirent) - 1) / BLOCK_SIZE;

    uint32_t needed = 0;
    int need_indirect = 0;

    for (uint64_t i = first_block; i <= last_block; i++) {
        uint32_t block;
        rc = get_block(img_fd, &sb, &parent, i, &block);
        if (rc != OCTOFS_OK) goto done;

        if (block == 0) {
            needed++;
            if (i >= DIRECT_BLOCKS && parent.indirect == 0)
                need_indirect = 1;
        }
    }

    needed += (uint32_t)need_indirect;

    if (sb.free_blocks < needed) {
        rc = OCTOFS_ENOSPACE;
        goto done;
    }

    for (uint64_t i = first_block; i <= last_block; i++) {
        uint32_t block;
        rc = ensure_block(img_fd, &sb, dir->ino, &parent, i, &block);
        if (rc != OCTOFS_OK) goto done;
    }
    struct octofs_dirent entry = {0};
    entry.inode = ino;
    entry.name_len = (uint32_t)name_len;
    memcpy(entry.name, name, name_len);
    /* Directory entries can straddle physical blocks. */
    size_t written = 0;
    while (written < sizeof(entry)) {
        uint64_t pos = entry_pos + written;
        uint32_t block;
        rc = ensure_block(img_fd, &sb, dir->ino, &parent, pos / BLOCK_SIZE, &block);
        if (rc != OCTOFS_OK) goto done;
        size_t inside = (size_t)(pos % BLOCK_SIZE);
        size_t chunk = BLOCK_SIZE - inside;
        if (chunk > sizeof(entry) - written) chunk = sizeof(entry) - written;
        if (pwrite(img_fd, (const char *)&entry + written, chunk,
                   (off_t)block * BLOCK_SIZE + inside) != (ssize_t)chunk) {
            rc = OCTOFS_EIO; goto done;
        }
        written += chunk;
    }
    /* Commit the child only after the directory entry is written. */
    rc = write_inode(img_fd, &sb, ino, &child);
    if (rc != OCTOFS_OK) goto done;

    sb.free_inodes--;
    if (pwrite(img_fd, &sb, sizeof(sb), 0) != sizeof(sb)) {
        rc = OCTOFS_EIO;
        goto done;
    }

    if (entry_pos + sizeof(entry) > parent.size)
        parent.size = entry_pos + sizeof(entry);
    parent.mtime = parent.ctime = (int64_t)time(NULL);
    rc = write_inode(img_fd, &sb, dir->ino, &parent);
    if (rc != OCTOFS_OK) goto done;
    out->ino = ino;
    out->gen = gen;
    rc = OCTOFS_OK;
done:
    unlock_image(img_fd);
    return rc;
}


/* Public LOOKUP: hold a shared lock throughout directory traversal. */
int octofs_lookup(int img_fd, const fhandle_t *dir,
                  const char *name, size_t name_len,
                  fhandle_t *out)
{
    if (img_fd < 0 || !dir || !name || !out ||
        name_len == 0 || name_len > MAX_FILENAME)
        return OCTOFS_EINVAL;

    int rc = lock_image(img_fd, F_RDLCK);
    if (rc != OCTOFS_OK)
        return rc;

    rc = lookup_internal(img_fd, dir, name, name_len, out);

    unlock_image(img_fd);
    return rc;
}

/* Public READ: prevent concurrent modification during data reads. */
int octofs_read(int img_fd, const fhandle_t *fh,
                uint64_t offset, void *buf, uint32_t length,
                uint32_t *bytes_read)
{
    if (!bytes_read)
        return OCTOFS_EINVAL;

    *bytes_read = 0;

    if (img_fd < 0 || !fh || (length > 0 && !buf))
        return OCTOFS_EINVAL;

    int rc = lock_image(img_fd, F_RDLCK);
    if (rc != OCTOFS_OK)
        return rc;

    rc = read_internal(img_fd, fh, offset, buf,
                       length, bytes_read);

    unlock_image(img_fd);
    return rc;
}

/* Public STAT: read a consistent snapshot of inode metadata. */
int octofs_stat(int img_fd, const fhandle_t *fh,
                struct octofs_stat_resp *out)
{
    if (img_fd < 0 || !fh || !out)
        return OCTOFS_EINVAL;

    int rc = lock_image(img_fd, F_RDLCK);
    if (rc != OCTOFS_OK)
        return rc;

    rc = stat_internal(img_fd, fh, out);

    unlock_image(img_fd);
    return rc;
}

int octofs_create(int img_fd, const fhandle_t *dir, const char *name,
                  size_t name_len, fhandle_t *out)
{
    (void)img_fd;
    (void)dir;
    (void)name;
    (void)name_len;
    (void)out;
    return OCTOFS_EINVAL;
}
