#!/usr/bin/env python3

import socket
import struct
import sys
import threading
from concurrent.futures import ThreadPoolExecutor

HOST = "127.0.0.1"
PORT = int(sys.argv[1])
CLIENTS = int(sys.argv[2])
SIZE = 4096
ROUNDS = 100


def recv_exact(sock, n):
    data = bytearray()

    while len(data) < n:
        chunk = sock.recv(n - len(data))
        if not chunk:
            raise RuntimeError("Connection closed")
        data.extend(chunk)

    return bytes(data)


class Client:
    def __init__(self, cid):
        self.sock = socket.create_connection((HOST, PORT), timeout=60)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.req_id = (cid + 1) << 32

    def rpc(self, op, payload):
        self.req_id += 1

        header = struct.pack(
            "=QII", self.req_id, op, len(payload)
        )

        self.sock.sendall(header + payload)

        rid, status, length = struct.unpack(
            "=QII", recv_exact(self.sock, 16)
        )

        assert rid == self.req_id, "Request ID mismatch"
        assert length <= SIZE + 256, "Invalid response length"

        data = recv_exact(self.sock, length)

        assert status == 0, f"RPC error: {status}"

        return data

    def lookup(self, root, name):
        name = name.encode()
        data = self.rpc(
            1, root + struct.pack("=I", len(name)) + name
        )
        assert len(data) == 8
        return data

    def write(self, fh, data):
        payload = fh + struct.pack("=QII", 0, len(data), 0)
        result = self.rpc(3, payload + data)

        assert len(result) == 8
        assert struct.unpack("=II", result)[0] == len(data)

    def read(self, fh):
        return self.rpc(
            2, fh + struct.pack("=QII", 0, SIZE, 0)
        )

    def close(self):
        self.sock.close()


root = struct.pack("=II", int(sys.argv[3]), int(sys.argv[4]))

patterns = [bytes([i + 1]) * SIZE for i in range(CLIENTS)]

barrier = threading.Barrier(CLIENTS)


def worker(cid):
    barrier.wait(timeout=60)

    client = Client(cid)

    try:
        own = client.lookup(root, f"f_{cid}")
        shared = client.lookup(root, "f_63")

        for _ in range(ROUNDS):
            # Verify writes to independent files.
            client.write(own, patterns[cid])
            assert client.read(own) == patterns[cid], (
                f"Private file corruption: client {cid}"
            )

            # Verify concurrent writes to the same file.
            client.write(shared, patterns[cid])
            data = client.read(shared)

            assert data in patterns, (
                f"Shared file corruption: client {cid}"
            )

        return ROUNDS

    finally:
        client.close()


with ThreadPoolExecutor(max_workers=CLIENTS) as pool:
    completed = sum(pool.map(worker, range(CLIENTS)))

# Verify persistent contents after all writers finish.
client = Client(CLIENTS)

try:
    for cid in range(CLIENTS):
        fh = client.lookup(root, f"f_{cid}")
        assert client.read(fh) == patterns[cid]

    shared = client.lookup(root, "f_63")
    assert client.read(shared) in patterns

finally:
    client.close()

print(f"PASS: {CLIENTS} concurrent clients")
print(f"PASS: {completed * 2} writes")
print(f"PASS: {completed * 2} immediate read checks")
print(f"PASS: {CLIENTS + 1} final read checks")
print("PASS: No data corruption detected")
