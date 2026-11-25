#ifndef OCTOFS_PROTO_H
#define OCTOFS_PROTO_H

#include <stdint.h>
#include "octofs_disk.h"

/*
 * OctoFS Wire Protocol
 *
 * Every message is: fixed header (16 bytes) + variable payload.
 * The header carries a unique request ID (for the duplicate reply
 * cache), the operation or status code, and the payload length.
 *
 * All multi-byte integers are in host byte order (both sides are
 * on the same machine for this project).
 */

/* ---------------- File handle ----------------------------------- */
/*
 * Modeled on the NFS file handle: inode number + generation counter.
 * If a client presents a handle whose generation doesn't match the
 * current inode, the server returns OCTOFS_ESTALE.
 */

typedef struct {
    uint32_t ino;             /* inode number                        */
    uint32_t gen;             /* generation (from octofs_inode)       */
} fhandle_t;

/* ---------------- Operations ------------------------------------ */

enum octofs_op {
    OCTOFS_LOOKUP = 1,
    OCTOFS_READ   = 2,
    OCTOFS_WRITE  = 3,
    OCTOFS_STAT   = 4,
    OCTOFS_CREATE = 5,
};

/* ---------------- Error codes ----------------------------------- */

enum octofs_status {
    OCTOFS_OK        = 0,
    OCTOFS_ENOTFOUND = 1,     /* name not found / inode doesn't exist */
    OCTOFS_EIO       = 2,     /* disk I/O error                       */
    OCTOFS_ENOSPACE  = 3,     /* no free blocks or inodes              */
    OCTOFS_EINVAL    = 4,     /* bad argument (offset, length, etc.)   */
    OCTOFS_ESTALE    = 5,     /* file handle generation mismatch       */
    OCTOFS_ENOTDIR   = 6,     /* expected a directory, got a file       */
    OCTOFS_EISDIR    = 7,     /* expected a file, got a directory       */
};

/* ---------------- Message limits -------------------------------- */
 
#define OCTOFS_MAX_PAYLOAD  (BLOCK_SIZE + 256)

/* ---------------- Message headers ------------------------------- */

struct octofs_req_hdr {
    uint64_t req_id;          /* unique per request (for DRC)         */
    uint32_t op;              /* enum octofs_op                       */
    uint32_t payload_len;     /* bytes following this header          */
};

struct octofs_resp_hdr {
    uint64_t req_id;          /* echoed from request                  */
    uint32_t status;          /* enum octofs_status                   */
    uint32_t payload_len;     /* bytes following this header          */
};

/* ---------------- LOOKUP ---------------------------------------- */
/* Request payload:  fhandle_t (parent dir) + name (variable)       */
/* Response payload: fhandle_t (found entry)                        */

struct octofs_lookup_req {
    fhandle_t dir;            /* parent directory handle              */
    uint32_t  name_len;
    /* followed by name_len bytes of filename (no NUL on wire) */
};

struct octofs_lookup_resp {
    fhandle_t fh;             /* handle of the found file/dir         */
};

/* ---------------- CREATE ----------------------------------------- */
/* Request payload:  fhandle_t (parent dir) + name (variable)        */
/* Response payload: fhandle_t (created file)                        */

struct octofs_create_req {
    fhandle_t dir;            /* parent directory handle              */
    uint32_t  name_len;
    /* followed by name_len bytes of filename (no NUL on wire) */
};

struct octofs_create_resp {
    fhandle_t fh;             /* handle of the created file           */
};

/* ---------------- READ ------------------------------------------ */
/* Request payload:  fhandle_t + offset + length                    */
/* Response payload: raw data (length in resp_hdr.payload_len)      */

struct octofs_read_req {
    fhandle_t fh;
    uint64_t  offset;
    uint32_t  length;         /* bytes requested                      */
    uint32_t  pad;
};

/* response payload is just bytes, no wrapper struct needed */

/* ---------------- WRITE ----------------------------------------- */
/* Request payload:  fhandle_t + offset + length + data             */
/* Response payload: bytes_written                                  */

struct octofs_write_req {
    fhandle_t fh;
    uint64_t  offset;
    uint32_t  length;         /* bytes of data following this struct  */
    uint32_t  pad;
    /* followed by length bytes of data */
};

struct octofs_write_resp {
    uint32_t  bytes_written;
    uint32_t  pad;
};

/* ---------------- STAT ------------------------------------------ */
/* Request payload:  fhandle_t                                      */
/* Response payload: file attributes                                */

struct octofs_stat_req {
    fhandle_t fh;
};

struct octofs_stat_resp {
    uint16_t type;            /* INODE_FILE / INODE_DIR               */
    uint16_t permissions;
    uint32_t link_count;
    uint64_t size;
    int64_t  atime;
    int64_t  mtime;
    int64_t  ctime;
};

#endif /* OCTOFS_PROTO_H */
