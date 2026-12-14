#!/usr/bin/env python3
"""Generate native PQ/HDR10 test clips for the mojito panel.

Two clips, both 1920x1080@30, H.264 High10 (decodable without
RPM Fusion) tagged BT.2020 / SMPTE ST 2084:

  gray_hdr264.mkv  - 10 vertical bands: 0/5/10/50/100/203/400/600/800/1000 nit
  color_hdr264.mkv - row 1: BT.2020 R/G/B/W at 203 nit
                     row 2: the same-luminance sRGB primaries in BT.2020

Play with `mpv --vo=gpu-next --target-colorspace-hint=yes --fs`.
Requires ffmpeg with libx264 (10-bit) and the setparams filter.
"""
import argparse
import pathlib
import struct
import subprocess

W, H, FPS = 1920, 1080, 30
M1, M2 = 2610 / 16384, 2523 / 4096 * 128
C1, C2, C3 = 3424 / 4096, 2413 / 4096 * 32, 2392 / 4096 * 32
SRGB_TO_XYZ = ((0.4124564, 0.3575761, 0.1804375),
               (0.2126729, 0.7151522, 0.0721750),
               (0.0193339, 0.1191920, 0.9503041))
XYZ_TO_2020 = ((1.7166512, -0.3556708, -0.2533663),
               (-0.6666844, 1.6164812, 0.0157685),
               (0.0176399, -0.0427706, 0.9421031))


def pq_code(linear):
    """Linear light (1.0 = 1000 nit) to a 10-bit PQ code."""
    luminance = max(linear, 0.0) / 10.0  # /10000 nit, 1.0 == 1000 nit
    value = ((C1 + C2 * luminance ** M1) /
             (1 + C3 * luminance ** M1)) ** M2
    return max(0, min(1023, round(value * 1023)))


def to_ycbcr(rgb_linear):
    r, g, b = (pq_code(c) / 1023.0 for c in rgb_linear)
    y = 0.2627 * r + 0.6780 * g + 0.0593 * b
    cb = (b - y) / 1.9404
    cr = (r - y) / 1.7919
    return (max(64, min(940, round(64 + y * 876))),
            max(64, min(960, round(512 + cb * 896))),
            max(64, min(960, round(512 + cr * 896))))


def matrix(m, v):
    return [sum(m[i][j] * v[j] for j in range(3)) for i in range(3)]


def write_clip(path, top, bottom, ncols, seconds):
    """top/bottom: same-length lists of linear RGB patches (ncols each)."""
    y_rows, u_rows, v_rows = [], [], []
    for y in range(H):
        row = top if y < H // 2 else bottom
        y_rows.append(b"".join(
            struct.pack("<H", to_ycbcr(row[min(x * ncols // W, ncols - 1)])[0])
            for x in range(W)))
    for y in range(H // 2):
        row = top if y < H // 4 else bottom
        u, v = bytearray(), bytearray()
        for x in range(W // 2):
            _, cb, cr = to_ycbcr(row[min(x * 2 * ncols // W, ncols - 1)])
            u += struct.pack("<H", cb)
            v += struct.pack("<H", cr)
        u_rows.append(bytes(u))
        v_rows.append(bytes(v))
    with open(path, "wb") as f:
        for _ in range(FPS * seconds):
            for plane in (y_rows, u_rows, v_rows):
                for row in plane:
                    f.write(row)


def encode(raw, out):
    subprocess.run([
        "ffmpeg", "-hide_banner", "-loglevel", "error", "-y",
        "-f", "rawvideo", "-pix_fmt", "yuv420p10le", "-s", f"{W}x{H}",
        "-r", str(FPS), "-i", str(raw),
        "-vf", "setparams=color_primaries=bt2020:color_trc=smpte2084:"
               "colorspace=bt2020nc:range=limited",
        "-c:v", "libx264", "-preset", "fast",
        "-x264-params", "bitdepth=10:colorprim=bt2020:transfer=smpte2084:"
                        "colormatrix=bt2020nc:log-level=error",
        "-an", str(out)], check=True)


def gray_bands():
    nits = [0, 5, 10, 50, 100, 203, 400, 600, 800, 1000]
    return [[n / 1000.0] * 3 for n in nits]


def color_patches():
    white = 0.203  # 203 nit white; linear 1.0 == 1000 nit

    def scale_to_203(rgb):
        luminance = 0.2627 * rgb[0] + 0.6780 * rgb[1] + 0.0593 * rgb[2]
        return [c * white / luminance for c in rgb]

    srgb_in_2020 = [matrix(XYZ_TO_2020, matrix(SRGB_TO_XYZ, p))
                    for p in ((1, 0, 0), (0, 1, 0), (0, 0, 1))]
    return (
        [[white / 0.2627, 0, 0], [0, white / 0.6780, 0],
         [0, 0, white / 0.0593], [white, white, white]],
        [scale_to_203(p) for p in srgb_in_2020] + [[white, white, white]],
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=pathlib.Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)

    bands = gray_bands()
    write_clip(args.out / "gray_pq.yuv", bands, bands, 10, 8)
    encode(args.out / "gray_pq.yuv", args.out / "gray_hdr264.mkv")

    top, bottom = color_patches()
    write_clip(args.out / "color_pq.yuv", top, bottom, 4, 6)
    encode(args.out / "color_pq.yuv", args.out / "color_hdr264.mkv")
    print("wrote", args.out / "gray_hdr264.mkv", "and", args.out / "color_hdr264.mkv")


if __name__ == "__main__":
    main()