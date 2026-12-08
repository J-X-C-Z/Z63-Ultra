#!/usr/bin/env python3
"""
Unicorn AArch64 verifier for ZH_CN.HIF running Nikon Z6III C2.01's real
HIF engine and font-table / font-cache routines directly from eg2010_0201i0.bi.

Runs:
  Test A: Direct HIF engine bootstrap (0x408cfdb4, 0x408d1f08, 0x408d004c,
          0x408d0f30, 0x408d34c4, 0x408d30f8, 0x408d34f4) on ZH_CN.HIF.
  Test B: Runtime font-table swap + cache test via 0x402f6814, 0x40339dbc,
          0x40339df4, and 0x402f6b54 (stock -> custom -> hit -> restore -> hit).
"""

from __future__ import annotations

import argparse
from pathlib import Path
import struct
from typing import Dict, List, Tuple

from unicorn import UC_ARCH_ARM64, UC_HOOK_CODE, UC_MODE_ARM, UC_PROT_ALL, Uc
from unicorn.arm64_const import (
    UC_ARM64_REG_CPACR_EL1,
    UC_ARM64_REG_LR,
    UC_ARM64_REG_SP,
    UC_ARM64_REG_X0,
    UC_ARM64_REG_X1,
    UC_ARM64_REG_X2,
    UC_ARM64_REG_X3,
    UC_ARM64_REG_X4,
)

DEFAULT_HIF_PATH = Path(__file__).resolve().parents[1] / "out" / "fonts" / "ZH_CN.HIF"

EG_XIP_BASE = 0x40160000
DATA_FILE_OFF = 0x05095000
DATA_FILE_LEN = 0x003D9028
DATA_VA = 0x0A02808000
DATA_MAP_SIZE = 0x01000000  # covers .data and .bss through 0x0A03808000

HEAP_BASE = 0x20000000
HEAP_SIZE = 0x04000000  # 64 MiB
STACK_BASE = 0x30000000
STACK_SIZE = 0x00100000
SENTINEL_PC = 0x50000000

# C2.01 addresses
FN_FONT_GET_PTR = 0x40339DBC
FN_FONT_GET_SIZE = 0x40339DF4
FN_FONT_CACHE_GET = 0x402F6B54
FN_FONT_BOOTSTRAP = 0x402F6814
FN_ALLOC_MALLOC = 0x402F6250
FN_ALLOC_FREE = 0x402F6254
FN_ALLOC_REALLOC = 0x402F6258
FN_ALLOC_TBL_GET = 0x402F6228
FN_PARAM_TBL_GET = 0x402F623C
FN_HIF_LIB_INIT = 0x408CFDB4
FN_HIF_MOD_REQ = 0x408D1F08
FN_HIF_LIB_CFG = 0x408D004C
FN_HIF_MOD_CURVE = 0x408D6048
FN_HIF_MOD_2 = 0x408D5260
FN_HIF_MOD_3 = 0x408DC4D8
FN_HIF_LOAD_FACE = 0x408D0F30
FN_HIF_CMAP = 0x408D34C4
FN_HIF_METRICS = 0x408D30F8
FN_HIF_OUTLINE = 0x408D34F4
FN_OPENVG_INIT = 0x40250798
FN_OPENVG_FINI = 0x40250804

VA_FONT_PTRS_SLOT = 0x0A0305F958
VA_FONT_SIZES_SLOT = 0x0A0305F960
VA_FONT_CACHE_BASE = 0x0A02FC0D80
STOCK_FONT_PTRS_RO = 0x42E99C88
STOCK_FONT_SIZES_RO = 0x42E99D48


