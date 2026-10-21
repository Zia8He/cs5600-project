# Exploration Report

## Additional Exploration and Analysis

- [GlusterFS Exploration](glusterfs_exploration.md)
- [Comparative Analysis of NFS, SMB, and GlusterFS](exploration_analysis.md)

## NFS

We can use the following repo to demonstrate NFS [anyvm-org/nfsd](https://github.com/anyvm-org/nfsd). This project allows you to host a simple NFS filesystem (it supports NFSv3 and NFSv4.0/4.1/4.2). We can then **mount** it to get "network attached" storage over localhost.

```bash
git clone https://github.com/anyvm-org/nfsd
mkdir -p ~/nfs-share && echo "test test" > ~/nfs-share/hello.txt
python3 nfsd/nfsd.py -dir ~/nfs-share -port 2049 -vv
```

Then as a client we can mount to it like this:

```bash
sudo apt install nfs-common
sudo mkdir -p /mnt/x
sudo mount -t nfs -o vers=4.2,port=2049,proto=tcp,sec=sys localhost:/ /mnt/x
ls /mnt/x
```

I set up our server like this, and left the process running:
![Image 1](img_1.png)

Then I used the following command to mount to the file server:
![Image 2](img_2.png)

We can see the logs from the server here. The protocol is doing things like exchanging a client ID, creating the session, putting and getting file handles (including the root file handle), and fetching attributes.
![Image 3](img_3.png)

Finally I tested the network attached storage. First we can see that the file that was created on the server side and placed into the shared folder is here now with the contents fully intact. To confirm it's working I made an edit, unmounted, then mounted again to see if my edit was saved serverside. The contents being changed when I remounted proved that the file system was working as intended.
![Image 4](img_4.png)

## SMB

We can use `smbserver.py`, a well known tool for hosting SMB servers that ships with the [Impacket](https://github.com/fortra/impacket) Python library. SMB is primarily a Windows protocol, and Windows has its own SMB server built into the OS, so this is normally a Windows-to-Windows setup. `smbserver.py` is what lets us stand up an SMB share on Linux instead.

We can run the following to install, setup, and run our server:

```bash
python3 -m venv smbenv && source smbenv/bin/activate
pip install impacket
mkdir -p ~/smb-share && echo "test test test" > ~/smb-share/hello.txt
smbserver.py -smb2support -debug -ip 127.0.0.1 -port 4445 \
  -username demo -password demo SHARE ~/smb-share
```

We can run the following to mount from the client process:

```bash
sudo apt install cifs-utils
sudo mkdir -p /mnt/smb
sudo mount -t cifs //127.0.0.1/SHARE /mnt/smb -o port=4445,username=demo,password=demo,vers=2.0
```

```bash
cat /mnt/smb/hello.txt
echo "making a change here" | sudo tee /mnt/smb/hello.txt
cat ~/smb-share/hello.txt
sudo umount /mnt/smb
```

I started by first installing, then creating the shared directory and running the server on port 4445.

![Image 5](./img_5.png)

We can mount in a very similar way as before (though note that this would normally be done on windows).

![Image 6](./img_6.png)

As before we can mount and unmount to verify that our changes are saved serverside. When we remount the changes are still saved, it is clear that they reached the server.

![Image 7](./img_7.png)
