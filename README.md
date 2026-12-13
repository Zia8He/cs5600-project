# Project G.8: Concurrent File Server (OctoFS)

OctoFS is a concurrent file server developed for CS5600 Computer Systems at Northeastern University. It implements an NFS-like protocol (LOOKUP, READ, WRITE, STAT, CREATE) over TCP, storing files in a custom disk image. The project compares two server architectures: a centralized thread-pool baseline and an octopus-inspired design where a coordinator process supervises independent worker processes, so a crash in one worker is contained and recovered without stopping the others.

## Implementation Language

**C (C11).** This choice is final for the rest of the project. C matches OSTEP and most reference implementations we studied, and gives us direct access to `fork()`, signals, and sockets, which our process-based worker design depends on.

## Build

Requirements: Linux, `gcc`, `make`.

```bash
make          # builds ./octofs and ./octofs-client
make clean    # removes object files and binaries
```

The build uses `-Wall -Wextra -Werror -std=c11`, so any warning fails the build.

## Run

Create a disk image (refuses to overwrite an existing file):

```bash
./octofs mkfs disk.img 1024          # 1024 blocks x 4096 bytes = 4 MB image
```

Start the coordinator server with N worker processes (max 16):

```bash
./octofs server disk.img 9000 4      # image, port, number of workers
```

Start the thread-pool baseline server with N threads (max 64):

```bash
./octofs baseline disk.img 9000 4    # image, port, number of threads
```

Stop either server cleanly:

```bash
kill <pid>                           # SIGTERM: clean shutdown
```

Run a single client operation:

```bash
./octofs-client 127.0.0.1 9000 ping
./octofs-client 127.0.0.1 9000 create 1 1 hello.txt
./octofs-client 127.0.0.1 9000 lookup 1 1 hello.txt
./octofs-client 127.0.0.1 9000 write <ino> <gen> 0 "hello world"
./octofs-client 127.0.0.1 9000 read <ino> <gen> 0 11
./octofs-client 127.0.0.1 9000 stat <ino> <gen>
```

## Architecture

### Baseline: Thread Pool (`src/baseline.c`)

A single acceptor thread accepts connections and enqueues connected sockets onto a shared, bounded FIFO (capacity 256). A fixed pool of worker threads dequeue sockets and serve each connection to completion. When the queue is full the acceptor blocks, applying back pressure. All threads share a single open file descriptor to the disk image; the filesystem layer uses positional `pread`/`pwrite`, so concurrent threads do not corrupt the file offset.

### Coordinator: Octopus Architecture (`src/coordinator.c`)

The coordinator is the parent process. It `fork()`s N worker processes, each connected via a Unix socketpair. The coordinator accepts client connections, routes requests to workers in round-robin order, and monitors them through two mechanisms:

- **SIGCHLD** for crash detection (immediate)
- **Watchdog timer** for hang detection (2 s timeout)

When a worker dies, the coordinator:

1. Drains any replies still in the socket buffer.
2. Checks the shared duplicate reply cache (DRC) for completed requests.
3. Redispatches in-progress requests to a live worker (with a retry limit to prevent "query of death" loops).
4. Respawns a new worker via `fork()`, with a crash-loop guard (5 rapid exits stops respawning).

The DRC is a fixed-size array in `mmap(MAP_SHARED)` memory. Each worker writes its entries with atomic state transitions (EMPTY, IN\_PROGRESS, DONE), and the coordinator reads them lock-free after a crash. For CREATE operations that were in-progress when the worker died, the coordinator falls back to a LOOKUP of the same name, since the file may already exist on disk.

### Filesystem (`src/fs.c`)

All five operations (LOOKUP, READ, WRITE, STAT, CREATE) are fully implemented. Concurrency control uses `fcntl` advisory locks on the disk image file: shared locks for reads, exclusive locks for writes and creates. This serializes access across worker processes without shared-memory mutexes.

### Networking (`src/server.c`)

