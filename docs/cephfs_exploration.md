# CephFS Exploration — OctoFS Sprint 1

## Overview

CephFS is a distributed, POSIX-compatible file system built on Ceph's object storage infrastructure. We explored it as a fourth reference system alongside NFS, SMB, and GlusterFS for our concurrent file server project, OctoFS. Our goal was to understand how CephFS separates metadata management from file data storage and to verify basic file operations in a small lab environment.

## Architecture

CephFS uses several cooperating services:

- **MON (Monitor):** maintains cluster maps and quorum information.
- **MGR (Manager):** provides cluster monitoring and management functionality.
- **MDS (Metadata Server):** handles filesystem metadata operations, including directory lookup and namespace changes.
- **OSD (Object Storage Daemon):** stores file data and metadata objects in Ceph storage pools.
- **Client:** mounts CephFS and performs filesystem operations. In this experiment we used `ceph-fuse`.

Unlike GlusterFS's metadata-server-free design, CephFS has a dedicated metadata service. Separating metadata operations from data storage allows CephFS to scale these components independently in larger deployments.

## Test Environment and Deployment

| Item | Configuration |
|---|---|
| Operating system | Ubuntu 24.04 LTS, ARM64 virtual machine |
| Deployment method | `cephadm` with containerized Ceph daemons |
| Ceph version | 19.2.7 (Squid) for cluster daemons |
| Cluster topology | One VM, one MON, one active MDS, one OSD |
| OSD storage | Dedicated 20 GiB virtual disk (`/dev/sdb`) |
| Filesystem | `cephfs` |
| Pools | `cephfs.cephfs.meta` and `cephfs.cephfs.data` |
| Client | `ceph-fuse` inside a `cephadm shell` container |

We deployed the cluster using `cephadm`, configured a single OSD, created a CephFS filesystem with metadata and data pools, and verified that the MDS was active. The client mounted the filesystem at `/mnt/cephfs-test` within the container.

Representative mount command:

```bash
mkdir -p /mnt/cephfs-test
ceph-fuse -m 10.0.2.15 /mnt/cephfs-test
findmnt /mnt/cephfs-test
```

The mount was reported as `fuse.ceph-fuse`, confirming that the client mounted CephFS successfully.

![CephFS mounted using FUSE](./screenshots/cephfs_mount.png)

## Functional Experiments

We created a directory, wrote a text file, read it, appended a second line, created a 10 MiB binary file, renamed the text file, and deleted the binary file. These operations were performed on the mounted CephFS filesystem rather than on a local test directory.

Example read/write commands:

```bash
mkdir -p /mnt/cephfs-test/octofs-test
echo "Hello from OctoFS!" > /mnt/cephfs-test/octofs-test/test.txt
cat /mnt/cephfs-test/octofs-test/test.txt
echo "Second write operation." >> /mnt/cephfs-test/octofs-test/test.txt
cat /mnt/cephfs-test/octofs-test/test.txt
```

The read returned `Hello from OctoFS!`. After appending, the read returned both the original line and `Second write operation.`.

![Successful write, read, and append tests](./screenshots/cephfs_read_write.png)

In a separate run, the following additional operations succeeded:

| Operation | Observation |
|---|---|
| Create directory | `octofs-test` created |
| Write and read text | Correct text returned |
| Append text | Original and appended lines returned |
| Sequential write | 10 MiB file created using `dd` |
| Rename | `test.txt` renamed to `renamed.txt` |
| Delete | 10 MiB test file removed |

The single 10 MiB `dd` write reported **0.062 seconds (169 MB/s)**. This is one observed result in a virtualized, single-node setup, **not** a reliable benchmark of distributed performance.

## Cluster Status and Limitations

After the experiments, the cluster showed one active MDS, one OSD marked `up` and `in`, and 144 placement groups in `active+clean` state. The CephFS volume was reported as healthy.

![Ceph cluster, MDS, and OSD status](./screenshots/cephfs_results.png)

The overall cluster status was `HEALTH_WARN` because the monitor had low available disk space, the two pools had no replicas configured, and the cluster had only one OSD while the default pool size was two. These warnings reflect the constrained lab setup. **The experiment does not demonstrate replication, failover, high availability, multi-client consistency, or concurrent performance.**

A host-side kernel mount was also attempted but encountered authentication/key parsing issues; the successful functional tests instead used `ceph-fuse` within the Ceph container environment.

## Relevance to OctoFS

CephFS demonstrates a design in which metadata management and file data storage are distinct responsibilities. For OctoFS, this suggests several useful architectural questions: where should namespace metadata live, how should concurrent clients coordinate access to shared files, and how should the server report failures and recover from them? The CephFS experiment validates basic client-visible file semantics in a real system, while leaving concurrency and failure handling as separate questions for OctoFS to investigate.

## Conclusion

We successfully deployed a single-node CephFS lab and verified mounting, directory creation, file write/read/append, a 10 MiB write, rename, and deletion. CephFS provides a useful distributed-filesystem reference architecture, but our one-OSD setup cannot substantiate claims about redundancy or failover.
