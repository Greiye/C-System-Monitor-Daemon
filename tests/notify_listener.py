"""Pretend to be systemd: receive sd_notify datagrams and print them.

Usage: python3 notify_listener.py SOCKET_PATH SECONDS
Prints each datagram on its own line until SECONDS have passed.
"""
import socket
import sys
import time

path, seconds = sys.argv[1], float(sys.argv[2])
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
s.bind(path)
s.settimeout(0.2)
deadline = time.monotonic() + seconds
while time.monotonic() < deadline:
    try:
        print(s.recv(256).decode(), flush=True)
    except socket.timeout:
        pass