Socket setup, request/response framing, and dispatch logic. All sends use `MSG_NOSIGNAL` to prevent SIGPIPE from killing the process when a client disconnects. Header and payload are sent as a single `send()` call to avoid Nagle stalls.

## On-Disk Format

The disk image layout (defined in `src/octofs_disk.h`):

| Region | Location |
| --- | --- |
| Superblock | Block 0 |
| Block bitmap | Blocks 1 .. B |
| Inode table | Blocks B+1 .. B+I |
| Data blocks | Blocks B+I+1 .. end |

Block size is 4096 bytes. Inodes are 128 bytes (32 per block) with 12 direct block pointers and 1 single-indirect pointer. Directory entries are fixed-size at 264 bytes (4 + 4 + 256). Inode 0 is reserved; inode 1 is the root directory. Each inode carries a generation counter used in file handles to detect stale references.

## Wire Protocol

Clients communicate over TCP. Every message is a 16-byte header followed by a variable-length payload (max 4352 bytes). All integers are in host byte order.

```
request header (16 bytes):
    uint64_t req_id;       // unique per request (for DRC)
    uint32_t op;           // 1=LOOKUP 2=READ 3=WRITE 4=STAT 5=CREATE
    uint32_t payload_len;  // bytes following this header

response header (16 bytes):
    uint64_t req_id;       // echoed from request
    uint32_t status;       // 0=OK 1=ENOTFOUND 2=EIO 3=ENOSPACE
                           // 4=EINVAL 5=ESTALE 6=ENOTDIR 7=EISDIR
    uint32_t payload_len;  // bytes following this header
```

A file handle is `fhandle_t { uint32_t ino; uint32_t gen; }`. The full struct definitions are in `src/octofs_proto.h`.

| Op | Request payload | Response payload |
| --- | --- | --- |
| CREATE (5) | `fhandle_t dir`, `uint32_t name_len`, name bytes | `fhandle_t fh` |
| LOOKUP (1) | `fhandle_t dir`, `uint32_t name_len`, name bytes | `fhandle_t fh` |
| READ (2) | `fhandle_t fh`, `uint64_t offset`, `uint32_t length`, pad | raw data bytes |
| WRITE (3) | `fhandle_t fh`, `uint64_t offset`, `uint32_t length`, pad, data | `uint32_t bytes_written`, pad |
| STAT (4) | `fhandle_t fh` | type, permissions, link\_count, size, atime, mtime, ctime |

## Benchmarks

Automated black-box benchmarks live in `benchmarks/`. See `benchmarks/README.md` for full usage.

```bash
bash benchmarks/run_bench.sh [TRIALS] [OPS] [CLIENT_COUNTS]
bash benchmarks/run_fault.sh [TRIALS]
bash benchmarks/run_fault_baseline.sh [TRIALS]
bash benchmarks/run_hang.sh [TRIALS]
bash benchmarks/run_integrity.sh
python3 benchmarks/analyze.py [RUN_DIR]
```

### Concurrent Performance

150 trials across both architectures, 1 to 16 concurrent clients, 18.6 million total operations. Both architectures use 4 workers, 32 MiB image, 4096-byte operations, 64 shared files. 5 trials per configuration with mean and standard deviation.

The baseline peaks at 418k ops/s (4 clients, read) due to its lightweight in-process dispatch. The coordinator peaks at 130k ops/s (16 clients, write), limited by the inter-process socketpair hop and fcntl lock serialization.

### Fault Injection and MTTR

5 trials with 2 coordinator workers; worker SIGKILL at 1.5 s into a 3 s mixed workload.

MTTR: 0.83 +/- 0.38 ms (sub-millisecond recovery). All trials: 0 failed operations, 1 request redispatched per trial.

Under the same fault on the same VM, the baseline (whole process killed, restarted at once by a supervisor loop, client reconnects and retries) recovered in 3.31 +/- 0.34 ms, and a repeated coordinator run in 0.96 +/- 0.33 ms, both with 0 failed operations. A hang test (worker stops responding; watchdog with 2 s timeout) recovered in 2029 to 2065 ms with 0 failed operations. Details in `benchmarks/README.md`.

