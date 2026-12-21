#!/usr/bin/env python3
"""Generate a5_capture_pkts.h for mojito_audio's WCD9390 capture path.

Pure host-side packet builder (no device access). Capture graph layout follows
TB522FU.m4: device subgraph 0x4009 (CODEC_DMA_TX1 0x6090 -> LOG 0x6091),
stream subgraph 0x4003 (LOG 0x6020 -> MFC 0x6021 -> PCM_CNV 0x6022 ->
PCM_ENC 0x6023 -> RD_SH 0x6024), cross 0x6091 -> 0x6020. Packet layouts follow
the Linux q6apm/audioreach builders documented in the repro README.
Usage: gen_a5_capture.py <output_header>
"""
import struct
import sys


def gpr_hdr(opcode, pkt_size, src_port=1, dest_port=1, token=0,
            src_domain=3, dest_domain=2):
    return struct.pack('<IIIIII', (6 << 4) | (pkt_size << 8),
                       dest_domain | (src_domain << 8), src_port, dest_port,
                       token, opcode)


def apm_cmd(opcode, payload, token=0, src_port=1, dest_port=1):
    pkt_size = 24 + 16 + len(payload)
    return gpr_hdr(opcode, pkt_size, src_port, dest_port, token) + \
        struct.pack('<IIII', 0, 0, 0, len(payload)) + payload


def param_data(iid, pid, payload):
    return struct.pack('<IIII', iid, pid, len(payload), 0) + payload


def set_cfg(payload, opcode=0x01001006):
    return apm_cmd(opcode, payload)


def graph_packet(graph_id, subgraph_id, perf, direction, sid, container_id,
                 cap, stack, pos, dom, modules, cross=None):
    def param_hdr(iid, pid, psize):
        return struct.pack('<IIII', iid, pid, psize, 0)

    sg_items = []
    for (sgid, pf, dr, sc) in [(subgraph_id, perf, direction, sid)]:
        x = struct.pack('<II', sgid, 3)
        x += struct.pack('<II', 0x0800100E, 4) + struct.pack('<I', pf)
        x += struct.pack('<II', 0x0800100F, 4) + struct.pack('<I', dr)
        x += struct.pack('<II', 0x08001010, 4) + struct.pack('<I', sc)
        sg_items.append(x)
    sg_body = struct.pack('<I', len(sg_items)) + b''.join(sg_items)
    sg_block = param_hdr(1, 0x08001001, len(sg_body)) + sg_body
    assert len(sg_block) % 8 == 0

    c_items = []
    c = struct.pack('<II', container_id, 4)
    c += struct.pack('<II', 0x08001011, 8) + struct.pack('<I', 1) + struct.pack('<I', cap)
    c += struct.pack('<II', 0x08001012, 4) + struct.pack('<I', pos)
    c += struct.pack('<II', 0x08001013, 4) + struct.pack('<I', stack)
    c += struct.pack('<II', 0x08001014, 4) + struct.pack('<I', dom)
    c_items.append(c)
    cb = struct.pack('<I', len(c_items)) + b''.join(c_items)
    c_block = param_hdr(1, 0x08001000, len(cb)) + cb
    assert len(c_block) % 8 == 0

    ml = struct.pack('<I', 1)
    mlo = struct.pack('<III', subgraph_id, container_id, len(modules))
    for mid, iid, mip, mop, conns in modules:
        mlo += struct.pack('<II', mid, iid)
    ml += mlo
    ml_block = param_hdr(1, 0x08001002, len(ml)) + ml
    ml_block += b'\0' * ((-len(ml_block)) % 8)

    mp = struct.pack('<I', len(modules))
    for mid, iid, mip, mop, conns in modules:
        mp += struct.pack('<II', iid, 1) + struct.pack('<II', 0x08001015, 8) + \
            struct.pack('<II', mip, mop)
    mp_block = param_hdr(1, 0x08001003, len(mp)) + mp
    mp_block += b'\0' * ((-len(mp_block)) % 8)

    conns = []
    if cross:
        src, dst, sp, dp = cross
        conns.append(struct.pack('<IIII', src, sp, dst, dp))
    for mid, iid, mip, mop, mc in modules:
        for dst, sp, dp in mc:
            conns.append(struct.pack('<IIII', iid, sp, dst, dp))
    mc = struct.pack('<I', len(conns)) + b''.join(conns)
    mc_block = param_hdr(1, 0x08001004, len(mc)) + mc
    mc_block += b'\0' * ((-len(mc_block)) % 8)

    payload = sg_block + c_block + ml_block + mp_block + mc_block
    pkt_size = 24 + 16 + len(payload)
    hdr = struct.pack('<IIIIII', (6 << 4) | (pkt_size << 8), 2 | (3 << 8),
                      1, 1, 0, 0x01001000)
    cmd = struct.pack('<IIII', 0, 0, 0, len(payload))
    return hdr + cmd + payload


def log_enable(iid):
    return param_data(iid, 0x08001026, struct.pack('<I', 1))


def log_cfg(iid, code, tap=1, mode=0):
    return param_data(iid, 0x08001031, struct.pack('<III', code, tap, mode))


