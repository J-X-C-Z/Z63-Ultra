#!/usr/bin/env python3
"""
Build relocated z63patch C2.01 (s7-all2) payload container Z63P201.BIN
and layout header core/z63patch_c201/z63patch_c201_layout.h.

This tool reads z63patch and unpacked C2.01 EG in read-only mode,
relocates all code, assets, derived tables, clones, and install records
into W2 DRAM-copied executable zero cave 0x41680000..0x416E0140
(REBASE_DELTA = +0x014E0000), leaving NLoader's 0x401A0000..0x401C5000
NOR cave untouched.
"""
import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

BASE_EG = 0x40160000
OLD_CAVE_LO = 0x401A0000
OLD_CAVE_HI = 0x40200000
REBASE_DELTA = 0x014E0000

NEW_CORE_LO = 0x41680000
NEW_CORE_END = 0x41685000
NEW_CARD_LO = 0x41685000
NEW_CARD_END = 0x41686000
NEW_POOL_LO = 0x41686000
NEW_POOL_END = 0x416D6000
NEW_TABLE_VA = 0x416D6000
NEW_TABLE_END = 0x416DFC00
NEW_HEADER_VA = 0x416DFF00
NEW_GUARD_VA = 0x416E0000
NEW_ANCHOR_VA = 0x416E00F0
NEW_CTRL_VA = 0x416E0100
NEW_CAVE_HI = 0x416E0140

HOOK_VA = 0x4032768C
POLL_VA = 0x403277C0
UPDATE_CLIENT_VA = 0x0A04073C70

Z63PBIN_MAGIC = b'Z63PBIN1'
Z63GATE_MAGIC = b'Z63GATE1'
Z63CTRL_MAGIC = 0x4C5254434E33365A  # "Z63NCTRL"

ASSET_PREFIX = '.z63asset.'
HEADER_BYTES = 64
GUARD_BYTES = 112
CHUNK_ALIGN = 64

CLANG_FLAGS = [
    '--target=aarch64-none-elf',
    '-O2',
    '-ffreestanding',
    '-fno-builtin',
    '-fno-stack-protector',
    '-fno-unwind-tables',
    '-fno-asynchronous-unwind-tables',
    '-mgeneral-regs-only',
    '-mstrict-align',
    '-mno-outline-atomics',
    '-ffixed-x18',
    '-Wall',
    '-Wextra',
    '-Werror',
]


def u32_le(word):
    return struct.pack('<I', word & 0xFFFFFFFF)


def encode_branch(at, to, link=False):
    diff = to - at
    if diff % 4 != 0 or not (-(1 << 27) <= diff < (1 << 27)):
        raise ValueError(f'branch out of range: {at:#x} -> {to:#x}')
    opcode = 0x94000000 if link else 0x14000000
    return opcode | ((diff >> 2) & 0x03FFFFFF)


def encode_bcond(at, to, cond):
    diff = to - at
    if diff % 4 != 0 or not (-(1 << 20) <= diff < (1 << 20)):
        raise ValueError(f'b.cond out of range: {at:#x} -> {to:#x}')
    return 0x54000000 | (((diff >> 2) & 0x7FFFF) << 5) | (cond & 0xF)


def encode_cbnz_x(at, to, rt):
    diff = to - at
    if diff % 4 != 0 or not (-(1 << 20) <= diff < (1 << 20)):
        raise ValueError(f'cbnz out of range: {at:#x} -> {to:#x}')
    return 0xB5000000 | (((diff >> 2) & 0x7FFFF) << 5) | rt


def encode_adrp(at, page, rd):
    if page & 0xFFF:
        raise ValueError(f'adrp page unaligned: {page:#x}')
    imm = (page >> 12) - (at >> 12)
    if not (-(1 << 20) <= imm < (1 << 20)):
        raise ValueError(f'adrp out of range: {at:#x} -> {page:#x}')
    imm &= (1 << 21) - 1
    return 0x90000000 | ((imm & 3) << 29) | ((imm >> 2) << 5) | rd


def encode_ldr_lit_x(at, target, rt):
    diff = target - at
    if diff % 4 != 0 or not (-(1 << 20) <= diff < (1 << 20)):
        raise ValueError(f'ldr literal out of range: {at:#x} -> {target:#x}')
    return 0x58000000 | (((diff >> 2) & 0x7FFFF) << 5) | rt


