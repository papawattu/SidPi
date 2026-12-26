"""Drives a dry-run sidpiserver over the network. Port 6581 must be free."""
import os
import signal
import socket
import struct
import subprocess
import sys
import time

FLUSH, RESET, DELAY, WRITE, READ, VERSION, CLOCKING, INFO = 0, 3, 4, 5, 6, 7, 9, 11
OK, BUSY, ERR = b"\0", b"\1", b"\2"


def packet(cmd, data=b""):
    return struct.pack(">BBH", cmd, 0, len(data)) + data


def write(*commands):
    return packet(WRITE, b"".join(struct.pack(">HBB", *c) for c in commands))


def read(delay, reg, *commands):
    return packet(READ, write(*commands)[4:] + struct.pack(">HB", delay, reg))


def connect():
    s = socket.create_connection(("127.0.0.1", 6581), timeout=5)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return s


def ask(s, data, size=1):
    s.sendall(data)
    reply = b""
    while len(reply) < size:
        got = s.recv(size - len(reply))
        assert got, "connection closed"
        reply += got
    return reply


def writes():
    """[(time in us, register, value)] since the last call"""
    result = []
    for line in log.read().splitlines():
        f = line.split()
        if len(f) == 4 and f[1] == "write":
            result.append((int(f[0]), int(f[2], 16), int(f[3], 16)))
    return result


path = sys.argv[2]
out = open(path, "w")
log = open(path)
server = subprocess.Popen([sys.argv[1], "-n"], stdout=out, stderr=subprocess.STDOUT)
try:
    for _ in range(50):
        try:
            s = connect()
            break
        except ConnectionRefusedError:
            time.sleep(0.1)
    assert ask(s, packet(VERSION), 2) == b"\4\2"
    assert ask(s, packet(INFO), 9) == b"\6\0SidPi\0\0"

    # one thread has the last CPU to itself
    last = os.sysconf("SC_NPROCESSORS_ONLN") - 1
    if last > 0:
        pinned = [os.sched_getaffinity(int(t)) for t in os.listdir("/proc/%d/task" % server.pid)]
        assert {last} in pinned, pinned

    # packets split and joined arbitrarily
    for byte in packet(VERSION)[:-1]:
        s.sendall(bytes([byte]))
        time.sleep(0.01)
    assert ask(s, packet(VERSION)[-1:] + packet(VERSION) * 2, 6) == b"\4\2" * 3

    # timing: a delay counts towards the next write, short tunes still play
    writes()
    assert ask(s, write((0, 0, 1)) + packet(DELAY, struct.pack(">H", 49262)) + write((49262, 1, 2)), 3) == OK * 3
    time.sleep(0.5)
    w = writes()
    assert [x[1:] for x in w] == [(0, 1), (1, 2)], w
    assert abs(w[1][0] - w[0][0] - 100000) < 5000, w  # 98524 cycles at PAL speed

    # a read plays the writes sent with it, and its delay counts too
    assert ask(s, read(49262, 0x1b, (0, 0, 5), (0, 1, 6)) + write((49262, 2, 7)), 3) == b"\3\0" + OK
    time.sleep(0.5)
    w = writes()
    assert [x[1:] for x in w] == [(0, 5), (1, 6), (2, 7)], w
    assert abs(w[2][0] - w[0][0] - 100000) < 5000, w
    assert ask(s, read(0, 0x1b), 2) == b"\3\0"
    assert ask(s, read(0, 0x1b, *[(0, 0, 0)] * 2048)) == ERR  # can never fit

    # the same on NTSC is quicker
    assert ask(s, packet(CLOCKING, b"\1")) == OK
    assert ask(s, write((0, 0, 1), (51136, 1, 2), (51136, 1, 3))) == OK
    time.sleep(0.5)
    w = writes()
    assert abs(w[2][0] - w[0][0] - 100000) < 5000, w
    assert ask(s, packet(CLOCKING, b"\0")) == OK

    # lateness does not add up: 1000 writes over 1 second
    start = time.time()
    assert ask(s, write(*[(985, 2, i & 255) for i in range(1000)])) == OK
    time.sleep(1.6)
    w = writes()
    assert len(w) == 1000
    print("server: 1000 writes over 0.999s took %.4fs" % ((w[-1][0] - w[0][0]) / 1e6))
    assert abs(w[-1][0] - w[0][0] - 998750) < 10000

    # a full buffer is BUSY, and a flush empties it without playing the rest
    big = write(*[(5000, 3, 3)] * 1000)
    replies = [ask(s, big) for _ in range(3)]
    assert replies == [OK, OK, BUSY], replies
    assert ask(s, read(0, 0x1b, *[(0, 0, 0)] * 100)) == BUSY
    assert ask(s, packet(FLUSH)) == OK
    assert ask(s, packet(RESET, b"\x0f")) == OK
    time.sleep(0.2)
    writes()
    time.sleep(0.3)
    assert writes() == []

    # clients can come and go, politely or not
    s.close()
    s = connect()
    s.sendall(packet(RESET, b"too long"))
    assert s.recv(1) == b""
    s = connect()
    s.sendall(packet(VERSION)[:2])
    s.close()
    s = connect()
    assert ask(s, packet(200)) == b"\2"
    assert ask(s, packet(VERSION), 2) == b"\4\2"
    cpu = lambda: sum(map(int, open("/proc/%d/stat" % server.pid).read().split()[13:15]))
    before = cpu()
    s.close()
    time.sleep(1)
    assert cpu() - before < 20, "busy after disconnect"

    s = connect()
    server.send_signal(signal.SIGTERM)
    assert server.wait(5) == 0
    print("server: ok")
finally:
    if server.poll() is None:
        server.kill()
        server.wait()
    os.remove(path)
