# Project G.8: Concurrent File Server

## Project Overview

**OctoFS** is a concurrent file server developed for CS5600 Computer Systems at Northeastern University.

The project explores an octopus-inspired fault-isolation architecture designed to improve system reliability, availability, and recovery performance under concurrent workloads.

## Research Objectives

Our research investigates whether independent worker isolation can improve fault recovery compared to a traditional shared worker-pool architecture.

We plan to evaluate the system using the following metrics:

- **Mean Time to Recovery (MTTR):** Time required to recover from worker failures.
- **P99 Latency:** The 99th percentile of request response times.
- **Throughput:** Number of requests processed per second.

## Contribution Tracker

The team uses a shared Excel sheet to track individual tasks, responsibilities, and time contributions.

[Contribution Tracker](https://northeastern-my.sharepoint.com/:x:/g/personal/grozenski_t_northeastern_edu/IQCC9JdYwMhySKi1MOg5RQxtASTgkifV4PXfncC85jjCeTw?e=E3EcTU)

## Sprint 1 Deliverables

### 1. Team Bio

Team member backgrounds, responsibilities, individual project goals, and learning objectives.

*Team Bio PDF to be added to the docs directory.*

### 2. Executive Summary & Research Proposal

The research proposal describes the project scope, system design, research extension, hypothesis, and evaluation metrics.

### 3. Preliminary Exploration

We examined four existing network and distributed file systems:

- [NFS and SMB Exploration](docs/exploration.md)
- [GlusterFS Exploration](docs/glusterfs_exploration.md)
- [Comparative Analysis](docs/exploration_analysis.md)
- [CephFS Exploration](docs/cephfs_exploration.md)

### 4. System Architecture

Three UML Sequence Diagrams illustrate the critical execution paths of our proposed concurrent file server:

- READ Workflow
- WRITE Workflow
- Fault Recovery Workflow

These diagrams document request processing, concurrency, and fault recovery.
