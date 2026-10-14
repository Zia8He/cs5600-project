## GlusterFS

GlusterFS is an open-source distributed file system. Unlike NFS and SMB, which use a single centralized server, GlusterFS is designed to distribute data across multiple nodes (called "bricks") with no dedicated metadata server. Each node is a peer that can store and serve data independently. This decentralized architecture makes it relevant to our Research Extension, where we explore octopus-inspired autonomous worker nodes.

We installed `glusterfs-server` and `glusterfs-client` (version 11.1) on our Ubuntu VM and created a single-brick volume for testing.

```bash
sudo apt install -y glusterfs-server glusterfs-client
sudo systemctl start glusterd
sudo systemctl enable glusterd
sudo mkdir -p /data/brick1
sudo gluster volume create testvol zijuanhe:/data/brick1 force
sudo gluster volume start testvol
```

The volume was created and started successfully:

![Image 8](./img_8.png)

We then mounted the GlusterFS volume and created a test file:

```bash
sudo mkdir -p /mnt/glusterfs
sudo mount -t glusterfs zijuanhe:/testvol /mnt/glusterfs
echo "hello from glusterfs" | sudo tee /mnt/glusterfs/hello.txt
cat /mnt/glusterfs/hello.txt
```

![Image 9](./img_9.png)

Using `gluster volume info` and `gluster volume status`, we can see the architecture of the volume. The volume type is "Distribute", it uses TCP transport, and the single brick is online on port 55432. In a production setup, multiple bricks across different machines would provide redundancy and parallel access.

![Image 10](./img_10.png)

![Image 11](./img_11.png)

Finally, we verified data persistence by editing the file, unmounting, remounting, and confirming the changes were saved server-side:

```bash
echo "edited from client" | sudo tee /mnt/glusterfs/hello.txt
sudo umount /mnt/glusterfs
sudo mount -t glusterfs zijuanhe:/testvol /mnt/glusterfs
cat /mnt/glusterfs/hello.txt
```

The output showed "edited from client", confirming that writes persist across mount cycles just as they did with NFS and SMB.

![Image 12](./img_12.png)

### Key Differences from NFS and SMB

NFS and SMB both share a folder directly from a single server process. GlusterFS adds an abstraction layer: storage is organized into volumes made up of bricks, which can span multiple machines. This is visible in `gluster volume info`, which shows the volume type (Distribute), transport (TCP), and brick locations.

GlusterFS also refused `127.0.0.1` during volume creation, requiring a real hostname. NFS and SMB both work on localhost. This is because GlusterFS assumes a multi-node setup by default.

On a single node, GlusterFS behaves similarly to NFS and SMB. Its real advantage, multi-node redundancy and automatic failover, requires multiple machines to demonstrate. Our single-node test shows the architecture model but not the fault tolerance.
