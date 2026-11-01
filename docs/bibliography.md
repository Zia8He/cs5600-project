
### [1] R. Sandberg, D. Goldberg, S. Kleiman, D. Walsh, and B. Lyon, "Design and Implementation of the Sun Network Filesystem," Proceedings of the Summer 1985 USENIX Conference, Portland, OR, June 1985, pp. 119–130. 
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

### [2] A. D. Birrell and B. J. Nelson, "Implementing Remote Procedure Calls," ACM Transactions on Computer Systems, Vol. 2, No. 1, February 1984, pp. 39–59. 
**Category:** Academic Paper

**Summary:** 2–3 sentences on what this source covers.

In this Academic paper, researchers built a remote-procedure-call package in their local network. The purpose was to make distributed communication between machines easy in that one machine could invoke a function on another machine. They attempted to establish an interface that a "program module" could implement thus abstracting away some of the more detailed communication-related code.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

This connects directly to our project, and my portion of it because we will need a system of remote procedure calling for our file system. Like in this research, it will need to be the case that all N worker nodes and N clients all have a shared language to communicate back and forth. NFS is built on ONC RPC so our file system will almost certainly need it's own primitive RPC system.

### [3] J. Gray, "Why Do Computers Stop and What Can Be Done About It?", Tandem Computers Technical Report 85.7, June 1985 (revised November 1985). 
**Category:** Academic Paper 

**Summary:** 2–3 sentences on what this source covers.

Gray analyzed seven months of real failure reports from Tandem NonStop systems and found that administration and software, not hardware, dominated outages. He then argues that the hardware fault-tolerance recipe — decompose into modules, make them fail fast, add spares, detect and reconfigure quickly — can be lifted into software as fail-fast modules communicating by messages, process pairs, and transactions. He also observes that most production software faults are transient, which is why restart-and-retry works at all.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

This is the theoretical backbone of our Research Extension, and finding it is what forced us to rewrite the hypothesis. Gray's process pairs are our worker/coordinator relationship; his fail-fast modules are why we moved from threads to processes; his MTBF/(MTBF+MTTR) framing is literally our MTTR metric. Because the architecture is forty years old and validated, we can no longer claim it as the novel part — the measurable contribution has to be the overhead it imposes on a small file server in the no-fault case, which Gray does not quantify for this workload.

### [4] Y. Lu, J. Shu, Y. Chen, and T. Li, "Octopus: an RDMA-enabled Distributed Persistent Memory File System," 2017 USENIX Annual Technical Conference (USENIX ATC '17), July 2017, pp. 773–785. 
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

### [5] T. E. Anderson, M. Canini, J. Kim, D. Kostić, Y. Kwon, S. Peter, W. Reda, H. N. Schuh, and E. Witchel, "Assise: Performance and Availability via Client-local NVM in a Distributed File System," 14th USENIX Symposium on Operating Systems Design and Implementation (OSDI '20), November 2020, pp. 1011–1027. 
**Category:** Academic Paper 

**Summary:** 2–3 sentences on what this source covers.

Assise argues that once persistent memory is fast and local, the right place to do filesystem IO is as close to the application as possible. It maintains client-local PMM as a linearizable, crash-recoverable cache backed by a replicated coherence protocol, and keeps consistency at IO-operation granularity rather than fixed blocks. Compared against Ceph/BlueStore, NFS, and Octopus, it reports large improvements in write latency and throughput, and roughly two orders of magnitude faster failover.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

This is the modern statement of the thesis our extension rests on, that locality plus replication buys availability, not just speed, and it is the paper that proves failover time is a first-class, publishable metric and not a side note. Their failover measurement methodology is the model for how we will measure MTTR: define recovery as the point where the client-observed request stream resumes, not the point where the server process restarts. Their evaluation also gave us the Octopus reference in the first place.

### [6] M. Kerrisk, The Linux Programming Interface: A Linux and UNIX System Programming Handbook, No Starch Press, 2010. Chapters 24–26 (Process Creation, Process Termination, Monitoring Child Processes) and Chapter 60 (Sockets: Server Design). ISBN 978-1-59327-220-3. 
**Category:**  Book

**Summary:** 2–3 sentences on what this source covers.

This source has many relevant and useful chapters and is meant as a Linux programming guide. The chapters that discuss the process lifecycle, sockets, and filesystems in linux are a valuable reference for systems C programming.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

