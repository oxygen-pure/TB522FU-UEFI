#!/usr/bin/env python3
"""Robust USB-CDC-ACM console helper for the mojito Fedora gadget.

Unlike tools/acm.py this never uses TCSAFLUSH / tty.setraw, which block when
the gadget's TX queue is stuck. It keeps the port in a sane raw-ish mode
(TCSANOW + CLOCAL), sends the whole command in one write with EAGAIN retries,
then drains output for the requested time.

Usage: python3 tools/mojito_serial.py [-t SECONDS] [-p PORT] "command"
"""
import argparse
import os
import select
import sys
import termios
import time

PORT = "/dev/ttyACM0"


def configure(fd: int) -> None:
    attrs = termios.tcgetattr(fd)
    iflag, oflag, cflag, lflag, ispeed, ospeed, cc = attrs
    iflag &= ~(termios.ICRNL | termios.IXON | termios.IXOFF | termios.INLCR | termios.IGNCR)
    oflag &= ~termios.OPOST
    lflag &= ~(termios.ECHO | termios.ICANON | termios.ISIG | termios.IEXTEN)
    cflag &= ~(termios.PARENB | termios.CSTOPB)
    cflag |= termios.CLOCAL | termios.CREAD | termios.CS8
    cc[termios.VMIN] = 0
    cc[termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, [iflag, oflag, cflag, lflag, ispeed, ospeed, cc])


def drain(fd: int, seconds: float) -> bytes:
    out = b""
    end = time.time() + seconds
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.05)
        if not r:
            continue
        try:
            chunk = os.read(fd, 65536)
        except BlockingIOError:
            continue
        except OSError:
            break
        if not chunk:
            break
        out += chunk
    return out


def write_all(fd: int, data: bytes, timeout: float = 10.0) -> None:
    end = time.time() + timeout
    view = memoryview(data)
    while view:
        try:
            n = os.write(fd, view)
            view = view[n:]
        except BlockingIOError:
            if time.time() > end:
                raise TimeoutError("serial write timed out")
            select.select([], [fd], [], 0.05)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("-t", "--time", type=float, default=3.0)
    ap.add_argument("-p", "--port", default=PORT)
    ap.add_argument("-q", "--quiet", action="store_true")
    ap.add_argument("command")
    args = ap.parse_args()

    fd = os.open(args.port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        configure(fd)
        drain(fd, 0.2)
        write_all(fd, b"\r")
        drain(fd, 0.3)
        write_all(fd, args.command.encode() + b"\r")
        out = drain(fd, args.time)
        if not args.quiet:
            sys.stdout.write(out.decode("utf-8", "replace"))
    finally:
        os.close(fd)


if __name__ == "__main__":
    main()