class C201HifHarness:
    """Unicorn harness hosting Nikon C2.01 code, .data/.bss, heap, and HIF hooks."""

    def __init__(self, eg_bytes: bytes, hif_bytes: bytes) -> None:
        self.uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
        # Enable FP/SIMD for NEON instructions in hif_glyf (movi/ushl/sshll)
        cpacr = self.uc.reg_read(UC_ARM64_REG_CPACR_EL1)
        self.uc.reg_write(UC_ARM64_REG_CPACR_EL1, cpacr | (3 << 20))

        xip_map_sz = (len(eg_bytes) + 0xFFF) & ~0xFFF
        self.uc.mem_map(EG_XIP_BASE, xip_map_sz, UC_PROT_ALL)
        self.uc.mem_write(EG_XIP_BASE, eg_bytes)

        self.uc.mem_map(DATA_VA, DATA_MAP_SIZE, UC_PROT_ALL)
        self.uc.mem_write(
            DATA_VA, eg_bytes[DATA_FILE_OFF : DATA_FILE_OFF + DATA_FILE_LEN]
        )

        self.uc.mem_map(HEAP_BASE, HEAP_SIZE, UC_PROT_ALL)
        self.uc.mem_map(STACK_BASE, STACK_SIZE, UC_PROT_ALL)
        self.uc.mem_map(SENTINEL_PC, 0x1000, UC_PROT_ALL)

        self.alloc_ptr = HEAP_BASE
        self.alloc_sizes: Dict[int, int] = {}

        # Copy ZH_CN.HIF and stock table clones into heap RAM
        self.hif_va = self._bump_alloc(len(hif_bytes) + 64)
        self.uc.mem_write(self.hif_va, hif_bytes)
        self.hif_size = len(hif_bytes)

        self.ram_ptrs_va = self._bump_alloc(24 * 8)
        self.ram_sizes_va = self._bump_alloc(24 * 4)
        self.uc.mem_write(
            self.ram_ptrs_va,
            eg_bytes[
                STOCK_FONT_PTRS_RO - EG_XIP_BASE : STOCK_FONT_PTRS_RO - EG_XIP_BASE + 24 * 8
            ],
        )
        self.uc.mem_write(
            self.ram_sizes_va,
            eg_bytes[
                STOCK_FONT_SIZES_RO - EG_XIP_BASE : STOCK_FONT_SIZES_RO - EG_XIP_BASE + 24 * 4
            ],
        )

        # Overwrite allocator entry instructions with RET so UC_HOOK_CODE returns
        # directly to LR cleanly, and stub uninitialized OpenVG context calls.
        ret_insn = struct.pack("<I", 0xD65F03C0)
        for fn_addr in (FN_ALLOC_MALLOC, FN_ALLOC_FREE, FN_ALLOC_REALLOC):
            self.uc.mem_write(fn_addr, ret_insn)
        self.uc.mem_write(
            FN_OPENVG_INIT, struct.pack("<II", 0xD2800020, 0xD65F03C0)  # mov x0, #1; ret
        )
        self.uc.mem_write(
            FN_OPENVG_FINI, struct.pack("<II", 0xD2800000, 0xD65F03C0)  # mov x0, #0; ret
        )

        # Install allocator hooks (0x402f6250 malloc, 0x402f6254 free, 0x402f6258 realloc)
        self.uc.hook_add(
            UC_HOOK_CODE, self._on_malloc, begin=FN_ALLOC_MALLOC, end=FN_ALLOC_MALLOC
        )
        self.uc.hook_add(
            UC_HOOK_CODE, self._on_free, begin=FN_ALLOC_FREE, end=FN_ALLOC_FREE
        )
        self.uc.hook_add(
            UC_HOOK_CODE, self._on_realloc, begin=FN_ALLOC_REALLOC, end=FN_ALLOC_REALLOC
        )

    def _bump_alloc(self, size: int) -> int:
        size = max(16, (size + 15) & ~15)
        ptr = self.alloc_ptr
        if ptr + size > HEAP_BASE + HEAP_SIZE:
            raise MemoryError("Unicorn heap exhausted")
        self.alloc_ptr += size
        self.alloc_sizes[ptr] = size
        self.uc.mem_write(ptr, b"\x00" * min(size, 64))
        return ptr

    def _ret_from_hook(self, ret_val: int) -> None:
        self.uc.reg_write(UC_ARM64_REG_X0, ret_val)

    def _on_malloc(self, uc: Uc, address: int, size: int, user_data: object) -> None:
        sz = uc.reg_read(UC_ARM64_REG_X0)
        ptr = self._bump_alloc(sz)
        self._ret_from_hook(ptr)

    def _on_free(self, uc: Uc, address: int, size: int, user_data: object) -> None:
        self._ret_from_hook(0)

    def _on_realloc(self, uc: Uc, address: int, size: int, user_data: object) -> None:
        old_ptr = uc.reg_read(UC_ARM64_REG_X0)
        new_sz = uc.reg_read(UC_ARM64_REG_X1)
        new_ptr = self._bump_alloc(new_sz)
        if old_ptr != 0:
            old_sz = self.alloc_sizes.get(old_ptr, 0)
            copy_sz = min(old_sz, new_sz)
            if copy_sz > 0:
                uc.mem_write(new_ptr, bytes(uc.mem_read(old_ptr, copy_sz)))
        self._ret_from_hook(new_ptr)

    def call(
        self, fn_addr: int, args: Tuple[int, ...] = (), max_insns: int = 500000
    ) -> int:
        regs = (
            UC_ARM64_REG_X0,
            UC_ARM64_REG_X1,
            UC_ARM64_REG_X2,
            UC_ARM64_REG_X3,
            UC_ARM64_REG_X4,
        )
        for reg, val in zip(regs, args):
            self.uc.reg_write(reg, val)
        self.uc.reg_write(UC_ARM64_REG_SP, STACK_BASE + STACK_SIZE - 0x400)
        self.uc.reg_write(UC_ARM64_REG_LR, SENTINEL_PC)
        self.uc.emu_start(fn_addr, SENTINEL_PC, count=max_insns)
        return self.uc.reg_read(UC_ARM64_REG_X0)

    def init_ram_tables_to_stock(self) -> None:
        self.uc.mem_write(VA_FONT_PTRS_SLOT, struct.pack("<Q", self.ram_ptrs_va))
        self.uc.mem_write(VA_FONT_SIZES_SLOT, struct.pack("<Q", self.ram_sizes_va))

    def read_face_outline(self, face_va: int) -> Tuple[int, int, List[Tuple[int, int]], List[int], List[int]]:
        outline_va = struct.unpack("<Q", self.uc.mem_read(face_va + 0x30, 8))[0]
        if outline_va == 0:
            return 0, 0, [], [], []
        nc, np_cnt = struct.unpack("<HH", self.uc.mem_read(outline_va, 4))
        pts_ptr, on_ptr, end_ptr = struct.unpack(
            "<QQQ", self.uc.mem_read(outline_va + 8, 24)
        )
        pts = []
        if np_cnt > 0 and pts_ptr != 0:
            raw = self.uc.mem_read(pts_ptr, np_cnt * 8)
            for i in range(np_cnt):
                pts.append(struct.unpack_from("<ii", raw, i * 8))
        on = list(self.uc.mem_read(on_ptr, np_cnt)) if (np_cnt > 0 and on_ptr != 0) else []
        ends = (
            list(struct.unpack(f"<{nc}H", self.uc.mem_read(end_ptr, nc * 2)))
            if (nc > 0 and end_ptr != 0)
            else []
        )
        return nc, np_cnt, pts, on, ends


