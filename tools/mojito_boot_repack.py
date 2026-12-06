#!/usr/bin/env python3
"""mojito 合体 BOOT 重打包器（实验 1 直通/探针 + 实验 2 请求页 selector）

机制照抄 SunUEFI piano-boot-repack.c 的语义（简化版，无 NEXTv1 双页原子性/RSTR 目录）：
- ABL 正常启动进入 code1（kernel_start+4 处 B 指令）的目标地址 → 钩子 = 改写 code1 目标
- payload 放在 PAGE+span 之后（Image 内存 span 之外，不被内核 BSS 清零）

布局（kernel 相对偏移）：
  实验 1（--probe / 默认直通）：selector @ span（16B，1 条 B 指令）
  实验 2（--exp2）：请求页 @ span（4KB）+ selector @ span+8KB（1 页）+ shim 占位 @ span+12KB（1 页）

实验 2 请求页格式（512B 扇区，其余零）：
  0-7   魔数 "MOJREQ1"（缺/损 → 默认 Android，断电安全）
  8-11  target: 0=Android 1=UEFI
  12-15 seq（写序号，防回退）
  selector 逻辑：魔数匹配且 target==1 → shim 占位；否则直通原始 stext

用法:
  mojito_boot_repack.py probe   --input stock.img
  mojito_boot_repack.py repack  --input stock.img --output wrapped.img [--probe] [--exp2]
  mojito_boot_repack.py restore --input wrapped.img --original stock.img
  mojito_boot_repack.py request --output page.bin --target 1 --seq 1
"""
import struct, sys, hashlib

PAGE = 4096
BOOT_BYTES = 96 * 1024 * 1024
REQ_MAGIC = b"MOJREQ1\x00"          # 8 字节
SEL_OFF = 8192                      # selector 在 span 之后 8KB（前 8KB 是请求页）
SHIM_OFF = 12288                    # shim 占位在 span 后 12KB
TARGET_ANDROID, TARGET_UEFI = 0, 1

def le32(b, o): return struct.unpack_from("<I", b, o)[0]
def le64(b, o): return struct.unpack_from("<Q", b, o)[0]

def branch_target(code):
    """AArch64 B 解码（piano-boot-repack.c:123 同语义）：分支位于 kernel+4，target 相对 kernel_start"""
    if code >> 26 != 5: return -1
    delta = code & 0x3FFFFFF
    if delta & 0x2000000: delta -= 0x4000000
    return 4 + delta * 4

def make_branch(from_off, to_off):
    """B 指令：PC = kernel+from_off，target = kernel+to_off"""
    delta = (to_off - from_off) // 4
    assert -(1 << 25) <= delta < (1 << 25), f"分支超范围: {delta}"
    return struct.pack("<I", 0x14000000 | (delta & 0x3FFFFFF))

def parse_boot(b):
    assert b[:8] == b"ANDROID!", "不是 Android BOOT 镜像"
    version = le32(b, 40); hs = le32(b, 20)
    assert (version == 3 and hs == 1580) or (version == 4 and hs == 1584), f"不支持的 BOOT header"
    s = {"version": version, "kernel_bytes": le32(b, 8)}
    assert PAGE <= s["kernel_bytes"] <= len(b) - 64, "kernel 范围异常"
    k = PAGE
    s["span"] = le64(b, k + 16)
    assert b[k:k+2] == b"MZ" or le32(b, k) == 0xD503201F, "code0 不是 MZ/NOP"
    assert b[k+56:k+60] == b"ARMd", "Image magic 缺失"
    assert not (le64(b, k + 24) & 1) and le64(b, k + 8) % (2*1024*1024) == 0, "Image 头字段异常"
    assert s["span"] >= s["kernel_bytes"] and s["span"] < BOOT_BYTES, "span 异常"
    s["stext"] = branch_target(le32(b, k + 4))
    assert 64 <= s["stext"] < s["kernel_bytes"], "code1 分支目标异常"
    footer = b[-64:]
    s["has_avb"] = footer[:4] == b"AVBf"
    if s["has_avb"]:
        s["avb_image_size"] = struct.unpack_from(">Q", footer, 12)[0]
        s["vbmeta_offset"] = struct.unpack_from(">Q", footer, 20)[0]
        s["vbmeta_size"] = struct.unpack_from(">Q", footer, 28)[0]
        assert b[s["vbmeta_offset"]:s["vbmeta_offset"]+4] == b"AVB0", "vbmeta 魔数异常"
    return s

