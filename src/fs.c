#include "octofs.h"

int octofs_lookup(int img_fd, const fhandle_t *dir, const char *name, size_t name_len, fhandle_t *out)
{
    (void)img_fd;
    (void)dir;
    (void)name;
    (void)name_len;
    (void)out;
    return OCTOFS_EINVAL;
}

int octofs_read(int img_fd, const fhandle_t *fh, uint64_t offset, void *buf, uint32_t length, uint32_t *bytes_read)
{
    (void)img_fd;
    (void)fh;
    (void)offset;
    (void)buf;
    (void)length;
    (void)bytes_read;
    return OCTOFS_EINVAL;
}

int octofs_write(int img_fd, const fhandle_t *fh, uint64_t offset, const void *buf, uint32_t length, uint32_t *bytes_written)
{
    (void)img_fd;
    (void)fh;
    (void)offset;
    (void)buf;
    (void)length;
    (void)bytes_written;
    return OCTOFS_EINVAL;
}

int octofs_stat(int img_fd, const fhandle_t *fh, struct octofs_stat_resp *out)
{
    (void)img_fd;
    (void)fh;
    (void)out;
    return OCTOFS_EINVAL;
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