def render_ascii_glyph(
    pts: List[Tuple[int, int]],
    on: List[int],
    ends: List[int],
    width: int = 24,
    height: int = 24,
) -> List[str]:
    """Rasterize quadratic HIF outline onto an ASCII 24x24 preview via scanline even-odd."""
    if not pts or not ends:
        return ["." * width for _ in range(height)]

    xs = [p[0] for p in pts]
    ys = [p[1] for p in pts]
    min_x, max_x = min(xs), max(xs)
    min_y, max_y = min(ys), max(ys)
    span_x = max(1, max_x - min_x)
    span_y = max(1, max_y - min_y)

    # Expand contours into piecewise line segments (flatten quadratics into 8 subsegments)
    edges: List[Tuple[float, float, float, float]] = []
    start = 0
    for end in ends:
        c_pts = pts[start : end + 1]
        c_on = on[start : end + 1]
        start = end + 1
        if len(c_pts) < 2:
            continue

        # Normalize TTF contour with implied midpoints
        expanded: List[Tuple[Tuple[float, float], int]] = []
        n = len(c_pts)
        for i in range(n):
            p0 = c_pts[i]
            o0 = c_on[i] & 1
            p1 = c_pts[(i + 1) % n]
            o1 = c_on[(i + 1) % n] & 1
            expanded.append(((float(p0[0]), float(p0[1])), o0))
            if o0 == 0 and o1 == 0:
                expanded.append((((p0[0] + p1[0]) * 0.5, (p0[1] + p1[1]) * 0.5), 1))

        # Ensure first point is on-curve
        first_on = next((idx for idx, (_, o) in enumerate(expanded) if o == 1), 0)
        expanded = expanded[first_on:] + expanded[:first_on]
        m = len(expanded)
        i = 0
        while i < m:
            p0, _ = expanded[i]
            p1, o1 = expanded[(i + 1) % m]
            if o1 == 1:
                edges.append((p0[0], p0[1], p1[0], p1[1]))
                i += 1
            else:
                p2, _ = expanded[(i + 2) % m]
                prev = p0
                for step in range(1, 9):
                    t = step / 8.0
                    u = 1.0 - t
                    qx = u * u * p0[0] + 2 * u * t * p1[0] + t * t * p2[0]
                    qy = u * u * p0[1] + 2 * u * t * p1[1] + t * t * p2[1]
                    edges.append((prev[0], prev[1], qx, qy))
                    prev = (qx, qy)
                i += 2

    grid: List[str] = []
    # HIF coordinates are Y-up: row 0 = top (max_y)
    pad = 0.08
    for row in range(height):
        fy = max_y - ((row + 0.5) / height) * (span_y * (1 + 2 * pad)) + span_y * pad
        xs_cross: List[float] = []
        for x0, y0, x1, y1 in edges:
            if (y0 <= fy < y1) or (y1 <= fy < y0):
                t = (fy - y0) / (y1 - y0)
                xs_cross.append(x0 + t * (x1 - x0))
        xs_cross.sort()
        line = []
        for col in range(width):
            fx = min_x + ((col + 0.5) / width) * (span_x * (1 + 2 * pad)) - span_x * pad
            inside = 0
            for xc in xs_cross:
                if xc < fx:
                    inside ^= 1
                else:
                    break
            line.append("#" if inside else ".")
        grid.append("".join(line))
    return grid