def pcm_fmt(iid, interleave=1, bit_width=16, channels=2, rate=48000):
    chmap = [1, 2] if channels == 2 else list(range(1, channels + 1))
    media_cfg_len = (16 + channels + 3) & ~3
    payload_size = (16 + 12 + media_cfg_len + 7) & ~7
    media = struct.pack('<HHHHHHHH', bit_width, 1, bit_width, bit_width - 1, 1,
                        interleave, 0, channels) + bytes(chmap)
    media += b'\0' * (media_cfg_len - len(media))
    body = struct.pack('<III', 1, 0x09001000, media_cfg_len) + media
    body += b'\0' * (payload_size - 16 - len(body))
    return param_data(iid, 0x08001008, body)


def mfc_fmt(iid, rate=48000, bit_width=16, channels=2, chmap=None):
    if chmap is None:
        chmap = [1, 2]
    body = struct.pack('<IHH', rate, bit_width, channels) + \
        struct.pack('<%dH' % len(chmap), *chmap)
    body += b'\0' * ((-len(body)) % 4)
    return param_data(iid, 0x08001024, body)


def codec_dma_cfg(iid, rate=48000, bit_width=16, channels=2,
                  lpaif_type=1, intf_idx=4, data_format=1):
    chmap = [1, 2] if channels == 2 else list(range(1, channels + 1))
    active_mask = 0
    for i in range(len(chmap)):
        if chmap[i]:
            active_mask |= (1 << i)
    ep = param_data(iid, 0x08001017, struct.pack('<IHHI', rate, bit_width, channels, data_format))
    ep += b'\0' * ((-len(ep)) % 8)
    fs = param_data(iid, 0x08001018, struct.pack('<I', 1))
    fs += b'\0' * ((-len(fs)) % 8)
    intf = param_data(iid, 0x08001063, struct.pack('<III', lpaif_type, intf_idx, active_mask))
    intf += b'\0' * ((-len(intf)) % 8)
    pm = param_data(iid, 0x08001176, struct.pack('<I', 0))
    pm += b'\0' * ((-len(pm)) % 8)
    return ep + fs + intf + pm


def mgmt(opcode, sgid):
    return apm_cmd(opcode, param_data(1, 0x08001005, struct.pack('<II', 1, sgid)))


def capture_graphs():
    dev = graph_packet(0x4009, 0x4009, 2, 1, 2, 0x4009, 0x0b001001, 8192, 4, 2, [
        (0x07001024, 0x6090, 0, 1, [(0x6091, 1, 2)]),   # codec_dma_tx1 -> logger1
        (0x0700101a, 0x6091, 1, 1, []),                  # logger1
    ])
    stream = graph_packet(0x4003, 0x4003, 2, 1, 2, 0x4003, 0x0b001001, 8192, 4, 2, [
        (0x0700101a, 0x6020, 1, 1, [(0x6021, 1, 2)]),   # logger1 -> mfc1
        (0x07001015, 0x6021, 1, 1, [(0x6022, 1, 2)]),   # mfc1 -> pcm_converter1
        (0x07001003, 0x6022, 1, 1, [(0x6023, 1, 2)]),   # pcm_converter1 -> pcm_encoder1
        (0x07001004, 0x6023, 1, 1, [(0x6024, 1, 2)]),   # pcm_encoder1 -> rdsh_ep1
        (0x07001001, 0x6024, 1, 0, []),                  # rdsh_ep1
    ], cross=(0x6091, 0x6020, 1, 2))
    return dev, stream


def main():
    if len(sys.argv) != 2:
        raise SystemExit('usage: gen_a5_capture.py <output_header>')
    dev, stream = capture_graphs()
    pkts = [
        ('A5PktOpenDev', dev),
        ('A5PktOpenStream', stream),
        ('A5PktBeCdmaCfg', set_cfg(codec_dma_cfg(0x6090))),
        ('A5PktBeLogEn', set_cfg(log_enable(0x6091))),
        ('A5PktBeLogCfg', set_cfg(log_cfg(0x6091, 0x19ab))),
        ('A5PktFeLogEn', set_cfg(log_enable(0x6020))),
        ('A5PktFeLogCfg', set_cfg(log_cfg(0x6020, 0x19af))),
        ('A5PktFeMfcFmt', set_cfg(mfc_fmt(0x6021))),
        ('A5PktFeCnvFmt', set_cfg(pcm_fmt(0x6022, 1))),
        ('A5PktFeEncFmt', set_cfg(pcm_fmt(0x6023, 1))),
        ('A5PktPrepDev', mgmt(0x01001001, 0x4009)),
        ('A5PktPrepStream', mgmt(0x01001001, 0x4003)),
        ('A5PktStartDev', mgmt(0x01001002, 0x4009)),
        ('A5PktStartStream', mgmt(0x01001002, 0x4003)),
        ('A5PktStopDev', mgmt(0x01001003, 0x4009)),
        ('A5PktStopStream', mgmt(0x01001003, 0x4003)),
        ('A5PktCloseDev', mgmt(0x01001004, 0x4009)),
        ('A5PktCloseStream', mgmt(0x01001004, 0x4003)),
    ]
    out = ['/* Auto-generated by tools/gen_a5_capture.py. Do not edit. */', '#pragma once', '']
    for name, pkt in pkts:
        out.append('static const UCHAR %s[%d] = {' % (name, len(pkt)))
        for i in range(0, len(pkt), 16):
            out.append('    ' + ', '.join('0x%02x' % b for b in pkt[i:i + 16]) + ',')
        out.append('};')
        out.append('')
    with open(sys.argv[1], 'w') as f:
        f.write('\n'.join(out))
    print('wrote', len(pkts), 'packets:', [(n, len(p)) for n, p in pkts])


if __name__ == '__main__':
    main()