# ---------- 实验 2 selector 机器码生成（手编码 AArch64） ----------
def enc_adr(rd, off):
    assert -(1 << 20) <= off < (1 << 20), "adr 超范围"
    v = off & 0x1FFFFF
    immlo, immhi = v & 3, (v >> 2) & 0x7FFFF
    return struct.pack("<I", 0x10000000 | (immlo << 29) | (immhi << 5) | rd)

def enc_ldr_wuimm(rt, rn, byte_off):
    assert byte_off % 4 == 0 and byte_off // 4 < 4096
    return struct.pack("<I", 0xB9400000 | ((byte_off // 4) << 10) | (rn << 5) | rt)

def enc_movz_w(rd, imm16, hw): return struct.pack("<I", 0x52800000 | (hw << 21) | (imm16 << 5) | rd)
def enc_movk_w(rd, imm16, hw): return struct.pack("<I", 0x72A00000 | (hw << 21) | (imm16 << 5) | rd)
def enc_subs_wzr_wm(rn, rm): return struct.pack("<I", 0x6B000000 | (rm << 16) | (rn << 5) | 31)
def enc_cmp_imm(rn, imm12): return struct.pack("<I", 0x71000000 | (imm12 << 10) | (rn << 5) | 31)
def enc_b_ne(off): return struct.pack("<I", 0x54000001 | (((off // 4) & 0x7FFFF) << 5))
def enc_b_eq(off): return struct.pack("<I", 0x54000000 | (((off // 4) & 0x7FFFF) << 5))
def enc_b(off): return struct.pack("<I", 0x14000000 | ((off // 4) & 0x3FFFFFF))

def build_selector_v2(sel_off, stext_off, shim_off):
    """sel_off/stext_off/shim_off 均为 kernel 相对偏移；请求页在 span = sel_off - SEL_OFF
    逻辑：adr x9=请求页 → 校验魔数两字（不符→b stext）→ ldr target → ==1 则 b shim → 默认 b stext
    关键：条件分支（±1MB）只做短跳到下一指令；长跳（6.7MB 到 stext）全部用无条件 b（±128MB）。
    所有分支以指令实际所在地址（sel_off + buffer 偏移）为 PC 基准编码。"""
    req_off = sel_off - SEL_OFF
    ADR, MZ1, MK1, MZ2, MK2, L1, C1, BEQ1, BST1, L2, C2, BEQ2, BST2, L3, C3, BEQ3, BST3 = range(0, 68, 4)
    out = bytearray(68)
    def put(o, insn): out[o:o+4] = insn
    put(ADR, enc_adr(9, req_off - sel_off))
    put(MZ1, enc_movz_w(12, 0x4f4d, 0)); put(MK1, enc_movk_w(12, 0x524a, 1))   # w12="MOJR"
    put(MZ2, enc_movz_w(13, 0x5145, 0)); put(MK2, enc_movk_w(13, 0x0031, 1))   # w13="EQ1\0"
    put(L1, enc_ldr_wuimm(10, 9, 0))
    put(C1, enc_subs_wzr_wm(10, 12))
    put(BEQ1, enc_b_eq((L2) - BEQ1))                  # 魔数字1 相等 → 继续
    put(BST1, make_branch(sel_off + BST1, stext_off)) # 不符 → stext（长跳）
    put(L2, enc_ldr_wuimm(11, 9, 4))
    put(C2, enc_subs_wzr_wm(11, 13))
    put(BEQ2, enc_b_eq((L3) - BEQ2))                  # 魔数字2 相等 → 继续
    put(BST2, make_branch(sel_off + BST2, stext_off))
    put(L3, enc_ldr_wuimm(11, 9, 8))
    put(C3, enc_cmp_imm(11, 1))
    put(BEQ3, enc_b_eq(shim_off - sel_off - BEQ3))    # target==1 → shim（12KB，短跳内）
    put(BST3, make_branch(sel_off + BST3, stext_off)) # 默认 → stext
    return bytes(out)

def cmd_probe(inp):
    b = open(inp, "rb").read()
    s = parse_boot(b)
    print(f"SHA256: {hashlib.sha256(b).hexdigest()}")
    print(f"BOOT v{s['version']} kernel_bytes={s['kernel_bytes']} span={s['span']} stext=kernel+{s['stext']}")
    print(f"AVB: image_size={s.get('avb_image_size')} vbmeta@{s.get('vbmeta_offset',0):#x}")
    print(f"exp2 布局: 请求页@{PAGE+s['span']:#x} selector@{PAGE+s['span']+SEL_OFF:#x} shim@{PAGE+s['span']+SHIM_OFF:#x}")

def cmd_repack(inp, outp, mode="direct", probe=False):
    b = bytearray(open(inp, "rb").read())
    orig_sha = hashlib.sha256(bytes(b)).hexdigest()
    s = parse_boot(bytes(b))
    span = s["span"]
    if mode == "exp1":
        sel_pos, new_kernel = PAGE + span, span + PAGE
        sel_code = struct.pack("<I", 0x14000000) if probe else make_branch(span, s["stext"])
        b[sel_pos:sel_pos+len(sel_code)] = sel_code
        b[sel_pos+4:sel_pos+16] = b"\x00" * 12
        print(f"  selector@{sel_pos:#x}: {'挂起探针（自旋）' if probe else '直通（跳回原 stext）'}")
    else:
        sel_pos = PAGE + span + SEL_OFF
        shim_pos = PAGE + span + SHIM_OFF
        new_kernel = span + SHIM_OFF + PAGE
        assert all(x == 0 for x in b[PAGE+span:PAGE+span+SHIM_OFF+PAGE]), "payload 区非零"
        sel_code = build_selector_v2(span + SEL_OFF, s["stext"], span + SHIM_OFF)
        b[PAGE+4:PAGE+8] = make_branch(4, span + SEL_OFF)        # code1 → selector（核心钩子！）
        b[sel_pos:sel_pos+len(sel_code)] = sel_code
        b[shim_pos:shim_pos+4] = struct.pack("<I", 0x14000000)   # shim 占位：b . 自旋
        print(f"  请求页@{PAGE+span:#x}（当前全零=默认 Android）")
        print(f"  selector@{sel_pos:#x}（{len(sel_code)}B 机器码，含请求页判定）")
        print(f"  shim 占位@{shim_pos:#x}（自旋）")
    struct.pack_into("<I", b, 8, new_kernel)
    open(outp, "wb").write(bytes(b))
    print(f"重打包完成: {outp}")
    print(f"  原 SHA256: {orig_sha}")
    print(f"  新 SHA256: {hashlib.sha256(bytes(b)).hexdigest()}")
    print(f"  kernel_size: {s['kernel_bytes']} -> {new_kernel}（+{new_kernel-s['kernel_bytes']}）")
    print(f"  code1: {'B payload(kernel+' + str(span + SEL_OFF) + ')' if mode == 'exp2' else ('B selector(kernel+' + str(span) + ')' if not probe else 'B probe(kernel+' + str(span) + ')')}" if mode == 'exp1' or mode == 'exp2' else "")
    print(f"  code1 原始 stext = kernel+{s['stext']}（exp2 的 Android 直通目标）")

def cmd_restore(inp, orig):
    o = open(orig, "rb").read()
    s_orig = parse_boot(o)
    w = bytearray(open(inp, "rb").read())
    assert w[:8] == b"ANDROID!" and le32(w, 40) == s_orig["version"], "不是同格式 BOOT"
    span = s_orig["span"]
    assert le32(w, 8) > span, "不是 wrapped 布局"
    b = bytearray(w)
    b[PAGE+4:PAGE+8] = make_branch(4, s_orig["stext"])            # code1 还原
    b[PAGE+span:PAGE+le32(w, 8)] = b"\x00" * (le32(w, 8) - span)  # payload 区全清
    struct.pack_into("<I", b, 8, s_orig["kernel_bytes"])
    ok = bytes(b) == o
    print(f"还原逐字节比对: {'一致 ✓' if ok else '不一致 ✗'}")
    return 0 if ok else 1

def cmd_request(outp, target, seq):
    """生成 512B 请求页内容（供 Android 侧 dd 写入）"""
    page = bytearray(512)
    page[0:8] = REQ_MAGIC
    struct.pack_into("<I", page, 8, target)
    struct.pack_into("<I", page, 12, seq)
    open(outp, "wb").write(bytes(page))
    print(f"请求页已生成: {outp} target={target} seq={seq}")

def main():
    cmd = sys.argv[1]
    args, flags = {}, set()
    for a in sys.argv[2:]:
        if a.startswith("--"):
            if "=" in a: kk, v = a.split("=", 1); args[kk.lstrip("-")] = v
            else: flags.add(a.lstrip("-"))
    get = lambda n: args.get(n)
    if cmd == "probe": cmd_probe(get("input"))
    elif cmd == "repack": cmd_repack(get("input"), get("output"),
        mode="exp2" if "exp2" in flags else "exp1", probe="probe" in flags)
    elif cmd == "restore": sys.exit(cmd_restore(get("input"), get("original")))
    elif cmd == "request": cmd_request(get("output"), int(get("target")), int(get("seq")))
    else: print(__doc__); sys.exit(2)

main()
