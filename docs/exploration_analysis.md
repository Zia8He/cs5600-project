# Exploration Report: Architectural Analysis of Three Concurrent File Servers

## Overview

We examined three existing file-serving systems to understand different approaches to the same problem: how do you let multiple clients access files over a network at the same time? Each system makes fundamentally different architectural choices. Understanding these choices directly informs the design of our own concurrent file server (OctoFS).

## NFS (Network File System)

NFS is the simplest of the three. There is one server, one filesystem, and one process handling all requests through RPC (Remote Procedure Call).

A client mounts a remote directory, receives a root file handle, and then uses that handle to LOOKUP, READ, WRITE, or STAT files. The protocol is stateless: the server does not remember which clients are connected or what files they have open. Every request carries all the information the server needs to fulfill it. If the server restarts, clients can retry their requests without re-establishing a session.

The server reads from and writes to its own local filesystem. There is no distribution, no replication, and no redundancy. If the server goes down, every client loses access.

This simplicity is both a strength and a limitation. NFS is easy to set up and reason about, but the single server is a bottleneck for performance and a single point of failure for availability.

![NFS READ Sequence](./uml_nfs_read.svg)

## SMB (Server Message Block)

SMB solves the same problem as NFS but takes a stateful approach. Before a client can read a single byte, it must go through several setup steps: negotiate a protocol version, authenticate with a username and password, connect to a specific share, and open the file. Only then can it issue READ and WRITE commands.

This statefulness adds complexity, but it also adds features. SMB supports per-user access control, file-level locking (called opportunistic locks or "oplocks"), and change notifications. These features make it well-suited for office environments where multiple users edit shared documents.

Architecturally, SMB is still a single-server model. Like NFS, all requests go through one server process that accesses one local filesystem. The added session and authentication layers sit on top of this basic structure. The single-server limitation is the same: if the server goes down, all clients are disconnected.

![SMB READ Sequence](./uml_smb_read.svg)

## GlusterFS

GlusterFS takes a fundamentally different approach. Instead of one server with one filesystem, GlusterFS spreads data across multiple independent storage nodes called "bricks." Each brick is a regular directory on a regular server.

The most distinctive feature is that GlusterFS has no metadata server. In most distributed file systems, a central node keeps track of which file is stored where. GlusterFS eliminates this entirely. Instead, it uses a Distributed Hash Table (DHT): the client hashes the filename and the hash determines which brick holds the file. The client figures out where to go on its own, without asking anyone.

Internally, GlusterFS organizes its functionality as a pipeline of "translators," each handling one concern. The DHT translator handles file location. The AFR (Automatic File Replication) translator handles copying files to multiple bricks for redundancy. The IO-cache translator handles caching. These translators stack together like building blocks, and different volume types (Distribute, Replicate, Disperse) simply use different combinations.

When a brick goes offline and comes back, GlusterFS automatically heals the data by comparing it against the replicas on other bricks. No manual intervention is needed.

![GlusterFS READ Sequence](./uml_glusterfs_read.svg)

## Comparison

| Aspect | NFS | SMB | GlusterFS |
|--------|-----|-----|-----------|
| Architecture | Single server | Single server | Distributed peers |
| Protocol state | Stateless | Stateful (sessions) | Stateless (client-side hash) |
| Authentication | Minimal (host-based) | Per-user (username/password) | None at filesystem level |
| Metadata management | Server handles locally | Server handles locally | No metadata server (DHT) |
| Redundancy | None | None | Replicate or erasure coding |
| Fault tolerance | Server down = total outage | Server down = total outage | Surviving bricks continue serving |
| Complexity | Low | Medium | High |


