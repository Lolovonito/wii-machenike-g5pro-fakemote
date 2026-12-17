#!/usr/bin/env python3
"""Minimal TCP client for Wii Debug Server (port 7331)."""
import argparse
import os
import socket
import sys


def recv_line(sock: socket.socket) -> str:
    buf = bytearray()
    while True:
        b = sock.recv(1)
        if not b:
            raise ConnectionError("Connection closed")
        if b == b"\n":
            return buf.decode("utf-8", errors="replace").rstrip("\r")
        buf.extend(b)


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise ConnectionError("Connection closed mid-transfer")
        buf.extend(chunk)
    return bytes(buf)


def cmd_simple(sock: socket.socket, line: str) -> None:
    sock.sendall((line + "\n").encode())
    print(recv_line(sock))


def cmd_ls(sock: socket.socket, cmd: str) -> None:
    sock.sendall((cmd + "\n").encode())
    hdr = recv_line(sock)
    if not hdr.startswith("OK"):
        print(hdr)
        return
    while True:
        row = recv_line(sock)
        if row == "END":
            break
        print(row)


def cmd_get(sock: socket.socket, remote_cmd: str, local_path: str) -> None:
    sock.sendall((remote_cmd + "\n").encode())
    hdr = recv_line(sock)
    if not hdr.startswith("OK "):
        print(hdr)
        return
    size = int(hdr.split()[1])
    data = recv_exact(sock, size)
    with open(local_path, "wb") as f:
        f.write(data)
    print(f"Downloaded {size} bytes -> {local_path}")


def cmd_put(sock: socket.socket, local_path: str, remote_path: str) -> None:
    size = os.path.getsize(local_path)
    sock.sendall(f"PUT {size} {remote_path}\n".encode())
    resp = recv_line(sock)
    if resp != "READY":
        print(resp)
        return
    with open(local_path, "rb") as f:
        while chunk := f.read(4096):
            sock.sendall(chunk)
    print(recv_line(sock))


def main() -> None:
    p = argparse.ArgumentParser(description="Wii Debug Server CLI client")
    p.add_argument("host", help="Wii IP address")
    p.add_argument("--port", type=int, default=7331)
    sub = p.add_subparsers(dest="action", required=True)

    sub.add_parser("ping")
    sub.add_parser("info")
    s = sub.add_parser("ls"); s.add_argument("path", default="sd:/", nargs="?")
    s = sub.add_parser("get"); s.add_argument("remote"); s.add_argument("local")
    s = sub.add_parser("put"); s.add_argument("local"); s.add_argument("remote")
    s = sub.add_parser("rm"); s.add_argument("path")
    s = sub.add_parser("nand-ls"); s.add_argument("path", default="/", nargs="?")
    s = sub.add_parser("nand-get"); s.add_argument("remote"); s.add_argument("local")
    s = sub.add_parser("mem"); s.add_argument("hex_addr"); s.add_argument("length", type=int)

    args = p.parse_args()
    with socket.create_connection((args.host, args.port), timeout=10) as sock:
        if args.action == "ping":
            cmd_simple(sock, "PING")
        elif args.action == "info":
            cmd_simple(sock, "INFO")
        elif args.action == "ls":
            cmd_ls(sock, f"LS {args.path}")
        elif args.action == "get":
            cmd_get(sock, f"GET {args.remote}", args.local)
        elif args.action == "put":
            cmd_put(sock, args.local, args.remote)
        elif args.action == "rm":
            cmd_simple(sock, f"RM {args.path}")
        elif args.action == "nand-ls":
            cmd_ls(sock, f"NAND_LS {args.path}")
        elif args.action == "nand-get":
            cmd_get(sock, f"NAND_GET {args.remote}", args.local)
        elif args.action == "mem":
            sock.sendall(f"MEM {args.hex_addr} {args.length}\n".encode())
            hdr = recv_line(sock)
            if not hdr.startswith("OK "):
                print(hdr)
            else:
                size = int(hdr.split()[1])
                data = recv_exact(sock, size)
                print(data.hex(" "))


if __name__ == "__main__":
    main()