### Deterministic Crash Tests

`OCTOFS_FAULT=crash_after_write`: worker killed after `pwrite()` but before reply. Coordinator returns cached reply via DRC (1 hit). Data verified correct, written exactly once.

`OCTOFS_FAULT=crash_after_create`: worker killed after file creation but before reply. Coordinator recovers via LOOKUP fallback. File created exactly once.

### Concurrent Write Integrity

Tested both architectures with 1, 2, 4, 8, and 16 concurrent clients using distinct byte patterns. 12,400 writes, 12,400 immediate read checks, 72 final read checks. No data corruption detected.

### Evaluation Environment

The runs were collected on two VMs: VM A (Zijuan) for the single-client, fault and hang runs, and VM B (Xinyi) for the concurrency and integrity runs. Baseline and coordinator are compared only within a run. `benchmarks/README.md` lists which run came from which VM.

| Spec | VM A (Zijuan) | VM B (Xinyi) |
| --- | --- | --- |
| Architecture | ARM64 (aarch64) | ARM64 (aarch64) |
| CPU | Apple, 6 virtual CPUs | Apple, 4 virtual CPUs |
| Memory | 7.7 GiB | 7.7 GiB |
| OS | Ubuntu 24.04.5 LTS | Ubuntu 24.04.5 LTS |
| Kernel | 7.0.0-44-generic | 7.0.0-43-generic |

## Research Objectives

We compare a centralized thread-pool baseline against the octopus architecture under identical workloads, measuring:

- **Mean Time to Recovery (MTTR):** time from a worker crash until the client request stream resumes.
- **P99 Latency:** 99th percentile response time, measured with and without faults.
- **Throughput:** requests per second before, during, and after a fault.

The refined hypothesis and reasoning are in the Research Extension Update at the top of docs/bibliography.md.

## Open-Source Code and AI Tools

No third-party open-source code is included in this repository. Design ideas drawn from existing systems (NFS, the Linux `nfsd` duplicate reply cache, GlusterFS) are cited in the bibliography.

We used AI assistants (Claude, ChatGPT) for explaining concepts, verifying citations, drafting and reviewing code. All AI-assisted code was reviewed and tested by the team before merging. Individual reflections are in docs/ai-reflections.md.

## Contribution Tracker

[Contribution Tracker](https://northeastern-my.sharepoint.com/:x:/g/personal/grozenski_t_northeastern_edu/IQCC9JdYwMhySKi1MOg5RQxtASTgkifV4PXfncC85jjCeTw?e=E3EcTU)

## Deliverables

### Sprint 4

- Research extension: the coordinator-worker architecture in `src/coordinator.c`
  (implemented in Sprint 3; `src/baseline.c` is the base system), plus the
  `hang_on_read` fault-injection switch added in Sprint 4
- Baseline fault MTTR and hang recovery experiments:
  `benchmarks/run_fault_baseline.sh`, `benchmarks/run_hang.sh`
- Final paper: `docs/paper-final.pdf`
- Cumulative AI reflections: `docs/ai-reflections.md`
- Release tag: `v1.0-final`

### Sprint 3

- Functional base system: all five operations (LOOKUP, READ, WRITE, STAT, CREATE) implemented and tested
- Benchmark scripts and raw data in `benchmarks/`
- Paper draft (LaTeX source and PDF) in `docs/`
- AI Reflection Log with Sprint 3 entries
- Release tag: `v0.3-sprint3`

### Sprint 2

- Annotated Bibliography and Research Extension Update
- AI Reflection Log
- Updated UML sequence diagrams: Worker crash recovery, WRITE crash with reply-cache hit
- Skeleton code in `src/`
- Release tag: `v0.2-sprint2`

### Sprint 1

- Team Bio (PDF)
- Executive Summary and Research Proposal (PDF)
- Exploration: NFS and SMB, GlusterFS, CephFS, Comparative Analysis
- UML sequence diagrams: READ, WRITE, Fault Recovery
- Release tag: `v0.1-sprint1`
