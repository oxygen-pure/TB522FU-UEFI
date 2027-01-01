#!/usr/bin/env python3
"""PC-side host client for mojitolink (Windows USB device-mode RPC)."""
import argparse, struct, sys, time
import usb.core, usb.util

VID, PID = 0x1209, 0x8752
EP_IN, EP_OUT = 0x81, 0x01
MAX_CHUNK = 56000
_rxbuf = bytearray()

def find(wait=0):
    deadline = time.time() + wait
    while True:
        try:
            dev = usb.core.find(idVendor=VID, idProduct=PID)
        except Exception as e:
            dev = None
            err = e
        if dev is not None:
            return dev
        if time.time() >= deadline:
            raise SystemExit("device 1209:8752 not found")
        time.sleep(1)

def open_dev(wait=0):
    # Vendor-specific function device: Linux may leave it unconfigured until
    # a client issues SET_CONFIGURATION. Retry through boot/half-enum states
    # instead of returning an unusable handle.
    deadline = time.time() + max(wait, 0)
    last = None
    while True:
        try:
            dev = usb.core.find(idVendor=VID, idProduct=PID)
            if dev is not None:
                try:
                    dev.get_active_configuration()
                except usb.core.USBError:
                    dev.set_configuration()
                return dev
        except Exception as e:
            last = e
        if time.time() >= deadline:
            if last is not None:
                raise SystemExit(f"device 1209:8752 not usable: {last}")
            raise SystemExit("device 1209:8752 not found")
        time.sleep(0.5)

def read_exact(dev, n, timeout=60000):
    global _rxbuf
    while len(_rxbuf) < n:
        b = dev.read(EP_IN, 65536, timeout=timeout)
        if not b:
            raise SystemExit("short USB read")
        _rxbuf.extend(b)
    out = bytes(_rxbuf[:n])
    del _rxbuf[:n]
    return out

def rpc(dev, op, payload=b'', timeout=120000):
    body = bytes([op]) + payload
    if len(body) > 60000:
        raise SystemExit("request too large")
    pkt = struct.pack('<I', len(body)) + body
    dev.write(EP_OUT, pkt, timeout=5000)
    hdr = read_exact(dev, 4, timeout)
    ln = struct.unpack('<I', hdr)[0]
    if ln > 60008:
        raise SystemExit(f"bad response length {ln}")
    return read_exact(dev, ln, timeout)

def cmd_ping(dev):
    r = rpc(dev, 1, timeout=10000)
    print(r[4:].decode('utf-8', 'replace'), end='')

def cmd_exec(dev, args):
    cmd = ' '.join(args)
    r = rpc(dev, 2, cmd.encode('utf-8', 'replace'))
    if len(r) < 8:
        raise SystemExit(f"short response {r[:32].hex()}")
    status, code = struct.unpack('<II', r[:8])
    if status:
        raise SystemExit(f"rpc status {status:#x}")
    out = r[8:]
    sys.stdout.buffer.write(out)
    if out and not out.endswith(b'\n'):
        sys.stdout.buffer.write(b'\n')
    sys.stdout.buffer.flush()
    raise SystemExit(0 if code == 0 else (code & 0xff or 1))

def cmd_read(dev, winpath, localpath):
    path = winpath.encode('utf-8')
    total = 0
    with open(localpath, 'wb') as f:
        off = 0
        while True:
            r = rpc(dev, 3, struct.pack('<II', off, MAX_CHUNK) + path)
            if len(r) < 4:
                raise SystemExit("short response")
            status = struct.unpack('<I', r[:4])[0]
            if status:
                raise SystemExit(f"read {winpath} failed: win error {status:#x}")
            if len(r) < 8:
                raise SystemExit("short response 2")
            n = struct.unpack('<I', r[4:8])[0]
            data = r[8:8+n]
            if len(data) != n:
                raise SystemExit("truncated data")
            f.write(data)
            total += n
            off += n
            if n < MAX_CHUNK:
                break
    print(f"read {total} bytes -> {localpath}")

def cmd_write(dev, localpath, winpath):
    data = open(localpath, 'rb').read()
    path = winpath.encode('utf-8')
    chunk = 56000 - 4 - len(path) - 1
    if chunk <= 0:
        raise SystemExit("path too long")
    off = 0
    total = 0
    while off < len(data) or (len(data) == 0 and off == 0):
        part = data[off:off + chunk]
        payload = struct.pack('<I', off) + path + b'\0' + part
        r = rpc(dev, 4, payload)
        if len(r) < 8:
            raise SystemExit(f"short response {r[:32].hex()}")
        status, written = struct.unpack('<II', r[:8])
        if status:
            raise SystemExit(f"write {winpath} @{off} failed: win error {status:#x}")
        if written != len(part):
            raise SystemExit(f"short write at {off}: {written}/{len(part)}")
        off += written
        total += written
        if len(data) == 0:
            break
    print(f"wrote {total} bytes to {winpath}")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wait', type=float, default=0)
    sub = ap.add_subparsers(dest='cmd', required=True)
    sub.add_parser('ping')
    p = sub.add_parser('exec'); p.add_argument('args', nargs=argparse.REMAINDER)
    p = sub.add_parser('read'); p.add_argument('winpath'); p.add_argument('localpath')
    p = sub.add_parser('write'); p.add_argument('localpath'); p.add_argument('winpath')
    a = ap.parse_args()
    dev = open_dev(a.wait)
    if a.cmd == 'ping': cmd_ping(dev)
    elif a.cmd == 'exec': cmd_exec(dev, a.args)
    elif a.cmd == 'read': cmd_read(dev, a.winpath, a.localpath)
    elif a.cmd == 'write': cmd_write(dev, a.localpath, a.winpath)

if __name__ == '__main__':
    main()
