# Annotated Bibliography — OctoFS

CS5600 Computer Systems, Project G.8: Concurrent File Server
Team: Zijuan He, Tyler Grozenski, Xinyi Jiang

---

## Research Extension Update

Our Sprint 1 hypothesis was that an octopus-style architecture of autonomous workers plus a
lightweight coordinator would reduce mean time to recovery and limit throughput degradation
under partial failure, compared to a centralized thread-pool server. Reading the literature did
not overturn that direction, but it changed four things: what we are allowed to claim as novel,
what the workers actually have to be, what we have to measure, and one correctness hole we had
not noticed.

**1. Prior art on the metaphor.** Our biological framing has a precedent we were unaware of in
Sprint 1. Octopus (Lu et al., USENIX ATC '17, source #4) is a distributed file system whose
authors state that they chose the name because the system performs remote direct access the way
an octopus uses its eight arms. The two systems draw different properties from the same animal,
and at different layers. Octopus uses the arms as an image of reach on the data path: clients
reach through RDMA directly into a shared persistent memory pool, bypassing the layering that
would otherwise sit between them and the data. OctoFS uses them as an image of autonomy on the
control path: each arm processes independently, so damage to one is contained rather than
propagated. We cite Octopus in our related work and state this distinction explicitly. Doing so
strengthens rather than weakens our position — it establishes that the metaphor has standing in
real systems research, and it gives us a concrete contrast against which to state what our
extension actually contributes.

**2. Isolation reducing MTTR is not a novel claim — the cost of isolation is the real question.**
Gray's 1985 Tandem report (source #3) already establishes the whole chain we were proposing:
decompose into fail-fast modules, isolate them by message passing, detect failure fast, restart
rather than repair, and treat availability as MTBF/(MTBF+MTTR). Production servers have shipped
this structure for decades; nginx's master process has supervised and respawned isolated workers
this way since 2004. So "isolated workers recover faster than a shared
pool" is settled, not a hypothesis. We are narrowing the research question to the tradeoff that
is *not* settled for a small file server: **what does isolation cost when nothing is failing?**
Partitioning one shared queue into N private queues removes a contention point but also removes
work-stealing, so a worker can sit idle while another one's queue backs up. Revised hypothesis:
the octopus architecture reduces MTTR by at least an order of magnitude under worker kill, at the
price of a measurable p99 latency penalty under normal load; the experiment is to find where that
crossover sits.

**3. Workers must be processes, not threads.** Sprint 1 said each worker runs "in its own
execution context," which we left vague. Gray's fail-fast argument depends on a hard isolation
boundary between modules, and in a UNIX server that boundary is the address space: a thread that
segfaults takes the whole process down with it, so a thread pool cannot contain a crash no matter
how the queues are arranged.
Scope change: OctoFS workers are separate processes created with `fork()`, the coordinator is the
parent, failure detection is `SIGCHLD` plus a heartbeat for hangs, and recovery is respawn. This
also makes fault injection honest — we kill a real process instead of simulating a failure.

**4. New correctness requirement we had missed: re-dispatch is not safe by default.** Our Sprint 1
recovery story was "the coordinator redistributes the dead worker's pending requests." Reading
the NFS paper (source #1) and the Linux `nfsd` duplicate reply cache (source #11) showed why that
is unsafe as written. If a worker dies after applying a WRITE but before replying, re-dispatching
that request applies it twice. NFS handles this with idempotent operations plus a server-side
duplicate reply cache keyed on the request XID. Scope addition: every OctoFS request carries a
unique request ID, and the coordinator keeps a small bounded reply cache so a re-dispatched
request that already completed returns the cached reply instead of re-executing. Birrell and
Nelson (source #2) is where this problem is first stated cleanly as the three possible outcomes
of a remote call: success, failure, and don't-know.

**5. One measurement confound we now control for.** Cloudflare's measurements (source #8) show
that switching from one shared accept queue to per-worker private queues changes the latency
distribution substantially even with no faults present, and not always for the better — the
average held but the spread grew. Our architecture makes exactly that change. So we cannot report
a single "OctoFS vs baseline" p99 number and attribute the difference to the fault-tolerance
design. Sprint 3's benchmark rig will measure the no-fault p99 of both architectures as a separate
control, so that the fault-condition comparison is isolated from the queueing change.

Scope items 1–5 from the Sprint 1 proposal stand. Items 6 and 7 below are added.

6. Add request IDs and a bounded duplicate reply cache in the coordinator; verify with a
   kill-after-write-before-reply fault that the file is written exactly once.
7. Collect no-fault p99 for both architectures as a control, separately from the fault-injection
   runs.

---

## Academic Papers

### [1] R. Sandberg, D. Goldberg, S. Kleiman, D. Walsh, and B. Lyon, "Design and Implementation of the Sun Network Filesystem," Proceedings of the Summer 1985 USENIX Conference, Portland, OR, June 1985, pp. 119–130. [Link](https://pdos.csail.mit.edu/archive/6.824-2005/papers/sandberg-nfs.pdf)

**Category:** Academic Paper (Classic/Foundational)

**Summary:** This paper describes the design and implementation of the Sun Network File System (NFS), which allows clients to access remote files through a common interface. It explains how a stateless server architecture and remote procedure calls simplify file sharing and recovery after server failures.

**Relevance:** NFS provides a useful reference for designing OctoFS's client-server protocol and file operations. Its approach to stateless requests and retransmission also helps us understand why duplicate requests must be handled carefully when a worker crashes during a WRITE operation.

### [2] A. D. Birrell and B. J. Nelson, "Implementing Remote Procedure Calls," ACM Transactions on Computer Systems, Vol. 2, No. 1, February 1984, pp. 39–59. [Link](https://dl.acm.org/doi/pdf/10.1145/2080.357392)

**Category:** Academic Paper

**Summary:** In this Academic paper, researchers built a remote-procedure-call package in their local network. The purpose was to make distributed communication between machines easy in that one machine could invoke a function on another machine. They attempted to establish an interface that a "program module" could implement thus abstracting away some of the more detailed communication-related code.

**Relevance:** This connects directly to our project, and my portion of it because we will need a system of remote procedure calling for our file system. Like in this research, it will need to be the case that all N worker nodes and N clients all have a shared language to communicate back and forth. NFS is built on ONC RPC so our file system will almost certainly need it's own primitive RPC system.

### [3] J. Gray, "Why Do Computers Stop and What Can Be Done About It?", Tandem Computers Technical Report 85.7, June 1985 (revised November 1985). [Link](https://pages.cs.wisc.edu/~remzi/Classes/739/Fall2018/Papers/gray85-easy.pdf)

**Category:** Academic Paper (Classic/Foundational) 

**Summary:** Gray analyzed seven months of real failure reports from Tandem NonStop systems and found that administration and software, not hardware, dominated outages. He then argues that the hardware fault-tolerance recipe, decompose into modules, make them fail fast, add spares, detect and reconfigure quickly, can be lifted into software as fail-fast modules communicating by messages, process pairs, and transactions. He also observes that most production software faults are transient, which is why restart-and-retry works at all.

**Relevance:** This is the theoretical backbone of our Research Extension, and finding it is what forced us to rewrite the hypothesis. Gray's process pairs are our worker/coordinator relationship; his fail-fast modules are why we moved from threads to processes; his MTBF/(MTBF+MTTR) framing is literally our MTTR metric. Because the architecture is forty years old and validated, we can no longer claim it as the novel part — the measurable contribution has to be the overhead it imposes on a small file server in the no-fault case, which Gray does not quantify for this workload.

### [4] Y. Lu, J. Shu, Y. Chen, and T. Li, "Octopus: an RDMA-enabled Distributed Persistent Memory File System," 2017 USENIX Annual Technical Conference (USENIX ATC '17), July 2017, pp. 773–785. [Link](https://www.usenix.org/conference/atc17/technical-sessions/presentation/lu)

**Category:** Academic Paper (Contemporary)

**Summary:** This paper introduces Octopus, a distributed file system that uses RDMA and persistent memory to improve data access performance. Its architecture allows clients to access remote storage efficiently while reducing communication and software overhead.

**Relevance:** Although Octopus and OctoFS share an octopus-inspired name, they focus on different architectural goals. Octopus emphasizes efficient remote data access, while our project explores independent worker processes, fault isolation, and recovery time. This comparison helps clarify the specific contribution of our research extension.

### [5] T. E. Anderson, M. Canini, J. Kim, D. Kostić, Y. Kwon, S. Peter, W. Reda, H. N. Schuh, and E. Witchel, "Assise: Performance and Availability via Client-local NVM in a Distributed File System," 14th USENIX Symposium on Operating Systems Design and Implementation (OSDI '20), November 2020, pp. 1011–1027. [Link](https://www.usenix.org/conference/osdi20/presentation/anderson)

**Category:** Academic Paper (Contemporary)

**Summary:** Assise argues that once persistent memory is fast and local, the right place to do filesystem IO is as close to the application as possible. It maintains client-local PMM as a linearizable, crash-recoverable cache backed by a replicated coherence protocol, and keeps consistency at IO-operation granularity rather than fixed blocks. Compared against Ceph/BlueStore, NFS, and Octopus, it reports large improvements in write latency and throughput, and roughly two orders of magnitude faster failover.

**Relevance:** This is the modern statement of the thesis our extension rests on, that locality plus replication buys availability, not just speed, and it is the paper that proves failover time is a first-class, publishable metric and not a side note. Their failover measurement methodology is the model for how we will measure MTTR: define recovery as the point where the client-observed request stream resumes, not the point where the server process restarts. Their evaluation also gave us the Octopus reference in the first place.

---

## Technical Books & Long-form References

### [6] M. Kerrisk, The Linux Programming Interface: A Linux and UNIX System Programming Handbook, No Starch Press, 2010. Chapters 24–26 (Process Creation, Process Termination, Monitoring Child Processes) and Chapter 60 (Sockets: Server Design). ISBN 978-1-59327-220-3. [Link](https://learning.oreilly.com/library/view/the-linux-programming/9781593272203/xhtml/cover.xhtml)

**Category:**  Book

**Summary:** This source has many relevant and useful chapters and is meant as a Linux programming guide. The chapters that discuss the process lifecycle, sockets, and filesystems in linux are a valuable reference for systems C programming.

**Relevance:** This source is relevant because it goes over several of the things needed to program this project. Since our research question involves isolating worker nodes server side, one way of achieving this would be to isolate worker nodes into their own processes. The chapters on socket programming and linux file systems will also be useful as a reference when developing our project.

### [7] M. K. McKusick, G. V. Neville-Neil, and R. N. M. Watson, The Design and Implementation of the FreeBSD Operating System, 2nd edition, Addison-Wesley Professional, September 2014. Chapter 9 (The Fast Filesystem, pp. 431–522) and Chapter 11 (The Network Filesystem, pp. 551–592). ISBN 978-0-321-96897-5. [Link](https://www.oreilly.com/library/view/design-and-implementation/9780133761825/)

**Category:** Book

**Summary:** This book explains the internal design of FreeBSD, including filesystem organization, storage management, and network filesystem implementation. The chapters on the Fast Filesystem and Network Filesystem describe how operating systems manage disk blocks, metadata, and remote file access.

**Relevance:** This reference is especially useful for my mkfs implementation in OctoFS, where I need to initialize the superblock, block bitmap, inode table, and root directory. It also provides background for understanding how our simplified disk layout relates to filesystem designs used in real operating systems.

---

## Engineering Blogs & Industry Deep-Dives

### [8] M. Majkowski, "Why does one NGINX worker take all the load?", Cloudflare Blog, October 23, 2017. [Link](https://blog.cloudflare.com/the-sad-state-of-linux-socket-balancing/)

**Category:** Blog

**Summary:** This blog post goes over load balancing and the problems that arise when you start to run more worker processes in linux. The authors contrasted two methods which they called "blocking-accept" vs "epoll-and-accept". Different approaches outlined worked better or worse for different workloads.

**Relevance:** This is directly applicable because we will be attempting a similar idea. This resource offers helpful code examples which demonstrate different approaches to workload scheduling and their performance implications.

### [9] V. Bartenev, "Thread Pools in NGINX Boost Performance 9x!", NGINX Blog, June 19, 2015. [Link](https://web.archive.org/web/2024/https://www.nginx.com/blog/thread-pools-boost-performance-9x/)

**Category:** Blog

**Summary:** Written by an nginx core developer, this explains why a single-threaded event loop collapses when a read() misses the page cache: the worker blocks on disk and every other connection it owns is stalled behind it. nginx 1.7.11 added thread pools so that blocking read() and sendfile() are handed to a separate pool of threads while the event loop keeps running. On a deliberately cache-hostile benchmark the throughput difference is about ninefold.

**Relevance:** Our workers do blocking disk IO against a disk image file, which is precisely the operation this post is about. It settles a design question for the baseline: a thread-pool server that does its file IO on the same threads that handle protocol work will have its latency dominated by disk stalls, not by lock contention, and we would end up measuring the wrong thing. It also gives us a concrete workload design for Sprint 3 — the fault-tolerance comparison is only interesting if the disk is actually a bottleneck, so our benchmark needs a working set larger than the page cache.

---

## Community Discourse

### [10] "How do SO_REUSEADDR and SO_REUSEPORT differ?", Stack Overflow question 14388706; canonical answer by user Mecki. [Link](https://stackoverflow.com/questions/14388706/socket-options-so-reuseaddr-and-so-reuseport-how-do-they-differ-do-they-mean-t)

**Category:** Community

**Summary:** A long, heavily cited answer that reconstructs why these two options exist and why they mean different things on BSD, Linux, and Windows. SO_REUSEADDR is mainly about rebinding an address still held by a socket in TIME_WAIT and about wildcard-versus-specific address conflicts; SO_REUSEPORT is about letting several sockets bind the identical address and port on purpose. The answer explains the history that produced the divergence rather than just listing behaviours.

**Relevance:** We picked this thread because it documents a design decision's reasoning, not just its outcome, which is what the assignment asks for. Practically, it resolved a question that came up in our first skeleton: whether each OctoFS worker should bind its own socket. The answer is that if we want the kernel to distribute connections to workers we need SO_REUSEPORT and not SO_REUSEADDR, and that the two are not interchangeable even though both are commonly set reflexively. It also explains the restart failure we hit while testing — the server refusing to rebind its port immediately after a kill is TIME_WAIT, which matters because MTTR is one of our headline numbers and an artificial two-minute rebind delay would corrupt it.

---

## Source Code Analysis

### [11] Linux kernel, nfsd_cache_lookup() in fs/nfsd/nfscache.c (the NFS duplicate reply cache). [Link](https://github.com/torvalds/linux/blob/master/fs/nfsd/nfscache.c)

**Category:** Source Code

**Summary:** This file implements the NFS duplicate reply cache which has to do with to fault recovery. The file takes the approach that idempotent operations can be retransmitted, for those that aren't the DRC or duplicate reply cache remembers recent requests to provide the original answer.

**Relevance:** This is closely related to our project because we will have to account for what happens when worker crashes mid-request. It clearly separates what is safe to retry and what special cases need to be taken into account. We will need to decide whether we will need to hold a global DRC in shared mutable state or handle this per process.

### [12] GlusterFS, dht_layout_search() in xlators/cluster/dht/src/dht-layout.c, and the hash computation in dht-hashfn.c. [Link](https://github.com/gluster/glusterfs/blob/devel/xlators/cluster/dht/src/dht-layout.c)

**Category:** Source Code

**Summary:** The GlusterFS DHT implementation uses layout information and hashing to determine how files are distributed across storage subvolumes. The dht_layout_search() function helps identify the appropriate layout entry for a hash value, while the hash computation code supports consistent file placement.

**Relevance:** This source connects to our earlier GlusterFS exploration and provides an example of how a distributed filesystem organizes file placement across multiple components. Although OctoFS uses a simpler disk image and worker architecture, studying GlusterFS helps us think about metadata organization, request routing, and the tradeoffs involved in distributing filesystem responsibilities.
