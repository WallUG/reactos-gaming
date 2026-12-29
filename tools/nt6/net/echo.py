#!/usr/bin/env python3
#
# PROJECT:     ReactOS Gaming tools
# LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
# PURPOSE:     Echo server for net.c, on the loopback of the host (UDP and TCP)
# COPYRIGHT:   Copyright 2026 ReactOS Gaming contributors
#
"""echo.py [port]   the guest reaches it at 10.0.2.2 with the user network of QEMU"""

import socket
import sys
import threading


def serve(client):
    with client:
        while True:
            data = client.recv(65536)
            if not data:
                return
            client.sendall(data)


def tcp(port):
    server = socket.create_server(('127.0.0.1', port), backlog=64)
    while True:
        client, _ = server.accept()
        threading.Thread(target=serve, args=(client,), daemon=True).start()


port = int(sys.argv[1]) if len(sys.argv) > 1 else 5599
threading.Thread(target=tcp, args=(port,), daemon=True).start()
udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
udp.bind(('127.0.0.1', port))
while True:
    data, address = udp.recvfrom(65536)
    udp.sendto(data, address)
