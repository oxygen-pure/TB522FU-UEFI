#!/usr/bin/env python3
"""Resize partition 19 win_install to 9 GiB and 21 Windows to the rest of the 80 GiB gap.

Inputs: current 4Kn GPT sectors (p_hdr LBA1, p_ent LBA2, b_ent LBA123871230, b_hdr LBA123871231).
Preserves all other entries and the 19/20/21 GUIDs/names/types; sets BIT1 (attr 0x2) on 19/21.
"""
import argparse, struct, zlib, hashlib, os

SECTOR=4096
WIN_INSTALL_SECTORS = 9 * 1024 * 1024 * 1024 // SECTOR  # 2359296
MSR_SECTORS = 16 * 1024 * 1024 // SECTOR               # 4096
GAP_END = 123365031
ESP_START = 123365032
ROOT_END = 102393511
START19 = 102393856

def crc32(b): return zlib.crc32(b) & 0xffffffff

def parse_header(sec):
    if sec[:8] != b'EFI PART': raise SystemExit('bad GPT signature')
    rev,hsz,hcrc,res = struct.unpack_from('<IIII',sec,8)
    if hsz < 92 or hsz > len(sec): raise SystemExit('bad header size')
    cur,bak,first,last = struct.unpack_from('<QQQQ',sec,24)
    disk_guid = sec[56:72]
    elba,num,esz,ecrc = struct.unpack_from('<QIII',sec,72)
    body=bytearray(sec[:hsz]); body[16:20]=b'\0\0\0\0'
    if crc32(body)!=hcrc: raise SystemExit('header CRC mismatch')
    return dict(rev=rev,hsz=hsz,hcrc=hcrc,cur=cur,bak=bak,first=first,last=last,
                disk_guid=disk_guid,elba=elba,num=num,esz=esz,ecrc=ecrc)

def fix_hdr(sec):
    hsz=struct.unpack_from('<I',sec,12)[0]
    h=bytearray(sec[:hsz]); h[16:20]=b'\0\0\0\0'
    struct.pack_into('<I',h,16,crc32(h)); sec[:hsz]=h

def name_of(e): return e[56:128].decode('utf-16le','replace').split('\0')[0]

def main():
    ap=argparse.ArgumentParser()
    for x in ('p-hdr','p-ent','b-ent','b-hdr','outdir'): ap.add_argument('--'+x, required=True)
    a=ap.parse_args()
    ph=bytearray(open(a.p_hdr,'rb').read()); pe=bytearray(open(a.p_ent,'rb').read())
    be=bytearray(open(a.b_ent,'rb').read()); bh=bytearray(open(a.b_hdr,'rb').read())
    if len(ph)!=SECTOR or len(bh)!=SECTOR: raise SystemExit('header size')
    hp=parse_header(ph); hb=parse_header(bh)
    if hp['cur']!=1 or hp['elba']!=2: raise SystemExit('primary geometry')
    if hb['cur']!=123871231 or hb['elba']!=123871230: raise SystemExit('backup geometry')
    if hp['num']!=hb['num'] or hp['num']<21: raise SystemExit('entry count')
    if len(pe)!=hp['num']*hp['esz'] or len(be)!=hb['num']*hb['esz']: raise SystemExit('entry sizes')
    if pe!=be: raise SystemExit('primary/backup entries differ')
    if crc32(pe)!=hp['ecrc'] or crc32(be)!=hb['ecrc']: raise SystemExit('entries CRC')
    ents={}
    for i in range(hp['num']):
        e=pe[i*hp['esz']:(i+1)*hp['esz']]
        if e[:16]==b'\0'*16: continue
        st,en,attr=struct.unpack_from('<QQQ',e,32)
        ents[i+1]=(name_of(e),st,en,attr,e)
    if ents[17][0]!='sunuefi_root' or ents[17][2]!=ROOT_END: raise SystemExit('root layout changed')
    if ents[18][0]!='sunuefi_esp' or ents[18][1]!=ESP_START: raise SystemExit('esp layout changed')
    for n in (19,20,21):
        if n not in ents: raise SystemExit(f'missing partition {n}')
    names=[ents[19][0],ents[20][0],ents[21][0]]
    print('current 19/20/21:', [(n, ents[n][1], ents[n][2], ents[n][3]) for n in (19,20,21)])
    p19s=START19
    p19e=p19s+WIN_INSTALL_SECTORS-1
    p20s=p19e+1; p20e=p20s+MSR_SECTORS-1
    p21s=p20e+1; p21e=GAP_END
    if p19s<102393512 or p21e!=GAP_END or p21s>p21e: raise SystemExit('gap overflow')
    new={19:(p19s,p19e,0x2),20:(p20s,p20e,0),21:(p21s,p21e,0x2)}
    for n,(st,en,attr) in new.items():
        e=pe[(n-1)*hp['esz']:n*hp['esz']]
        if e[:16]==b'\0'*16: raise SystemExit('empty entry')
        struct.pack_into('<QQQ',e,32,st,en,attr)
        pe[(n-1)*hp['esz']:n*hp['esz']]=e
        be[(n-1)*hb['esz']:n*hb['esz']]=e
    pe_crc=crc32(pe); be_crc=crc32(be)
    struct.pack_into('<I',ph,88,pe_crc); struct.pack_into('<I',bh,88,be_crc)
    fix_hdr(ph); fix_hdr(bh)
    hp2=parse_header(ph); hb2=parse_header(bh)
    assert hp2['ecrc']==pe_crc and hb2['ecrc']==be_crc
    assert crc32(pe)==pe_crc and crc32(be)==be_crc and pe==be
    os.makedirs(a.outdir,exist_ok=True)
    outs={'p_ent.bin':bytes(pe),'p_hdr.bin':bytes(ph),'b_ent.bin':bytes(be),'b_hdr.bin':bytes(bh)}
    for fn,data in outs.items(): open(os.path.join(a.outdir,fn),'wb').write(data)
    print('new layout:')
    for n,(st,en,attr) in new.items():
        print(f'  {n} {names[n-19]}: {st}..{en} ({(en-st+1)*SECTOR//1024//1024} MiB) attr={attr:#x}')
    print('p_ent CRC %08x p_hdr CRC %08x' % (pe_crc, struct.unpack_from('<I',ph,16)[0]))
    for fn in sorted(outs): print(fn, len(outs[fn]), hashlib.sha256(outs[fn]).hexdigest())

if __name__=='__main__': main()
