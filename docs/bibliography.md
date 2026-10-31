
### [1] R. Sandberg, D. Goldberg, S. Kleiman, D. Walsh, and B. Lyon, "Design and Implementation of the Sun Network Filesystem," Proceedings of the Summer 1985 USENIX Conference, Portland, OR, June 1985, pp. 119–130. Link
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

### [2] A. D. Birrell and B. J. Nelson, "Implementing Remote Procedure Calls," ACM Transactions on Computer Systems, Vol. 2, No. 1, February 1984, pp. 39–59. Link
**Category:** Academic Paper

**Summary:** 2–3 sentences on what this source covers.

In this Academic paper, researchers built a remote-procedure-call package in their local network. The purpose was to make distributed communication between machines easy in that one machine could invoke a function on another machine. They attempted to establish an interface that a "program module" could implement thus abstracting away some of the more detailed communication-related code.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

This connects directly to our project, and my portion of it because we will need a system of remote procedure calling for our file system. Like in this research, it will need to be the case that all N worker nodes and N clients all have a shared language to communicate back and forth. NFS is built on ONC RPC so our file system will almost certainly need it's own primitive RPC system.

### [3] J. Gray, "Why Do Computers Stop and What Can Be Done About It?", Tandem Computers Technical Report 85.7, June 1985 (revised November 1985). Link
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

### [4] Y. Lu, J. Shu, Y. Chen, and T. Li, "Octopus: an RDMA-enabled Distributed Persistent Memory File System," 2017 USENIX Annual Technical Conference (USENIX ATC '17), July 2017, pp. 773–785. Link
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

### [5] T. E. Anderson, M. Canini, J. Kim, D. Kostić, Y. Kwon, S. Peter, W. Reda, H. N. Schuh, and E. Witchel, "Assise: Performance and Availability via Client-local NVM in a Distributed File System," 14th USENIX Symposium on Operating Systems Design and Implementation (OSDI '20), November 2020, pp. 1011–1027. Link
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

### [6] M. Kerrisk, The Linux Programming Interface: A Linux and UNIX System Programming Handbook, No Starch Press, 2010. Chapters 24–26 (Process Creation, Process Termination, Monitoring Child Processes) and Chapter 60 (Sockets: Server Design). ISBN 978-1-59327-220-3. Link
**Category:**  Book

**Summary:** 2–3 sentences on what this source covers.

This source has many relevant and useful chapters and is meant as a Linux programming guide. The chapters that discuss the process lifecycle, sockets, and filesystems in linux are a valuable reference for systems C programming.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

This source is relevant because it goes over several of the things needed to program this project. Since our research question involves isolating worker nodes server side, one way of achieving this would be to isolate worker nodes into their own processes. The chapters on socket programming and linux file systems will also be useful as a reference when developing our project.

### [7] M. K. McKusick, G. V. Neville-Neil, and R. N. M. Watson, The Design and Implementation of the FreeBSD Operating System, 2nd edition, Addison-Wesley Professional, September 2014. Chapter 9 (The Fast Filesystem, pp. 431–522) and Chapter 11 (The Network Filesystem, pp. 551–592). ISBN 978-0-321-96897-5. Link
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

### [8] M. Majkowski, "Why does one NGINX worker take all the load?", Cloudflare Blog, October 23, 2017. Link
**Category:** Blog

**Summary:** 2–3 sentences on what this source covers.

This blog post goes over load balancing and the problems that arise when you start to run more worker processes in linux. The authors contrasted two methods which they called "blocking-accept" vs "epoll-and-accept". Different approaches outlined worked better or worse for different workloads.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

This is directly applicable because we will be attempting a similar idea. This resource offers helpful code examples which demonstrate different approaches to workload scheduling and their performance implications.

### [9] V. Bartenev, "Thread Pools in NGINX Boost Performance 9x!", NGINX Blog, June 19, 2015. Link
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

### [10] "How do SO_REUSEADDR and SO_REUSEPORT differ?", Stack Overflow question 14388706; canonical answer by user Mecki.
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

### [11] Linux kernel, nfsd_cache_lookup() in fs/nfsd/nfscache.c (the NFS duplicate reply cache). Link
**Category:** Source Code

**Summary:** 2–3 sentences on what this source covers.

This file implements the NFS duplicate reply cache which has to do with to fault recovery. The file takes the approach that idempotent operations can be retransmitted, for those that aren't the DRC or duplicate reply cache remembers recent requests to provide the original answer.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.

This is closely related to our project because we will have to account for what happens when worker crashes mid-request. It clearly separates what is safe to retry and what special cases need to be taken into account. We will need to decide whether we will need to hold a global DRC in shared mutable state or handle this per process.

### [12] GlusterFS, dht_layout_search() in xlators/cluster/dht/src/dht-layout.c, and the hash computation in dht-hashfn.c. Link
**Category:** Academic Paper | Book | Blog | Community | Source Code

**Summary:** 2–3 sentences on what this source covers.

**Relevance:** 2–3 sentences on how this connects to YOUR project
and research extension specifically.