def run_test_a(harness: C201HifHarness) -> None:
    print("=== Test A: Direct C2.01 HIF Engine Verification ===")
    alloc_tbl = harness.call(FN_ALLOC_TBL_GET)
    param_tbl = harness.call(FN_PARAM_TBL_GET)
    lib = harness.call(FN_HIF_LIB_INIT, (alloc_tbl, param_tbl))
    assert lib != 0, "0x408cfdb4 failed to return lib handle"

    for getter in (FN_HIF_MOD_REQ, FN_HIF_MOD_CURVE, FN_HIF_MOD_2, FN_HIF_MOD_3):
        mod = harness.call(getter)
        rc = harness.call(FN_HIF_LIB_CFG, (lib, mod))
        assert rc == 0, f"0x408d004c failed for module {getter:#x}: rc={rc}"

    face = harness.call(FN_HIF_LOAD_FACE, (lib, 0, harness.hif_va, harness.hif_size))
    assert face != 0, "0x408d0f30 returned NULL face for ZH_CN.HIF"
    print(f"Loaded ZH_CN.HIF face handle = {face:#x} (lib={lib:#x})")

    scratch_va = harness._bump_alloc(64)
    out_dx_va = scratch_va + 0x20
    out_dy_va = scratch_va + 0x28

    checks = [
        ("ASCII", list("ABC019 !")),
        ("Missing7", list("陀螺仪抖档厂银")),
        ("UISample", list("功能菜单帧噪锐眸")),
        ("PUA", ["\ue78d", "\ue78e", "\ue796"]),
        ("MissingChar", ["龘"]),
    ]
    previews: Dict[str, List[str]] = {}
    preview_chars = set("陀银A\ue78d")

    for group, chars in checks:
        for ch in chars:
            cp = ord(ch)
            rc_cm = harness.call(FN_HIF_CMAP, (face, cp, scratch_va))
            assert rc_cm == 0, f"0x408d34c4 failed for U+{cp:04X}: rc={rc_cm}"
            gid = struct.unpack("<I", harness.uc.mem_read(scratch_va, 4))[0]
            if group == "MissingChar":
                assert gid == 0, f"Expected gid==0 for missing U+{cp:04X}, got {gid}"
            else:
                assert gid > 0, f"Expected gid>0 for U+{cp:04X}, got {gid}"

            rc_m = harness.call(FN_HIF_METRICS, (face, gid, scratch_va + 4))
            assert rc_m == 0, f"0x408d30f8 failed for gid={gid}"
            metrics = struct.unpack("<6i", harness.uc.mem_read(scratch_va + 4, 24))

            rc_o = harness.call(FN_HIF_OUTLINE, (face, gid, out_dx_va, out_dy_va))
            assert rc_o == 0, f"0x408d34f4 failed for gid={gid} U+{cp:04X}"
            nc, np_cnt, pts, on, ends = harness.read_face_outline(face)
            if ch != " ":
                assert nc >= 1 and np_cnt >= 3, f"Empty outline for U+{cp:04X}"
            print(
                f"  [{group:11s}] U+{cp:04X} ({ch if cp < 0xE000 else 'PUA'}): "
                f"gid={gid:4d} nc={nc:2d} pts={np_cnt:3d} metrics={metrics}"
            )
            if ch in preview_chars:
                previews[ch] = render_ascii_glyph(pts, on, ends, 24, 24)

    for ch in ("陀", "银", "A", "\ue78d"):
        print(f"--- 24x24 Outline Preview: {ch if ord(ch) < 0xE000 else f'U+{ord(ch):04X}'} ---")
        for row in previews[ch]:
            print("  " + row)


