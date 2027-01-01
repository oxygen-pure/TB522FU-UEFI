#!/usr/bin/env python3
"""Minimal user-level HTTP CONNECT proxy for the mojito USB-NCM link.

The tablet has no Wi-Fi firmware/modules, so its only network is the USB-NCM
interface to this host.  Rather than configuring NAT (needs root and changes
the host's routing), this proxy is bound to the host's USB-NCM address and
forwards CONNECT tunnels out through the host's normal (Wi-Fi) network.

Usage: python3 tools/mojito_usb_proxy.py --bind <HOST_NCM_IP> --port 8899
Then on the device: export https_proxy=http://<HOST_NCM_IP>:8899
"""
import argparse
import select
import socket
import threading
from urllib.parse import urlsplit


def pipe(a: socket.socket, b: socket.socket) -> None:
    try:
        while True:
            readable, _, _ = select.select([a, b], [], [], 300)
            if not readable:
                break
            for source in readable:
                data = source.recv(65536)
                if not data:
                    return
                (b if source is a else a).sendall(data)
    except OSError:
        pass
    finally:
        for sock in (a, b):
            try:
                sock.close()
            except OSError:
                pass


def handle(client: socket.socket) -> None:
    try:
        head = b""
        while b"\r\n\r\n" not in head:
            chunk = client.recv(4096)
            if not chunk:
                client.close()
                return
            head += chunk
        line = head.split(b"\r\n", 1)[0].decode("latin1")
        method, target, _ = line.split()
        if method.upper() == "CONNECT":
            host, port = target.rsplit(":", 1)
            upstream = socket.create_connection((host, int(port)), timeout=20)
            client.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
            pipe(client, upstream)
            return
        # Absolute-form proxy request (plain HTTP): forward origin-form.
        url = urlsplit(target)
        if url.scheme != "http" or not url.hostname:
            client.sendall(b"HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\n")
            client.close()
            return
        path = url.path or "/"
        if url.query:
            path += "?" + url.query
        rest = head.split(b"\r\n", 1)[1]
        upstream = socket.create_connection((url.hostname, url.port or 80), timeout=20)
        upstream.sendall(f"{method} {path} HTTP/1.1\r\n".encode() + rest)
        pipe(client, upstream)
    except Exception:
        try:
            client.close()
        except OSError:
            pass


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--port", type=int, default=8899)
    args = ap.parse_args()
    # A ':' in --bind selects IPv6 (link-local addresses need a %scope suffix,
    # e.g. fe80::1%enx021122334466).  Dual-stack so IPv4 peers still connect.
    if ":" in args.bind:
        host, _, scope = args.bind.partition("%")
        scope_id = socket.if_nametoindex(scope) if scope else 0
        listener = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
        listener.setsockopt(socket.IPPROTO_IPV6, socket.IPV6_V6ONLY, 0)
        listener.bind((host, args.port, 0, scope_id))
    else:
        listener = socket.socket()
        listener.bind((args.bind, args.port))
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.listen(64)
    print(f"CONNECT proxy on {args.bind}:{args.port}", flush=True)
    while True:
        client, _ = listener.accept()
        threading.Thread(target=handle, args=(client,), daemon=True).start()


if __name__ == "__main__":
    main()