This source is relevant because it goes over several of the things needed to program this project. Since our research question involves isolating worker nodes server side, one way of achieving this would be to isolate worker nodes into their own processes. The chapters on socket programming and linux file systems will also be useful as a reference when developing our project.

### [7] M. K. McKusick, G. V. Neville-Neil, and R. N. M. Watson, The Design and Implementation of the FreeBSD Operating System, 2nd edition, Addison-Wesley Professional, September 2014. Chapter 9 (The Fast Filesystem, pp. 431–522) and Chapter 11 (The Network Filesystem, pp. 551–592). ISBN 978-0-321-96897-5. 
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

### [8] M. Majkowski, "Why does one NGINX worker take all the load?", Cloudflare Blog, October 23, 2017. 
**Category:** Blog

**Summary:** 2–3 sentences on what this source covers.

This blog post goes over load balancing and the problems that arise when you start to run more worker processes in linux. The authors contrasted two methods which they called "blocking-accept" vs "epoll-and-accept". Different approaches outlined worked better or worse for different workloads.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

This is directly applicable because we will be attempting a similar idea. This resource offers helpful code examples which demonstrate different approaches to workload scheduling and their performance implications.

### [9] V. Bartenev, "Thread Pools in NGINX Boost Performance 9x!", NGINX Blog, June 19, 2015. 
**Category:** Community

**Summary:** 2–3 sentences on what this source covers.

Written by an nginx core developer, this explains why a single-threaded event loop collapses when a read() misses the page cache: the worker blocks on disk and every other connection it owns is stalled behind it. nginx 1.7.11 added thread pools so that blocking read() and sendfile() are handed to a separate pool of threads while the event loop keeps running. On a deliberately cache-hostile benchmark the throughput difference is about ninefold.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

Our workers do blocking disk IO against a disk image file, which is precisely the operation this post is about. It settles a design question for the baseline: a thread-pool server that does its file IO on the same threads that handle protocol work will have its latency dominated by disk stalls, not by lock contention, and we would end up measuring the wrong thing. It also gives us a concrete workload design for Sprint 3 — the fault-tolerance comparison is only interesting if the disk is actually a bottleneck, so our benchmark needs a working set larger than the page cache.

### [10] "How do SO_REUSEADDR and SO_REUSEPORT differ?", Stack Overflow question 14388706; canonical answer by user Mecki.
**Category:** Community

**Summary:** 2–3 sentences on what this source covers.

A long, heavily cited answer that reconstructs why these two options exist and why they mean different things on BSD, Linux, and Windows. SO_REUSEADDR is mainly about rebinding an address still held by a socket in TIME_WAIT and about wildcard-versus-specific address conflicts; SO_REUSEPORT is about letting several sockets bind the identical address and port on purpose. The answer explains the history that produced the divergence rather than just listing behaviours.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

We picked this thread because it documents a design decision's reasoning, not just its outcome, which is what the assignment asks for. Practically, it resolved a question that came up in our first skeleton: whether each OctoFS worker should bind its own socket. The answer is that if we want the kernel to distribute connections to workers we need SO_REUSEPORT and not SO_REUSEADDR, and that the two are not interchangeable even though both are commonly set reflexively. It also explains the restart failure we hit while testing — the server refusing to rebind its port immediately after a kill is TIME_WAIT, which matters because MTTR is one of our headline numbers and an artificial two-minute rebind delay would corrupt it.

### [11] Linux kernel, nfsd_cache_lookup() in fs/nfsd/nfscache.c (the NFS duplicate reply cache). 
**Category:** Source Code

**Summary:** 2–3 sentences on what this source covers.

This file implements the NFS duplicate reply cache which has to do with to fault recovery. The file takes the approach that idempotent operations can be retransmitted, for those that aren't the DRC or duplicate reply cache remembers recent requests to provide the original answer.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.

This is closely related to our project because we will have to account for what happens when worker crashes mid-request. It clearly separates what is safe to retry and what special cases need to be taken into account. We will need to decide whether we will need to hold a global DRC in shared mutable state or handle this per process.

### [12] GlusterFS, dht_layout_search() in xlators/cluster/dht/src/dht-layout.c, and the hash computation in dht-hashfn.c. 
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project and research extension specifically.