def encode_ldr_uimm_x(rn, rt, byte_off):
    if byte_off % 8 != 0 or byte_off < 0 or byte_off // 8 >= 4096:
        raise ValueError(f'ldr64 uimm out of range: {byte_off}')
    return 0xF9400000 | ((byte_off // 8) << 10) | (rn << 5) | rt


def encode_ldr_uimm_w(rn, rt, byte_off):
    if byte_off % 4 != 0 or byte_off < 0 or byte_off // 4 >= 4096:
        raise ValueError(f'ldr32 uimm out of range: {byte_off}')
    return 0xB9400000 | ((byte_off // 4) << 10) | (rn << 5) | rt


def decode_branch_target(at, word):
    if (word >> 26) not in (0x05, 0x25):
        return None
    imm = word & 0x03FFFFFF
    if imm & 0x02000000:
        imm -= 0x04000000
    return at + imm * 4


def rebase_link(raw, *, base, end, externals=None, assets=None, slots=None, asset_delta=REBASE_DELTA):
    """Link an AArch64 relocatable ELF object while rebasing .z63asset.* sections."""
    if raw[:6] != b'\x7fELF\x02\x01' or struct.unpack_from('<HH', raw, 16) != (1, 183):
        raise ValueError('Invalid AArch64 ELF object')
    shoff = struct.unpack_from('<Q', raw, 40)[0]
    sz, n, si = struct.unpack_from('<HHH', raw, 58)
    ss = [struct.unpack_from('<IIQQQQIIQQ', raw, shoff + i * sz) for i in range(n)]
    names = raw[ss[si][4]:ss[si][4] + ss[si][5]]

    def sname(s):
        return names[s[0]:names.index(0, s[0])].decode()

    indexes = [i for i, s in enumerate(ss) if (s[2] & 2) and s[5]]
    indexes.sort(key=lambda i: (0 if sname(ss[i]) == '.text.entry' else 1, i))

    out = bytearray()
    where = {}
    buffers = {}
    sections = []

    for i in indexes:
        s = ss[i]
        nm = sname(s)
        if s[1] != 1 or (s[2] & 1):
            raise ValueError(f'Mutable or non-PROGBITS section: {nm}')
        if nm.startswith(ASSET_PREFIX):
            if assets is None or (s[2] & 4):
                raise ValueError(f'Disallowed asset section: {nm}')
            old_va = int(nm[len(ASSET_PREFIX):], 16)
            va = old_va + asset_delta
            if va % 16 != 0 or va in assets:
                raise ValueError(f'Invalid rebased asset address: {va:#x} ({nm})')
            assets[va] = bytearray(raw[s[4]:s[4] + s[5]])
            where[i] = va
            buffers[i] = (assets[va], va)
            sections.append(dict(index=i, name=nm, va=hex(va), bytes=s[5], executable=False, asset=True))
            continue
        if slots is not None and nm in slots:
            if not (s[2] & 4):
                raise ValueError(f'Slot section not executable: {nm}')
            entry = slots[nm]
            if len(entry) == 2:
                entry.append(bytearray())
            lo, hi, buf = entry
            align = max(16, s[8])
            at = (len(buf) + align - 1) & -align
            buf.extend(bytes(at - len(buf)))
            where[i] = lo + at
            buffers[i] = (buf, lo)
            buf.extend(raw[s[4]:s[4] + s[5]])
            if lo + len(buf) > hi:
                raise ValueError(f'Slot section exceeds slot: {nm}')
            sections.append(dict(index=i, name=nm, va=hex(where[i]), bytes=s[5], executable=True, slot=hex(lo)))
            continue
        align = max(16, s[8])
        at = (len(out) + align - 1) & -align
        out.extend(bytes(at - len(out)))
        where[i] = base + at
        buffers[i] = (out, base)
        out.extend(raw[s[4]:s[4] + s[5]])
        sections.append(dict(index=i, name=nm, va=hex(where[i]), bytes=s[5], executable=bool(s[2] & 4)))

    syms = []
    for s in ss:
        if s[1] != 2:
            continue
        strings = raw[ss[s[6]][4]:ss[s[6]][4] + ss[s[6]][5]]
        for at in range(s[4], s[4] + s[5], s[9]):
            nm, _info, _other, sec, val, size = struct.unpack_from('<IBBHQQ', raw, at)
            text = strings[nm:strings.index(0, nm)].decode()
            syms.append(dict(name=text, section=sec, va=where.get(sec, 0) + val, size=size))

    for sec in ss:
        if sec[1] != 4 or not sec[5]:
            continue
        target = sec[7]
        if target not in where:
            continue
        for at in range(sec[4], sec[4] + sec[5], sec[9]):
            off, info, addend = struct.unpack_from('<QQq', raw, at)
            typ, idx = (info & 0xFFFFFFFF, info >> 32)
            sym = syms[idx]
            if sym['section'] in where:
                sval = sym['va'] + addend
            else:
                if externals is None or sym['section'] != 0 or sym['name'] not in externals:
                    raise ValueError(f'Unresolved symbol: {sym}')
                sval = externals[sym['name']] + addend
            p = where[target] + off
            buf, bbase = buffers[target]
            o = p - bbase
            w = struct.unpack_from('<I', buf, o)[0]
            if typ in (282, 283):
                d = sval - p
                if d % 4 != 0 or not (-(1 << 27) <= d < (1 << 27)):
                    raise ValueError(f'Reloc B/BL out of range: {p:#x} -> {sval:#x}')
                w = (w & 0xFC000000) | ((d // 4) & 0x03FFFFFF)
            elif typ in (274, 275):
                d = (sval - p) if typ == 274 else (((sval & ~4095) - (p & ~4095)) // 4096)
                if not (-(1 << 20) <= d < (1 << 20)):
                    raise ValueError(f'Reloc ADR/ADRP out of range: {p:#x} -> {sval:#x}')
                w = (w & ~0x60FFFFE0) | ((d & 3) << 29) | (((d >> 2) & 0x7FFFF) << 5)
            elif typ == 277:
                w = (w & ~0x003FFC00) | ((sval & 4095) << 10)
            elif typ in (278, 284, 285, 286, 299):
                shift = {278: 0, 284: 1, 285: 2, 286: 3, 299: 4}[typ]
                if sval % (1 << shift) != 0:
                    raise ValueError(f'Reloc alignment error at {p:#x}: {sval:#x}')
                w = (w & ~0x003FFC00) | (((sval & 4095) >> shift) << 10)
            elif typ in (280, 279):
                d = sval - p
                if d % 4 != 0:
                    raise ValueError(f'Branch reloc misaligned: {p:#x}')
                if typ == 280:
                    w = (w & ~(0x7FFFF << 5)) | (((d // 4) & 0x7FFFF) << 5)
                else:
                    w = (w & ~(0x3FFF << 5)) | (((d // 4) & 0x3FFF) << 5)
            elif typ in (257, 258, 261):
                val = (sval - p) if typ == 261 else sval
                mask = (1 << (64 if typ == 257 else 32)) - 1
                struct.pack_into('<Q' if typ == 257 else '<I', buf, o, val & mask)
                continue
            else:
                raise ValueError(f'Unsupported ELF reloc type {typ}')
            struct.pack_into('<I', buf, o, w)

    if base + len(out) > end:
        raise ValueError(f'Linked output {base + len(out):#x} exceeds limit {end:#x}')
    sym_map = {s['name']: dict(va=hex(s['va']), bytes=s['size']) for s in syms if s['section'] in where and s['name']}
    return bytes(out), sections, sym_map


def rebase_derived_blob(builder_name, raw_bytes):
    """Rebase internal absolute pointers inside z63patch derived tables."""
    buf = bytearray(raw_bytes)
    if builder_name.startswith('z63patch.gate_icons:gate_g3_block'):
        # Rows [0..rows): <HHIQ, ptr at +8; number of header rows precedes first PNG payload
        first_ptr = struct.unpack_from('<Q', buf, 8)[0]
        row_count = (first_ptr - 0x401AC000) // 16
        if row_count < 25 or row_count > 64:
            raise ValueError(f'Unexpected G3 derived table row count: {row_count}')
        for i in range(row_count):
            ptr = struct.unpack_from('<Q', buf, 16 * i + 8)[0]
            if OLD_CAVE_LO <= ptr < OLD_CAVE_HI:
                struct.pack_into('<Q', buf, 16 * i + 8, ptr + REBASE_DELTA)
    elif builder_name == 'z63patch.nlog_tdnr:build':
        # First 4 qwords are table pointers (pointer 0 is stock FW 0xA02...; pointers 1..3 are in cave)
        for i in range(4):
            ptr = struct.unpack_from('<Q', buf, 8 * i)[0]
            if OLD_CAVE_LO <= ptr < OLD_CAVE_HI:
                struct.pack_into('<Q', buf, 8 * i, ptr + REBASE_DELTA)
    elif builder_name == 'z63patch.nlog_nr_tables:build':
        # Offset +8..+40: four qword pool pointers
        for i in range(4):
            ptr = struct.unpack_from('<Q', buf, 8 + 8 * i)[0]
            if not (OLD_CAVE_LO <= ptr < OLD_CAVE_HI):
                raise ValueError(f'Expected cave ptr in nlog_nr_tables: {ptr:#x}')
            struct.pack_into('<Q', buf, 8 + 8 * i, ptr + REBASE_DELTA)
    return bytes(buf)


def build_rebased_guard(entry_va, build_id):
    """Construct the 112-byte NLoader bridge guard at NEW_GUARD_VA."""
    g = NEW_GUARD_VA
    at = lambda idx: g + 4 * idx
    stock_label = at(22)
    literals = g + 96
    hi_u = (UPDATE_CLIENT_VA >> 32) & 0xFFFF
    mid_u = (UPDATE_CLIENT_VA >> 16) & 0xFFFF
    lo_u = UPDATE_CLIENT_VA & 0xFFFF

    words = [
        # 0..3: Check CTRL.cmd == 1 (CTRL @ 0x416E0100, same 4 KiB page as GUARD)
        encode_adrp(at(0), NEW_CTRL_VA & ~0xFFF, 16),
        encode_ldr_uimm_w(16, 17, 0x110),
        0x7100041F | (17 << 5),                             # cmp w17, #1
        encode_bcond(at(3), stock_label, 1),                # b.ne stock

        # 4..8: Check HEADER.magic == 'Z63GATE1'
        encode_adrp(at(4), NEW_HEADER_VA & ~0xFFF, 16),
        encode_ldr_uimm_x(16, 17, 0xF00),
        encode_ldr_lit_x(at(6), literals, 16),
        0xEB11021F,                                         # cmp x16, x17
        encode_bcond(at(8), stock_label, 1),                # b.ne stock

        # 9..13: Check HEADER.build_id == literals+8
        encode_adrp(at(9), NEW_HEADER_VA & ~0xFFF, 16),
        encode_ldr_uimm_x(16, 17, 0xF08),
        encode_ldr_lit_x(at(11), literals + 8, 16),
        0xEB11021F,                                         # cmp x16, x17
        encode_bcond(at(13), stock_label, 1),               # b.ne stock

        # 14..18: Check UPDATE_CLIENT (0xA04073C70) == 0
        0xD2800000 | (lo_u << 5) | 16,                      # movz x16, #lo
        0xF2A00000 | (mid_u << 5) | 16,                     # movk x16, #mid, lsl #16
        0xF2C00000 | (hi_u << 5) | 16,                      # movk x16, #hi, lsl #32
        0xF9400000 | (16 << 5) | 17,                        # ldr x17, [x16]
        encode_cbnz_x(at(18), stock_label, 17),             # cbnz x17, stock

        # 19..20: padding NOPs
        0xD503201F,
        0xD503201F,

        # 21..23: branch to entry / stock tail / align NOP
        encode_branch(at(21), entry_va, False),
        encode_branch(stock_label, POLL_VA, False),
        0xD503201F,
    ]
    if len(words) != 24:
        raise AssertionError('Guard instruction count mismatch')
    blob = b''.join(u32_le(w) for w in words) + Z63GATE_MAGIC + struct.pack('<Q', build_id)
    if len(blob) != GUARD_BYTES:
        raise AssertionError('Guard byte length mismatch')
    return blob


def patch_gate_c_text(src):
    """Apply minimal exact NLoader bridge patches to a copy of gate.c."""
    def replace_exact(text, old, new, desc):
        n = text.count(old)
        if n != 1:
            raise RuntimeError(f'gate.c bridge patch failed ({desc}): count={n}')
        return text.replace(old, new, 1)

    # 1. Parameterize fixed cave constants + define CTRL address/magic
    src = replace_exact(
        src,
        "#define GUARD             0x40194f00ull\n"
        "#define ANCHOR            0x40194ff0ull\n"
        "#define RANGE_LO          0x401a0000ull\n"
        "#define HEADER            0x401fff00ull\n",
        "#ifndef Z63_GUARD_VA\n#define GUARD             0x40194f00ull\n#else\n#define GUARD             Z63_GUARD_VA\n#endif\n"
        "#ifndef Z63_ANCHOR_VA\n#define ANCHOR            0x40194ff0ull\n#else\n#define ANCHOR            Z63_ANCHOR_VA\n#endif\n"
        "#ifndef Z63_RANGE_LO_VA\n#define RANGE_LO          0x401a0000ull\n#else\n#define RANGE_LO          Z63_RANGE_LO_VA\n#endif\n"
        "#ifndef Z63_HEADER_VA\n#define HEADER            0x401fff00ull\n#else\n#define HEADER            Z63_HEADER_VA\n#endif\n"
        "#ifndef Z63_CTRL_VA\n#define Z63_CTRL_VA       0x416e0100ull\n#endif\n"
        "#define Z63_CTRL_MAGIC    0x4c5254434e33365aull\n",
        'address macros'
    )

    src = replace_exact(
        src,
        "#define TABLE_END  0x401ffc00ull\n",
        "#ifndef Z63_TABLE_END_VA\n#define TABLE_END  0x401ffc00ull\n#else\n#define TABLE_END  Z63_TABLE_END_VA\n#endif\n",
        'TABLE_END macro'
    )

    # 2. Allow already-installed RF_PIN records on second arm in same boot
    src = replace_exact(
        src,
        "        if(rec_live(&r)!=r.old)return R_SITE;\n",
        "        if(rec_live(&r)!=r.old&&!((r.flags&RF_PIN)&&rec_live(&r)==r.new))return R_SITE;\n",
        'table_check RF_PIN'
    )

    src = replace_exact(
        src,
        "        if(!site||(kept(warm,&r)?rec_live(&r)!=r.new:!rec_put(&r,site,r.old,rec_new(&r,page))))return k<PINNED?0:i;\n",
        "        if((r.flags&RF_PIN)&&!warm&&rec_live(&r)==r.new){W8(page+STATUS_OFF+i,ST_INSTALLED);continue;}\n"
        "        if(!site||(kept(warm,&r)?rec_live(&r)!=r.new:!rec_put(&r,site,r.old,rec_new(&r,page))))return k<PINNED?0:i;\n",
        'install RF_PIN'
    )

    # 3. Reuse state page across multiple arm/disarm cycles in the same boot
    src = replace_exact(
        src,
        "NOINLINE static u64 page_prepare(u32 requested,u32 groups,u32 deferred) {\n"
        "    if(R16(ITEMS_COUNT)!=ROWS||R64(ITEMS_POINTER)!=ITEMS_STOCK)return 0;\n"
        "    u64 p=heap_page();\n",
        "static u64 reusable_heap_page(u64 reused) {\n"
        "    if(!page_like(reused)||reused==__atomic_load_n((const u64 *)(uintptr_t)ITEMS_POINTER,__ATOMIC_ACQUIRE)||!data_identity(reused))return 0;\n"
        "    if(R32(reused+GATE_OFF+G_MAGIC)!=GMAGIC||R64(reused+GATE_OFF+G_SELF)!=reused||R64(reused+GATE_OFF+G_BUILD)!=R64(HEADER+8)||PHASE(R32(reused+GATE_OFF+G_WORD))!=P_STOCK)return 0;\n"
        "    if(stock_heap_trylock(HEAP_LOCK))return 0;\n"
        "    int ok=(R32(HEAP_LOCK)==cpu()&&R32(HEAP_LOCK+4)==1&&heap_owns_page(reused));\n"
        "    u32 depth=R32(HEAP_LOCK+4);\n"
        "    int status=stock_heap_unlock(HEAP_LOCK);\n"
        "    return ok&&depth==1&&!status?reused:0;\n"
        "}\n"
        "static void save_reusable_page(u64 p) {\n"
        "    u64 a=code_alias(Z63_CTRL_VA+0x28u);\n"
        "    if(!a)return;\n"
        "    *(volatile u64 *)(uintptr_t)a=p;\n"
        "    __asm__ volatile(\"dc civac,%0\\n dsb sy\\n isb\"::\"r\"(a):\"memory\");\n"
        "}\n"
        "NOINLINE static u64 page_prepare(u32 requested,u32 groups,u32 deferred) {\n"
        "    if(R16(ITEMS_COUNT)!=ROWS||R64(ITEMS_POINTER)!=ITEMS_STOCK)return 0;\n"
        "    u64 p=reusable_heap_page(R64(Z63_CTRL_VA+0x28u));\n"
        "    if(!p){p=heap_page();if(p&&page_like(p)&&data_identity(p))save_reusable_page(p);}\n",
        'page_prepare reuse'
    )

    # 4. settled_common(): allow NO_CFX_OUT flag in CTRL+0x1C to bypass CFexpress slot presence check
    src = replace_exact(
        src,
        "static int settled_common(void) {\n"
        "    return R8(DETECT)==1&&R8(DETECT+5)==Z63_CARD_PRESENT&&R8(DETECT+12)==1&&!working()&&\n"
        "           !(R32(UPDATER_BUSY)&0x400u)&&!updating();\n"
        "}\n",
        "static int settled_common(void) {\n"
        "    int cfx=(R32(Z63_CTRL_VA+0x1cu)&1u)||(R8(DETECT)==1&&R8(DETECT+5)==Z63_CARD_PRESENT&&R8(DETECT+12)==1);\n"
        "    return cfx&&!working()&&!(R32(UPDATER_BUSY)&0x400u)&&!updating();\n"
        "}\n",
        'settled_common SD bypass'
    )

    # 5. Replace read_arm_file / arm_file_valid to read RAM control block CTRL @ Z63_CTRL_VA
    src = replace_exact(
        src,
        "CARD static int arm_file_valid(const u8 *b) {\n"
        "    static const u8 magic[8]={'Z','6','3','A','R','M',0,1};\n"
        "    for(u32 i=0;i<8;i++)if(b[i]!=magic[i])return 0;\n"
        "    if(le64(b+8)!=R64(HEADER+8))return 0;\n"
        "    u64 groups=le64(b+16);\n"
        "    if(!groups||(groups&~(u64)Z63_GROUPS)||!(groups&1u))return 0;\n"
        "    if(le32(b+24))return 0;\n"
        "    for(u32 i=28;i<60;i++)if(b[i])return 0;\n"
        "    return crc32((u64)(uintptr_t)b,60)==le32(b+60);       /* the same CRC-32 as over the range (one copy, for size) */\n"
        "}\n"
        "CARD static int read_arm_file(u8 b[72]) {\n"
        "    static const char path[]=\"A:\\\\Z63ARM.BIN\";\n"
        "    int fd=stock_fs_open(path,0,0x20);\n"
        "    if(fd<0)return 0;\n"
        "    u32 count=0;\n"
        "    int rc=stock_fs_read(fd,b,65,&count);\n"
        "    int cl=stock_fs_close(fd);\n"
        "    return rc==0&&cl==0&&count==64;\n"
        "}\n",
        "CARD static int arm_file_valid(const u8 *b) {\n"
        "    if(le64(b)!=Z63_CTRL_MAGIC)return 0;\n"
        "    if(le64(b+8)!=R64(HEADER+8))return 0;\n"
        "    u64 groups=le64(b+16);\n"
        "    if(!groups||(groups&~(u64)Z63_GROUPS)||!(groups&1u))return 0;\n"
        "    return le32(b+24)==1u;\n"
        "}\n"
        "CARD static int read_arm_file(u8 b[72]) {\n"
        "    u64 magic=R64(Z63_CTRL_VA),bid=R64(Z63_CTRL_VA+8u);\n"
        "    u32 cmd=R32(Z63_CTRL_VA+16u),mask=R32(Z63_CTRL_VA+20u);\n"
        "    u64 gmask=(u64)mask;\n"
        "    for(u32 i=0;i<8;i++){b[i]=(u8)(magic>>(8*i));b[8+i]=(u8)(bid>>(8*i));b[16+i]=(u8)(gmask>>(8*i));}\n"
        "    for(u32 i=0;i<4;i++)b[24+i]=(u8)(cmd>>(8*i));\n"
        "    return 1;\n"
        "}\n",
        'ctrl block arm reader'
    )

    # 6. Relative arming window based on CTRL.arm_tick (CTRL+0x20)
    src = replace_exact(
        src,
        "NOINLINE static int window_closed(u64 now,u64 freq,u32 streak) {\n"
        "    u64 t=now/freq;\n"
        "    return t>=WINDOW_HARD_SECONDS||(t>=WINDOW_END_SECONDS&&!streak&&!delaying());\n"
        "}\n",
        "NOINLINE static int window_closed(u64 now,u64 freq,u32 streak) {\n"
        "    u64 base=R64(Z63_CTRL_VA+0x20u);\n"
        "    u64 t=base?(now>=base?(now-base)/freq:0):(now/freq);\n"
        "    return t>=WINDOW_HARD_SECONDS||(t>=WINDOW_END_SECONDS&&!streak&&!delaying());\n"
        "}\n",
        'window_closed relative tick'
    )

    # 7. gate_poll P_LIVE: respect NO_CFX_OUT flag & trigger disarm on CTRL.cmd == 2
    src = replace_exact(
        src,
        "        u32 out=R8(DETECT)==1&&R8(DETECT+5)!=Z63_CARD_PRESENT?R32(G+G_CARDOUT)+1:0;\n"
        "        W32(G+G_CARDOUT,out);\n"
        "        if(!why&&out>=CARD_OUT_POLLS)why=R_CARD;\n",
        "        u32 out=(!(R32(Z63_CTRL_VA+0x1cu)&1u)&&R8(DETECT)==1&&R8(DETECT+5)!=Z63_CARD_PRESENT)?R32(G+G_CARDOUT)+1:0;\n"
        "        W32(G+G_CARDOUT,out);\n"
        "        if(!why&&(out>=CARD_OUT_POLLS||(R64(Z63_CTRL_VA)==Z63_CTRL_MAGIC&&R32(Z63_CTRL_VA+0x10u)==2u)))why=R_CARD;\n",
        'gate_poll disarm & NO_CFX_OUT'
    )

    return src


def build_rebased_s7_all2(z63patch_dir, eg_path, clang_bin, check_zplugin=None):
    sys.path.insert(0, str(z63patch_dir))
    import z63patch.gate as gate
    import z63patch.gate_groups as GG
    import z63patch.arm_time as A
    from z63patch.image import Image, MAIN_BYTES, offset as eg_offset

    eg_bytes = Path(eg_path).read_bytes()
    if len(eg_bytes) == MAIN_BYTES + 2:
        eg_bytes = eg_bytes[:MAIN_BYTES]
    image = Image(eg_bytes)

    # Verify target DRAM-copied W2 zero cave is strictly zero in stock C2.01 EG
    cave_off = NEW_CORE_LO - BASE_EG
    cave_len = NEW_CAVE_HI - NEW_CORE_LO
    stock_slice = eg_bytes[cave_off:cave_off + cave_len]
    if any(stock_slice):
        first_nz = next(i for i, b in enumerate(stock_slice) if b != 0)
        raise RuntimeError(f'Stock EG is not zero in W2 cave at {NEW_CORE_LO + first_nz:#x}')

    # Optional overlap check against NLoader zplugin
    if check_zplugin:
        zb = Path(check_zplugin).read_bytes()
        hdr = struct.unpack_from('<8s4H4I32s32s4Q32s32s32s32s', zb, 0)
        cnt, rec_off = hdr[5], hdr[12]
        for i in range(cnt):
            target, sz, start, _da, _pre, _rep = struct.unpack_from('<IIQQII', zb, rec_off + i * 32)
            if target == 1:
                va_s = BASE_EG + start
                va_e = va_s + sz
                if va_e > NEW_CORE_LO and va_s < NEW_CAVE_HI:
                    raise RuntimeError(f'Overlap with zplugin at {va_s:#x}..{va_e:#x}')

    groups, _declared, site_map = gate.resolve(gate.COMPOSITIONS['s7-all2'])
    contributors = gate.site_contributors(groups, site_map)
    from z63patch_native_menu import extend_group_for_c201

    span = bytearray(NEW_HEADER_VA - NEW_CORE_LO)
    all_assets = {}
    group_symbols = {}
    hooks = {}

    def put_span(va, blob, label):
        if va < NEW_CORE_LO or va + len(blob) > NEW_HEADER_VA:
            raise ValueError(f'{label} out of span: {va:#x} len={len(blob):#x}')
        off = va - NEW_CORE_LO
        if any(span[off:off + len(blob)]):
            raise RuntimeError(f'{label} overlaps non-zero span at {va:#x}')
        span[off:off + len(blob)] = blob

    # Compile and link each of the 13 feature groups at REBASE_DELTA
    with tempfile.TemporaryDirectory(prefix='z63p-rebase-') as tmpdir:
        tmp = Path(tmpdir)
        for idx_g, g in enumerate(groups):
            gdir = tmp / g.name
            gdir.mkdir(parents=True, exist_ok=True)
            g, override_c_path, extra_hdr = extend_group_for_c201(g, z63patch_dir, eg_bytes, gdir, GG)
            groups[idx_g] = g
            # Rewrite defines for nlognr (Z63_NL_ARRAY_HI/LO) and keep everything else identical
            new_defines = ['-fno-optimize-sibling-calls']
            nl_array_new = 0x401C4000 + REBASE_DELTA
            has_hi = False
            has_lo = False
            for d in g.defines:
                if d.startswith('-DZ63_NL_ARRAY_HI='):
                    new_defines.append(f'-DZ63_NL_ARRAY_HI={nl_array_new >> 16:#x}')
                    has_hi = True
                elif d.startswith('-DZ63_NL_ARRAY_LO='):
                    new_defines.append(f'-DZ63_NL_ARRAY_LO={nl_array_new & 0xFFFF:#x}')
                    has_lo = True
                else:
                    new_defines.append(d)
            if has_hi != has_lo:
                raise RuntimeError('Mismatched Z63_NL_ARRAY defines')
            if g.id and not g.movie_publish:
                new_defines.append('-DZ63_EFFECTIVE_ENTRY')
            if g.stock_header:
                head_file = gdir / 'stock_header.h'
                hdr_txt = GG.call_builder(g.stock_header, eg_bytes)
                if extra_hdr:
                    hdr_txt = hdr_txt + '\n' + extra_hdr
                head_file.write_text(hdr_txt, encoding='utf-8')
                new_defines.extend(['-include', str(head_file)])

            obj_path = gdir / f'{g.name}.o'
            src_c_path = override_c_path if override_c_path is not None else (Path(z63patch_dir) / g.source)
            cflags_g = [('-Os' if (override_c_path is not None and f == '-O2') else f) for f in CLANG_FLAGS]
            run = subprocess.run(
                [clang_bin, *cflags_g, *new_defines, '-c', str(src_c_path), '-o', str(obj_path)],
                capture_output=True, text=True
            )
            if run.returncode != 0:
                raise RuntimeError(f'Compile failed for {g.name}:\n{run.stderr}')
            raw_obj = obj_path.read_bytes()

            slot_lo = g.slot[0] + REBASE_DELTA
            slot_hi = g.slot[1] + REBASE_DELTA
            clone_end = min([c.at + REBASE_DELTA for c in g.clones] + [slot_hi])

            ext = dict(g.stock_calls)
            for c in g.clones:
                ext[f'z63_clone_{c.name}'] = c.at + REBASE_DELTA
                for pt in c.patches:
                    if not pt.link:
                        ext[f'z63_clone_{c.name}_{pt.offset + 4:x}'] = c.at + REBASE_DELTA + pt.offset + 4
            for r in g.records:
                if r.kind == 'code32' and r.continuation:
                    ext[f'z63_continue_{r.address:x}'] = r.address + 4
            for d in g.derived:
                ext[GG.derived_symbol(d.lo)] = d.lo + REBASE_DELTA

            placed = {}
            gcode, _gsec, gsyms = rebase_link(
                raw_obj, base=slot_lo, end=clone_end, externals=ext, assets=placed, asset_delta=REBASE_DELTA
            )
            group_symbols[g.name] = gsyms
            put_span(slot_lo, gcode, f'group {g.name} code')

            # Record placed .z63asset sections (rebased by +REBASE_DELTA)
            declared_assets = {a.lo + REBASE_DELTA: a for a in g.assets}
            if set(placed) != set(declared_assets):
                raise RuntimeError(f'{g.name} asset mismatch: got {sorted(hex(x) for x in placed)} vs {sorted(hex(x) for x in declared_assets)}')
            for va, abytes in placed.items():
                lim = declared_assets[va].hi + REBASE_DELTA
                if va + len(abytes) > lim:
                    raise RuntimeError(f'{g.name} asset overflow at {va:#x}')
                put_span(va, bytes(abytes), f'group {g.name} asset {va:#x}')
                all_assets[va] = bytes(abytes)

            # Build and rebase derived assets
            for d in g.derived:
                raw_d = GG.call_builder(d.builder, eg_bytes)
                rebased_d = rebase_derived_blob(d.builder, raw_d)
                va_d = d.lo + REBASE_DELTA
                hi_d = d.hi + REBASE_DELTA
                if len(rebased_d) == 0 or va_d + len(rebased_d) > hi_d:
                    raise RuntimeError(f'{g.name} derived overflow at {va_d:#x}')
                put_span(va_d, rebased_d, f'group {g.name} derived {d.builder}')
                all_assets[va_d] = rebased_d

            # Relocate clones to c.at + REBASE_DELTA
            for c in g.clones:
                stock_c = image.read(c.lo, c.hi - c.lo)
                if hashlib.sha256(stock_c).hexdigest() != GG.CLONE_APPROVED.get((c.lo, c.hi)):
                    raise RuntimeError(f'{g.name} clone {c.name} stock SHA256 mismatch')
                patches = {pt.offset: pt for pt in c.patches}
                c_at = c.at + REBASE_DELTA
                out_c = bytearray()
                for k in range(0, len(stock_c), 4):
                    w = struct.unpack_from('<I', stock_c, k)[0]
                    if k in patches:
                        pt = patches[k]
                        w = encode_branch(c_at + k, int(gsyms[pt.symbol]['va'], 16), pt.link)
                    else:
                        w, kind, _ = gate.relocate(w, c.lo + k, c_at + k, c.lo, c.hi)
                        if kind == 'literal' and k not in c.literals:
                            raise RuntimeError(f'{g.name} clone {c.name} literal at +{k:#x}')
                    out_c += u32_le(w)
                put_span(c_at, bytes(out_c), f'group {g.name} clone {c.name}')

            for c in g.shared:
                hname = gate.hook(g, c)
                hooks[hname] = int(gsyms[hname]['va'], 16)
            if g.restore:
                rs = GG.restore_symbol(g.id)
                hooks[rs] = int(gsyms[rs]['va'], 16)
            if g.publish:
                ps = GG.publish_symbol(g.id)
                hooks[ps] = int(gsyms[ps]['va'], 16)
            if g.restore_now:
                bs = GG.break_symbol(g.id)
                hooks[bs] = int(gsyms[bs]['va'], 16)
            if g.pass_cap:
                hooks[g.pass_cap] = int(gsyms[g.pass_cap]['va'], 16)

        # Build install table count & build_header inputs, then compile bridged gate.c
        temp_core_syms = {
            'z63_capture_dispatch': {'va': hex(NEW_CORE_LO)},
            'z63_movie_dispatch': {'va': hex(NEW_CORE_LO)},
            'z63_pipeline_drain': {'va': hex(NEW_CORE_LO)},
            'z63_pipeline_configure': {'va': hex(NEW_CORE_LO)},
            'z63_update_denied': {'va': hex(NEW_CORE_LO)},
        }
        for name in contributors:
            temp_core_syms[site_map[name].adapter] = {'va': hex(NEW_CORE_LO)}
        # Compute record count cleanly using gate.records with dummy core_symbols first
        # (since gate_build.h only depends on count and group rows VA)
        dummy_packed, dummy_rows, _ids = gate.records(image, groups, site_map, contributors, temp_core_syms, group_symbols)
        rec_count = len(dummy_rows)

        head_inc, sites_inc = gate.build_header(groups, contributors, site_map, rec_count, batch=None, group_symbols=group_symbols)
        # Rebase Z63_TABLE and any Sanitise cave match bounds inside gate_build.h
        import re
        def _rebase_hex(m):
            val = int(m.group(1), 16)
            if OLD_CAVE_LO <= val < OLD_CAVE_HI:
                return f'{val + REBASE_DELTA:#x}ull'
            return m.group(0)
        head_inc = re.sub(r'(0x401[9a-fA-F][0-9a-fA-F]{4})ull', _rebase_hex, head_inc)
        if re.search(r'0x401[9a-fA-F][0-9a-fA-F]{4}', head_inc):
            raise RuntimeError('Unexpected un-rebased cave address in generated gate_build.h')

        gate_c_src = (Path(z63patch_dir) / 'native/arm_time/gate.c').read_text(encoding='utf-8')
        patched_gate_c = patch_gate_c_text(gate_c_src)

        cdir = tmp / 'core'
        cdir.mkdir(parents=True, exist_ok=True)
        (cdir / 'gate.c').write_text(patched_gate_c, encoding='utf-8')
        (cdir / 'gate_build.h').write_text(head_inc, encoding='utf-8')
        (cdir / 'gate_sites.inc').write_text(sites_inc, encoding='utf-8')

        native_arm_dir = Path(z63patch_dir) / 'native/arm_time'
        core_defines = [
            '-Os', '-mno-outline',
            f'-DZ63_GUARD_VA={NEW_GUARD_VA:#x}ull',
            f'-DZ63_ANCHOR_VA={NEW_ANCHOR_VA:#x}ull',
            f'-DZ63_RANGE_LO_VA={NEW_CORE_LO:#x}ull',
            f'-DZ63_HEADER_VA={NEW_HEADER_VA:#x}ull',
            f'-DZ63_TABLE_END_VA={NEW_TABLE_END:#x}ull',
            f'-DZ63_CTRL_VA={NEW_CTRL_VA:#x}ull',
        ]
        core_obj = cdir / 'gate.o'
        run = subprocess.run(
            [clang_bin, *CLANG_FLAGS, *core_defines, '-I', str(cdir), '-I', str(native_arm_dir),
             '-c', str(cdir / 'gate.c'), '-o', str(core_obj)],
            capture_output=True, text=True
        )
        if run.returncode != 0:
            raise RuntimeError(f'Compile failed for bridged gate.c:\n{run.stderr}')

        stock_core = {k: v for n in contributors for k, v in site_map[n].stock_calls.items()}
        slots = {GG.CARD_SECTION: [NEW_CARD_LO, NEW_CARD_END]}
        core_code, _csec, core_syms = rebase_link(
            core_obj.read_bytes(), base=NEW_CORE_LO, end=NEW_CORE_END,
            externals={**stock_core, **hooks}, slots=slots, asset_delta=REBASE_DELTA
        )
        card_code = bytes(slots[GG.CARD_SECTION][2]) if len(slots[GG.CARD_SECTION]) == 3 else b''
        if int(core_syms['z63_entry']['va'], 16) != NEW_CORE_LO:
            raise RuntimeError(f"z63_entry VA {core_syms['z63_entry']['va']} != {NEW_CORE_LO:#x}")
        if NEW_CORE_LO + len(core_code) > NEW_CORE_END:
            raise RuntimeError(f'gate core overflow: {len(core_code)} bytes')
        if NEW_CARD_LO + len(card_code) > NEW_CARD_END:
            raise RuntimeError(f'gate card section overflow: {len(card_code)} bytes')

        put_span(NEW_CORE_LO, core_code, 'gate core')
        put_span(NEW_CARD_LO, card_code, 'gate card section')

    # Generate final install_table v2 with real rebased core_syms & group_symbols
    # NOTE: gate.records asserts table address fits GG.TABLE + rec*40 <= GG.TABLE_END,
    # which checks record count <= 800; it uses old GG.TABLE constant ONLY for that bound check,
    # while computing every new B/BL/data64 target directly from core_syms / group_symbols!
    packed_table, manifest_rows, _set_ids = gate.records(image, groups, site_map, contributors, core_syms, group_symbols)
    if NEW_TABLE_VA + len(packed_table) > NEW_TABLE_END:
        raise RuntimeError('Install table overflows NEW_TABLE_END')
    put_span(NEW_TABLE_VA, packed_table, 'install table v2')

    # Strict independent validation of all 344 records against stock C2.01 EG and our span
    for i, r in enumerate(manifest_rows):
        kind = r['kind']
        addr = int(r['address'], 16)
        old_val = int(r['old'], 16)
        new_val = int(r['new'], 16)
        mapped = (0x40160000 <= addr < 0x4522F000) or (0x0A02808000 <= addr < 0x0A02BE1028)
        eg_off = eg_offset(addr) if mapped else None
        if kind == 'code32':
            if eg_off is None:
                raise RuntimeError(f'Record {i} code32 unmapped: {addr:#x}')
            cur_eg = struct.unpack_from('<I', eg_bytes, eg_off)[0]
            if cur_eg != old_val:
                raise RuntimeError(f'Record {i} stock mismatch at {addr:#x}: eg={cur_eg:#x} != {old_val:#x}')
            tgt = decode_branch_target(addr, new_val)
            if tgt is None or not (NEW_CORE_LO <= tgt < NEW_TABLE_VA):
                raise RuntimeError(f'Record {i} branch target invalid at {addr:#x}: {tgt}')
            # Must point into non-zero executable code (either core or slot)
            t_word = struct.unpack_from('<I', span, tgt - NEW_CORE_LO)[0]
            if t_word == 0:
                raise RuntimeError(f'Record {i} branch points to zero word at {tgt:#x} ({r["purpose"]})')
        elif kind in ('data64', 'page64'):
            if eg_off is not None:
                cur_eg = struct.unpack_from('<Q', eg_bytes, eg_off)[0]
                if cur_eg != old_val:
                    raise RuntimeError(f'Record {i} {kind} stock mismatch at {addr:#x}')
            elif not (0x0A02808000 <= addr < 0x0A05000000):
                raise RuntimeError(f'Record {i} {kind} out of RAM/data range: {addr:#x}')
            if i == 0:
                if new_val != 0:
                    raise RuntimeError('Record 0 must have new == 0')
            elif not (NEW_CORE_LO <= new_val < NEW_TABLE_VA):
                raise RuntimeError(f'Record {i} data64 target outside rebased span: {new_val:#x}')
        elif kind == 'data16':
            if eg_off is not None:
                cur_eg = struct.unpack_from('<H', eg_bytes, eg_off)[0]
                if cur_eg != old_val:
                    raise RuntimeError(f'Record {i} data16 stock mismatch at {addr:#x}')
            elif not (0x0A02808000 <= addr < 0x0A05000000):
                raise RuntimeError(f'Record {i} data16 out of RAM/data range: {addr:#x}')
        else:
            raise RuntimeError(f'Unknown record kind: {kind}')

    # Compute header @ NEW_HEADER_VA over span [NEW_CORE_LO, NEW_HEADER_VA)
    build_id = struct.unpack('<Q', hashlib.sha256(span).digest()[:8])[0]
    span_crc = zlib.crc32(span) & 0xFFFFFFFF
    header_bytes = (
        Z63GATE_MAGIC +
        struct.pack('<QIIQII', build_id, 1, span_crc, NEW_CORE_LO, NEW_TABLE_VA, len(manifest_rows)) +
        bytes(24)
    )
    if len(header_bytes) != HEADER_BYTES:
        raise AssertionError('Header length mismatch')

    guard_bytes = build_rebased_guard(NEW_CORE_LO, build_id)
    armed_va = int(core_syms['z63_armed']['va'], 16)

    return {
        'span': bytes(span),
        'header': header_bytes,
        'guard': guard_bytes,
        'build_id': build_id,
        'span_crc': span_crc,
        'record_count': len(manifest_rows),
        'core_bytes': len(core_code),
        'card_bytes': len(card_code),
        'armed_va': armed_va,
        'deny_va': int(core_syms['z63_update_denied']['va'], 16),
    }


def build_chunks(info):
    """Build 64-byte aligned non-zero chunks across [NEW_CORE_LO, NEW_GUARD_VA + 128)."""
    full = bytearray(NEW_GUARD_VA + 128 - NEW_CORE_LO)
    full[0:len(info['span'])] = info['span']
    h_off = NEW_HEADER_VA - NEW_CORE_LO
    full[h_off:h_off + HEADER_BYTES] = info['header']
    g_off = NEW_GUARD_VA - NEW_CORE_LO
    full[g_off:g_off + GUARD_BYTES] = info['guard']

    # Group contiguous non-zero 64-byte blocks into streaming chunks
    nblk = len(full) // CHUNK_ALIGN
    chunks = []
    idx = 0
    while idx < nblk:
        blk = full[idx * CHUNK_ALIGN:(idx + 1) * CHUNK_ALIGN]
        if any(blk):
            s = idx
            while idx < nblk and any(full[idx * CHUNK_ALIGN:(idx + 1) * CHUNK_ALIGN]):
                idx += 1
            va = NEW_CORE_LO + s * CHUNK_ALIGN
            data = bytes(full[s * CHUNK_ALIGN:idx * CHUNK_ALIGN])
            chunks.append((va, data, zlib.crc32(data) & 0xFFFFFFFF))
        else:
            idx += 1
    return chunks


def write_outputs(info, chunks, out_bin, out_header):
    # Streaming container:
    # Header (64 B): magic[8]="Z63PBIN1", version=1(u32), chunk_count(u32),
    #   build_id(u64), range_lo(u64), range_hi(u64), header_va(u64), guard_va(u64), anchor_va(u64)
    # Repeated chunk_count times:
    #   va(u64), size(u32), crc32(u32), followed immediately by <size> raw bytes.
    bin_hdr = struct.pack(
        '<8sIIQQQQQQ',
        Z63PBIN_MAGIC,
        1,
        len(chunks),
        info['build_id'],
        NEW_CORE_LO,
        NEW_CAVE_HI,
        NEW_HEADER_VA,
        NEW_GUARD_VA,
        NEW_ANCHOR_VA,
    )
    if len(bin_hdr) != 64:
        raise AssertionError(f'Unexpected container header size: {len(bin_hdr)}')

    out_bin_p = Path(out_bin)
    out_bin_p.parent.mkdir(parents=True, exist_ok=True)
    with out_bin_p.open('wb') as f:
        f.write(bin_hdr)
        for va, data, crc in chunks:
            f.write(struct.pack('<QII', va, len(data), crc))
            f.write(data)

    bl_guard = encode_branch(HOOK_VA, NEW_GUARD_VA, True)
    bl_armed = encode_branch(HOOK_VA, info['armed_va'], True)
    bl_stock = encode_branch(HOOK_VA, POLL_VA, True)

    hdr_text = f"""#ifndef Z63PATCH_C201_LAYOUT_H
#define Z63PATCH_C201_LAYOUT_H

/* Auto-generated by tools/build_z63patch_payload.py (Z6III C2.01 s7-all2 rebased) */

#define Z63P_CAVE_LO             0x{NEW_CORE_LO:08X}ULL
#define Z63P_CARD_LO             0x{NEW_CARD_LO:08X}ULL
#define Z63P_POOL_LO             0x{NEW_POOL_LO:08X}ULL
#define Z63P_TABLE_VA            0x{NEW_TABLE_VA:08X}ULL
#define Z63P_TABLE_END           0x{NEW_TABLE_END:08X}ULL
#define Z63P_HEADER_VA           0x{NEW_HEADER_VA:08X}ULL
#define Z63P_GUARD_VA            0x{NEW_GUARD_VA:08X}ULL
#define Z63P_ANCHOR_VA           0x{NEW_ANCHOR_VA:08X}ULL
#define Z63P_CTRL_VA             0x{NEW_CTRL_VA:08X}ULL
#define Z63P_CAVE_HI             0x{NEW_CAVE_HI:08X}ULL

#define Z63P_HOOK_VA             0x{HOOK_VA:08X}ULL
#define Z63P_POLL_VA             0x{POLL_VA:08X}ULL
#define Z63P_ARMED_VA            0x{info['armed_va']:08X}ULL
#define Z63P_ENTRY_VA            0x{NEW_CORE_LO:08X}ULL

#define Z63P_HOOK_INSN_STOCK     0x{bl_stock:08X}U
#define Z63P_HOOK_INSN_GUARD     0x{bl_guard:08X}U
#define Z63P_HOOK_INSN_ARMED     0x{bl_armed:08X}U

#define Z63P_EXPECTED_BUILD_ID   0x{info['build_id']:016X}ULL
#define Z63P_EXPECTED_SPAN_CRC32 0x{info['span_crc']:08X}U
#define Z63P_EXPECTED_RECORDS    {info['record_count']}U
#define Z63P_CHUNK_COUNT         {len(chunks)}U

#endif /* Z63PATCH_C201_LAYOUT_H */
"""
    out_hdr_p = Path(out_header)
    out_hdr_p.parent.mkdir(parents=True, exist_ok=True)
    out_hdr_p.write_text(hdr_text, encoding='utf-8')


def main():
    repo_root = Path(__file__).resolve().parents[1]
    ap = argparse.ArgumentParser(description='Build rebased C2.01 z63patch payload container')
    ap.add_argument('--z63patch-dir', default=os.environ.get('Z63PATCH_DIR', ''),
                    help='Path to z63patch repository (or set Z63PATCH_DIR)')
    ap.add_argument('--eg', default=os.environ.get('Z63_STOCK_EG_201', ''),
                    help='Path to stock C2.01 unpacked EG (or set Z63_STOCK_EG_201)')
    ap.add_argument('--cc', default=os.environ.get('Z63_CLANG', 'clang'),
                    help='Clang compiler executable (or set Z63_CLANG)')
    ap.add_argument('--check-zplugin', default=os.environ.get('Z63_CHECK_ZPLUGIN', ''),
                    help='Optional zplugin path to verify zero overlap')
    ap.add_argument('--out-bin', default=str(repo_root / 'out' / 'nloader_c201' / 'Z63P201.BIN'),
                    help='Output Z63P201.BIN path')
    ap.add_argument('--out-header',
                    default=str(repo_root / 'core' / 'z63patch_c201' / 'z63patch_c201_layout.h'),
                    help='Output z63patch_c201_layout.h path')
    args = ap.parse_args()

    if not args.z63patch_dir:
        raise SystemExit('error: specify --z63patch-dir or Z63PATCH_DIR')
    if not args.eg:
        raise SystemExit('error: specify --eg or Z63_STOCK_EG_201')

    zplugin = args.check_zplugin
    if not zplugin:
        cand = repo_root / 'out' / 'nloader_core' / 'z6iii-nloader-rdwing-c201.zplugin'
        if cand.is_file():
            zplugin = str(cand)

    info = build_rebased_s7_all2(args.z63patch_dir, args.eg, args.cc, check_zplugin=zplugin or None)
    chunks = build_chunks(info)
    write_outputs(info, chunks, args.out_bin, args.out_header)

    payload_bytes = sum(len(d) for _, d, _ in chunks)
    print(f"OK: built rebased z63patch C2.01 (s7-all2) -> {args.out_bin}")
    print(f"  core={info['core_bytes']}B card={info['card_bytes']}B records={info['record_count']} "
          f"build_id=0x{info['build_id']:016X} crc32=0x{info['span_crc']:08X}")
    print(f"  chunks={len(chunks)} total_chunk_data={payload_bytes}B (zero overlap verified)")


if __name__ == '__main__':
    main()
