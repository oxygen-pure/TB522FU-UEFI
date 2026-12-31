#!/usr/bin/env python3
"""LZ4 legacy 帧 (magic 0x184C2102, Android ramdisk 'lz4 -l' 格式) 纯 Python 解码器。"""
import struct


def lz4_block_decompress(src, expected=8 * 1024 * 1024):
    """解码单个 LZ4 block（无 stored size 头的裸块）"""
    out = bytearray()
    pos, end = 0, len(src)
    while pos < end:
        token = src[pos]; pos += 1
        lit_len = token >> 4
        if lit_len == 15:
            while True:
                b = src[pos]; pos += 1
                lit_len += b
                if b != 255:
                    break
        out += src[pos:pos + lit_len]
        pos += lit_len
        if pos >= end:
            break
        offset = src[pos] | (src[pos + 1] << 8); pos += 2
        match_len = (token & 0xF) + 4
        if (token & 0xF) == 15:
            while True:
                b = src[pos]; pos += 1
                match_len += b
                if b != 255:
                    break
        start = len(out) - offset
        for i in range(match_len):
            out.append(out[start + i])
    return bytes(out)


def lz4_legacy_decompress(data):
    assert data[:4] == bytes.fromhex("02214C18"), f"magic={data[:4].hex()}"
    pos, out = 4, bytearray()
    while pos + 4 <= len(data):
        csize, = struct.unpack("<I", data[pos:pos + 4])  # legacy 块长是小端序
        pos += 4
        out += lz4_block_decompress(data[pos:pos + csize])
        pos += csize
    return bytes(out)


if __name__ == "__main__":
    import struct, sys
    src, dst = sys.argv[1], sys.argv[2]
    raw = lz4_legacy_decompress(open(src, "rb").read())
    open(dst, "wb").write(raw)
    print(f"{src}: {len(raw)} bytes -> {dst}")