def run_test_b(harness: C201HifHarness) -> None:
    print("=== Test B: Runtime Font-Table Swap & Cache Test ===")
    init_arg_va = harness._bump_alloc(0x20)
    ok_boot = harness.call(FN_FONT_BOOTSTRAP, (init_arg_va,))
    assert ok_boot == 1, f"0x402f6814 failed: {ok_boot}"

    harness.init_ram_tables_to_stock()
    lib_handle = struct.unpack("<Q", harness.uc.mem_read(0x0A02FC0D68, 8))[0]
    req_va = harness._bump_alloc(0xE0)
    gid_va = harness._bump_alloc(8)

    def make_lookup_and_cache(fid: int) -> Tuple[int, int, int, int]:
        ptr = harness.call(FN_FONT_GET_PTR, (fid,))
        sz = harness.call(FN_FONT_GET_SIZE, (fid,)) & 0xFFFFFFFF
        harness.uc.mem_write(req_va, b"\x00" * 0xE0)
        harness.uc.mem_write(req_va + 0x00, struct.pack("<Q", ptr))
        harness.uc.mem_write(req_va + 0x08, struct.pack("<I", sz))
        harness.uc.mem_write(req_va + 0x19, bytes([fid]))
        harness.uc.mem_write(req_va + 0xB8, struct.pack("<Q", lib_handle))
        ok = harness.call(FN_FONT_CACHE_GET, (req_va,))
        assert ok == 1, f"0x402f6b54 failed for fid={fid} ptr={ptr:#x} sz={sz}"
        cache_idx = struct.unpack("<I", harness.uc.mem_read(req_va + 0xC8, 4))[0]
        cache_cnt = struct.unpack("<I", harness.uc.mem_read(VA_FONT_CACHE_BASE, 4))[0]
        face = struct.unpack(
            "<Q",
            harness.uc.mem_read(VA_FONT_CACHE_BASE + 0x10 + cache_idx * 0x28, 8),
        )[0]
        return ptr, sz, cache_cnt, face

    # 1. Stock fid=0x02 lookup
    p_stock, s_stock, cnt1, face_stock = make_lookup_and_cache(2)
    harness.call(FN_HIF_CMAP, (face_stock, ord("陀"), gid_va))
    gid_stock_tuo = struct.unpack("<I", harness.uc.mem_read(gid_va, 4))[0]
    print(
        f"  1) Stock fid=2: ptr={p_stock:#x} sz={s_stock} cache_cnt={cnt1} "
        f"face={face_stock:#x} cmap('陀')={gid_stock_tuo}"
    )
    assert gid_stock_tuo == 0, "Stock fid=2 should lack '陀'!"

    # 2. Swap table slot[2] to ZH_CN.HIF (in exact publish order: size then ptr)
    harness.uc.mem_write(harness.ram_sizes_va + 2 * 4, struct.pack("<I", harness.hif_size))
    harness.uc.mem_write(harness.ram_ptrs_va + 2 * 8, struct.pack("<Q", harness.hif_va))

    p_custom, s_custom, cnt2, face_custom = make_lookup_and_cache(2)
    harness.call(FN_HIF_CMAP, (face_custom, ord("陀"), gid_va))
    gid_custom_tuo = struct.unpack("<I", harness.uc.mem_read(gid_va, 4))[0]
    print(
        f"  2) Swapped fid=2: ptr={p_custom:#x} sz={s_custom} cache_cnt={cnt2} "
        f"face={face_custom:#x} cmap('陀')={gid_custom_tuo}"
    )
    assert p_custom == harness.hif_va and s_custom == harness.hif_size
    assert cnt2 == cnt1 + 1 and gid_custom_tuo > 0

    # 3. Call again while active -> cache hit (no count increment)
    _, _, cnt3, face_hit = make_lookup_and_cache(2)
    assert cnt3 == cnt2 and face_hit == face_custom
    print(f"  3) Repeat fid=2 hit: cache_cnt={cnt3} (unchanged), face={face_hit:#x}")

    # 4. Restore stock slot[2] -> re-hits cached stock entry!
    stock_p = struct.unpack(
        "<Q",
        harness.uc._orig_eg_ptrs[16:24] if hasattr(harness.uc, "_orig_eg_ptrs") else struct.pack("<Q", p_stock),
    )[0]
    harness.uc.mem_write(harness.ram_sizes_va + 2 * 4, struct.pack("<I", s_stock))
    harness.uc.mem_write(harness.ram_ptrs_va + 2 * 8, struct.pack("<Q", stock_p))
    p_rest, s_rest, cnt4, face_rest = make_lookup_and_cache(2)
    assert p_rest == p_stock and s_rest == s_stock
    assert cnt4 == cnt3 and face_rest == face_stock
    harness.call(FN_HIF_CMAP, (face_rest, ord("陀"), gid_va))
    gid_rest_tuo = struct.unpack("<I", harness.uc.mem_read(gid_va, 4))[0]
    assert gid_rest_tuo == 0
    print(
        f"  4) Restored stock fid=2: cache_cnt={cnt4} (unchanged), "
        f"face={face_rest:#x}, cmap('陀')={gid_rest_tuo}"
    )


def main() -> int:
    ap = argparse.ArgumentParser(description="Verify ZH_CN.HIF in Unicorn AArch64")
    ap.add_argument("--eg", type=Path, required=True)
    ap.add_argument("--hif", type=Path, default=DEFAULT_HIF_PATH)
    args = ap.parse_args()

    eg_bytes = args.eg.read_bytes()
    hif_bytes = args.hif.read_bytes()
    run_test_a(C201HifHarness(eg_bytes, hif_bytes))
    run_test_b(C201HifHarness(eg_bytes, hif_bytes))
    print("ALL UNICORN VERIFICATION CHECKS PASSED!")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
