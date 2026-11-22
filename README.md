# Project G.8: Concurrent File Server (OctoFS)

**OctoFS** is a concurrent file server developed for CS5600 Computer Systems at Northeastern University. It explores an octopus-inspired fault-isolation architecture: a coordinator process supervises independent worker processes, so a crash in one worker is contained and recovered without stopping the others.

## Implementation Language

**C (C11).** This choice is final for the rest of the project. C matches OSTEP and most reference implementations we studied, and gives us direct access to `fork()`, signals, and sockets, which our process-based worker design depends on.

## Build

Requirements: Linux, `gcc`, `make`.

```bash
make          # builds ./octofs from src/
make clean    # removes object files and the binary
```

The build uses `-Wall -Wextra -Werror -std=c11`, so any warning fails the build.

## Run

Create a disk image (refuses to overwrite an existing file):

```bash
./octofs mkfs disk.img 1024          # 1024 blocks x 4096 bytes = 4 MB image
```

Start the server with a coordinator and N worker processes (max 16):

```bash
./octofs server disk.img 9000 4      # image, port, number of workers
```

Stop it cleanly from another terminal:

```bash
kill <coordinator_pid>               # SIGTERM: coordinator stops all workers, then exits
```

To see crash recovery, kill one worker with `kill -9 <worker_pid>`; the coordinator logs the exit and respawns that worker.

## Thread-Pool Baseline Server

`src/baseline.c` provides a second, simpler server: a centralized
producer/consumer thread pool. A single acceptor thread accepts connections
and enqueues the connected sockets onto one shared, bounded FIFO; a fixed pool
of worker threads dequeue a socket, serve it to completion, then take the
next. When the queue is full the acceptor blocks, which applies back pressure
instead of letting the connection queue grow uncapped. This is the baseline we
compare the octopus architecture against.

```bash
./octofs baseline disk.img 9000 4    # image, port, number of threads
```

Stop it with `kill <pid>` or Ctrl-C. The threads share no per-client state:
each connection has its own request/response buffers, and the disk image is
opened once and shared as a single descriptor (the filesystem layer uses
positional `pread`/`pwrite`, so concurrent threads do not corrupt the offset).

## Client Wire Protocol

Clients talk to the server over a TCP socket. Every message is a 16-byte header
followed by a variable-length payload; all integers are in host byte order
(client and server run on the same machine). The maximum payload is 4352 bytes
(`BLOCK_SIZE + 256`).

```
request header (16 bytes):
    uint64_t req_id;       // client-chosen id, echoed in the reply
    uint32_t op;           // 1=LOOKUP  2=READ  3=WRITE  4=STAT
    uint32_t payload_len;  // bytes following the header

response header (16 bytes):
    uint64_t req_id;       // echo of the request id
    uint32_t status;       // 0=OK 1=ENOTFOUND 2=EIO 3=ENOSPACE
                           // 4=EINVAL 5=ESTALE 6=ENOTDIR 7=EISDIR
    uint32_t payload_len;  // bytes following the header
```

A file handle is `fhandle_t { uint32_t ino; uint32_t gen; }` (inode number plus
generation counter). The exact struct definitions are in `src/octofs_proto.h`:

| Op | Request payload | Response payload |
|---|---|---|
| LOOKUP (1) | `fhandle_t dir`, `uint32_t name_len`, `name_len` bytes of name | `fhandle_t fh` |
| READ (2) | `fhandle_t fh`, `uint64_t offset`, `uint32_t length`, `uint32_t pad` | `length` bytes of file data |
| WRITE (3) | `fhandle_t fh`, `uint64_t offset`, `uint32_t length`, `uint32_t pad`, `length` bytes of data | `uint32_t bytes_written`, `uint32_t pad` |
| STAT (4) | `fhandle_t fh` | `struct octofs_stat_resp` (type, permissions, link_count, size, atime, mtime, ctime) |

The server validates every request length before dispatch and replies
`OCTOFS_EINVAL` to malformed requests. The filesystem operations themselves are
still stubs in `src/fs.c` (they return `OCTOFS_EINVAL`); the networking and
dispatch path is complete.

## Sprint 2 Status (Skeleton)

| Component | File | Owner | Status |
|---|---|---|---|
| On-disk format, protocol, shared API | `src/octofs_disk.h`, `src/octofs_proto.h`, `src/octofs.h` | Team (reviewed via PR) | Defined |
| Entry point / CLI parsing | `src/main.c` | Zijuan | Working |
| Disk image creation | `src/mkfs.c` | Xinyi | Working: superblock, block bitmap, inode table, root directory |
| Coordinator and workers | `src/coordinator.c` | Zijuan | Working: forks workers, respawns on crash (SIGCHLD), crash-loop guard, clean shutdown on SIGTERM |
| Sockets and request dispatch | `src/server.c` | Tyler | Socket and dispatch functions written; not yet wired into the coordinator |
| LOOKUP / READ / WRITE / STAT | `src/fs.c` | Tyler | Stubs returning `OCTOFS_EINVAL` |

Sprint 3 will connect the network path to the workers, implement the four operations, and add the duplicate reply cache and heartbeat detection.

## Research Objectives

We compare a centralized thread-pool baseline against the octopus architecture under identical workloads, measuring:

- **Mean Time to Recovery (MTTR):** time from a worker crash until the client request stream resumes.
- **P99 Latency:** 99th percentile response time, measured with and without faults.
- **Throughput:** requests per second before, during, and after a fault.

The refined hypothesis and the reasoning behind it are in the Research Extension Update at the top of [docs/bibliography.md](docs/bibliography.md).

## Open-Source Code and AI Tools

No third-party open-source code is included in this repository. Design ideas drawn from existing systems (NFS, the Linux `nfsd` duplicate reply cache, GlusterFS) are cited in the bibliography.

We used AI assistants (Claude, ChatGPT) for explaining concepts, verifying citations, drafting and reviewing code. All AI-assisted code was reviewed and tested by the team before merging. Individual reflections are in [docs/ai-reflections.md](docs/ai-reflections.md).

## Contribution Tracker

[Contribution Tracker](https://northeastern-my.sharepoint.com/:x:/g/personal/grozenski_t_northeastern_edu/IQCC9JdYwMhySKi1MOg5RQxtASTgkifV4PXfncC85jjCeTw?e=E3EcTU)

## Deliverables

**Sprint 2**

- [Annotated Bibliography and Research Extension Update](docs/bibliography.md)
- [AI Reflection Log](docs/ai-reflections.md)
- Updated UML sequence diagrams: [Normal READ](docs/uml_normal_read_flow.png), [Worker crash recovery](docs/uml_worker_crash_recovery.png), [WRITE crash with reply-cache hit](docs/uml_write_crash_cache_hit.png)
- Skeleton code in `src/`

**Sprint 1**

- Team Bio: team member backgrounds, responsibilities, individual project goals, and learning objectives
- Executive Summary & Research Proposal (PDF)
- Exploration: [NFS and SMB](docs/exploration.md), [GlusterFS](docs/glusterfs_exploration.md), [CephFS](docs/cephfs_exploration.md), [Comparative Analysis](docs/exploration_analysis.md)
- UML sequence diagrams: READ, WRITE, Fault Recovery
