#!/usr/bin/env python3
"""Generate graph_pkts.h (APM_CMD_GRAPH_OPEN for graphs 0 and 40).

Graph layout follows TB522FU.m4: frontend sg 0x4001 (WR_SH 0x6001 -> PCM_DEC
0x6002 -> PCM_CNV 0x6003 -> LOG 0x6004), backend sg 0x4010 (LOG 0x6100 ->
MFC 0x6101 -> TDM_RX 0x6102), cross-graph connection 0x6004 -> 0x6100.
Usage: gen_graph.py <output_header>
"""
import struct, sys

def graph_packet(graph_id, subgraph_id, perf, direction, sid, container_id, cap,
                 stack, pos, dom, modules, cross=None):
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
        mp += struct.pack('<II', iid, 1) + struct.pack('<II', 0x08001015, 8) + struct.pack('<II', mip, mop)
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
    hdr = struct.pack('<IIIIII', (6 << 4) | (pkt_size << 8), 2 | (3 << 8), 1, 1, 0, 0x01001000)
    cmd = struct.pack('<IIII', 0, 0, 0, len(payload))
    return hdr + cmd + payload

def c_array(name, data):
    lines = [f'static const UCHAR {name}[{len(data)}] = {{']
    for i in range(0, len(data), 16):
        lines.append('    ' + ', '.join(f'0x{b:02x}' for b in data[i:i+16]) + ',')
    lines.append('};')
    return '\n'.join(lines)

def main():
    if len(sys.argv) != 2:
        raise SystemExit('usage: gen_graph.py <output_header>')
    graph0 = graph_packet(0, 0x4001, 2, 2, 1, 0x4001, 0x0b001001, 8192, 1, 2, [
        (0x07001000, 0x6001, 0, 1, [(0x6002, 1, 2)]),
        (0x07001005, 0x6002, 1, 1, [(0x6003, 1, 2)]),
        (0x07001003, 0x6003, 1, 1, [(0x6004, 1, 2)]),
        (0x0700101a, 0x6004, 1, 1, []),
    ])
    graph40 = graph_packet(40, 0x4010, 2, 1, 1, 0x4010, 0x0b001001, 8192, 1, 2, [
        (0x0700101a, 0x6100, 1, 1, [(0x6101, 1, 2)]),
        (0x07001015, 0x6101, 1, 1, [(0x6102, 1, 2)]),
        (0x0700100e, 0x6102, 1, 0, []),
    ], cross=(0x6004, 0x6100, 1, 2))
    out = (c_array('kGraph0', graph0) + '\n\n' + c_array('kGraph40', graph40) +
           f'\n#define GRAPH0_LEN {len(graph0)}\n#define GRAPH40_LEN {len(graph40)}\n')
    open(sys.argv[1], 'w').write(out)
    print('graph0', len(graph0), 'graph40', len(graph40))

if __name__ == '__main__':
    main()
