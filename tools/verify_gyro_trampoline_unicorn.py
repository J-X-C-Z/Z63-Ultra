#!/usr/bin/env python3
"""
Unicorn AArch64 verifier for Z63-Ultra gyro/DCF trampolines running directly
inside Nikon Z6III C2.01 firmware (eg2010_0201i0.bi).

Compiles the real adapters/nloader/nlr_gyro_bg.c trampoline emitters, generates
the exact AArch64 cave blobs for Z63_VA_EVR_MSG10_OK (0x41025464) and
Z63_VA_DCF_DIR_WRAP (0x408BCE90), patches them into unpacked C2.01 EG in Unicorn,
and executes real firmware code paths:
  Test A: 0x4102533C with OSCOM msg10 ready -> callback fires once with exact
          oscom/mode/evr_obj args and populated +0x1210..+0x121A s16 samples.
  Test B: 0x4102533C with OSCOM msg10 not ready -> callback fires 0 times
          (verifies no stale/duplicate samples on failure path).
  Test C: 0x408BCE90 (DCF_DIR_WRAP) -> appends "\\DSC_0042.~OV", updates len,
          and fires DCF callback with full path + type_idx=10.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from unicorn import UC_ARCH_ARM64, UC_HOOK_CODE, UC_MODE_ARM, UC_PROT_ALL, Uc
from unicorn.arm64_const import (
    UC_ARM64_REG_CPACR_EL1,
    UC_ARM64_REG_LR,
    UC_ARM64_REG_SP,
    UC_ARM64_REG_W0,
    UC_ARM64_REG_W1,
    UC_ARM64_REG_W2,
    UC_ARM64_REG_X0,
    UC_ARM64_REG_X1,
    UC_ARM64_REG_X2,
    UC_ARM64_REG_X3,
    UC_ARM64_REG_X19,
    UC_ARM64_REG_X20,
    UC_ARM64_REG_X21,
    UC_ARM64_REG_X29,
)

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_EG_PATH = Path(
    r"C:\Users\Jxcz2\orca\workspaces\Z-Firmware-Analysis\解密\work\nloader_exec\eg_201\eg2010_0201i0.bi"
)
DEFAULT_CLANG = Path(r"C:\msys64\mingw64\bin\clang.exe")
DEFAULT_NLOADER_SDK = REPO_ROOT.parent / "NLoader" / "sdk"

EG_XIP_BASE = 0x40160000
DATA_VA = 0x0A02808000
DATA_MAP_SIZE = 0x02000000  # covers 0x0A02808000..0x0A04808000 (0x0A0407Dxxx etc.)

STACK_BASE = 0x30000000
STACK_SIZE = 0x00100000
SCRATCH_VA = 0x31000000
SENTINEL_PC = 0x50000000
CB_EVR_VA = 0x51000000
CB_DCF_VA = 0x51001000

VA_EVR_MSG10 = 0x4102533C
VA_EVR_MSG10_OK = 0x41025464
VA_EVR_MSG10_CAVE = 0x416F5000
VA_DCF_DIR_WRAP = 0x408BCE90
VA_DCF_NAME_CAVE = 0x416F5200

STUB_MSG7_POLL = 0x41061468
STUB_ERR_LOG = 0x40F28668
STUB_CHAN_READY = 0x40E9BCB0
STUB_MSG10_RECV = 0x40E9BD10
STUB_POST_EVR = 0x4102EBD8
STUB_DCF_BASE = 0x408BC474

EMIT_HELPER_C = r"""
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "nlr_gyro_bg.h"
#include "nlr_z63p_bridge.h"
#include "z63_fw_addrs.h"

void z63p_nl_init_io(const struct nlr_api *api, z63p_io_t *io) {
    (void)api;
    if (io) memset(io, 0, sizeof(*io));
}

typedef struct dump_ctx {
    uint32_t evr_entry;
    uint32_t evr_ok;
    uint32_t dcf_entry;
    uint8_t  evr_cave[0x100];
    uint8_t  dcf_cave[0x100];
} dump_ctx_t;

static uint32_t rd32(void *ctx, uint64_t addr) {
    const dump_ctx_t *d = (const dump_ctx_t *)ctx;
    if (addr == Z63_VA_EVR_MSG10) return d->evr_entry;
    if (addr == Z63_VA_EVR_MSG10_OK) return d->evr_ok;
    if (addr == Z63_VA_DCF_DIR_WRAP) return d->dcf_entry;
    if (addr >= Z63_VA_EVR_MSG10_CAVE && addr + 4 <= Z63_VA_EVR_MSG10_CAVE + 0x100) {
        const uint8_t *p = d->evr_cave + (addr - Z63_VA_EVR_MSG10_CAVE);
        return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
    }
    if (addr >= Z63_VA_DCF_NAME_CAVE && addr + 4 <= Z63_VA_DCF_NAME_CAVE + 0x100) {
        const uint8_t *p = d->dcf_cave + (addr - Z63_VA_DCF_NAME_CAVE);
        return (uint32_t)p[0] | ((uint32_t)p[1]<<8) | ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24);
    }
    return 0xFFFFFFFFu;
}

static int32_t p32(void *ctx, uint64_t addr, uint32_t insn) {
    dump_ctx_t *d = (dump_ctx_t *)ctx;
    if (addr == Z63_VA_EVR_MSG10_OK) { d->evr_ok = insn; return 0; }
    if (addr == Z63_VA_DCF_DIR_WRAP) { d->dcf_entry = insn; return 0; }
    return -1;
}

static int32_t pblk(void *ctx, uint64_t addr, const void *bytes, uint32_t len) {
    dump_ctx_t *d = (dump_ctx_t *)ctx;
    if (addr == Z63_VA_EVR_MSG10_CAVE && len == 0x100) {
        memcpy(d->evr_cave, bytes, len);
        return 0;
    }
    if (addr == Z63_VA_DCF_NAME_CAVE && len == 0x100) {
        memcpy(d->dcf_cave, bytes, len);
        return 0;
    }
    return -1;
}

int main(int argc, char **argv) {
    dump_ctx_t d;
    z63_mem_io_t io;
    memset(&d, 0, sizeof(d));
    d.evr_entry = 0xF81C0FFEu;
    d.evr_ok    = 0x14000009u;
    d.dcf_entry = 0xA9BF4FFEu;
    memset(&io, 0, sizeof(io));
    io.ctx = &d;
    io.read32 = rd32;
    io.patch32 = p32;
    io.patch_block = pblk;
    if (argc < 2) return 2;
    if (z63p_evr_trampoline_install(&io, (z63_evr_cb_t)(uintptr_t)0x51000000ULL) != 0) return 3;
    if (z63p_dcf_trampoline_install(&io, (z63_dcf_cb_t)(uintptr_t)0x51001000ULL) != 0) return 4;
    FILE *fp = fopen(argv[1], "wb");
    if (!fp) return 5;
    fwrite(&d.evr_ok, 4, 1, fp);
    fwrite(&d.dcf_entry, 4, 1, fp);
    fwrite(d.evr_cave, 1, 0x100, fp);
    fwrite(d.dcf_cave, 1, 0x100, fp);
    fclose(fp);
    return 0;
}
"""


def build_trampoline_blobs(clang: Path, sdk_dir: Path) -> tuple[int, int, bytes, bytes]:
    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        c_path = tmp / "emit_helper.c"
        exe_path = tmp / "emit_helper.exe"
        bin_path = tmp / "blobs.bin"
        c_path.write_text(EMIT_HELPER_C, encoding="utf-8")
        cmd = [
            str(clang),
            "-Wall", "-Wextra", "-Werror", "-O2",
            "-I", str(REPO_ROOT / "include"),
            "-I", str(REPO_ROOT / "core" / "gyro_gcsv"),
            "-I", str(REPO_ROOT / "core" / "z63patch_c201"),
            "-I", str(REPO_ROOT / "adapters" / "nloader"),
            "-I", str(sdk_dir),
            str(c_path),
            str(REPO_ROOT / "adapters" / "nloader" / "nlr_gyro_bg.c"),
            str(REPO_ROOT / "core" / "gyro_gcsv" / "gcsv.c"),
            "-o", str(exe_path),
        ]
        subprocess.run(cmd, check=True)
        subprocess.run([str(exe_path), str(bin_path)], check=True)
        blob = bin_path.read_bytes()
        evr_ok_word, dcf_entry_word = struct.unpack_from("<II", blob, 0)
        evr_cave = blob[8 : 8 + 0x100]
        dcf_cave = blob[8 + 0x100 : 8 + 0x200]
        return evr_ok_word, dcf_entry_word, evr_cave, dcf_cave


def make_uc(eg_bytes: bytes, evr_ok_word: int, dcf_entry_word: int, evr_cave: bytes, dcf_cave: bytes) -> Uc:
    uc = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpacr = uc.reg_read(UC_ARM64_REG_CPACR_EL1)
    uc.reg_write(UC_ARM64_REG_CPACR_EL1, cpacr | (3 << 20))

    xip_map_sz = (len(eg_bytes) + 0xFFF) & ~0xFFF
    uc.mem_map(EG_XIP_BASE, xip_map_sz, UC_PROT_ALL)
    uc.mem_write(EG_XIP_BASE, eg_bytes)
    uc.mem_map(DATA_VA, DATA_MAP_SIZE, UC_PROT_ALL)
    uc.mem_map(STACK_BASE, STACK_SIZE, UC_PROT_ALL)
    uc.mem_map(SCRATCH_VA, 0x10000, UC_PROT_ALL)
    uc.mem_map(SENTINEL_PC, 0x1000, UC_PROT_ALL)
    uc.mem_map(CB_EVR_VA, 0x2000, UC_PROT_ALL)

    # Verify stock sites before patching
    assert struct.unpack("<I", uc.mem_read(VA_EVR_MSG10_OK, 4))[0] == 0x14000009
    assert struct.unpack("<I", uc.mem_read(VA_DCF_DIR_WRAP, 4))[0] == 0xA9BF4FFE
    assert all(b == 0 for b in uc.mem_read(VA_EVR_MSG10_CAVE, 0x100))
    assert all(b == 0 for b in uc.mem_read(VA_DCF_NAME_CAVE, 0x100))

    # Install emitted caves and branch patches
    uc.mem_write(VA_EVR_MSG10_CAVE, evr_cave)
    uc.mem_write(VA_EVR_MSG10_OK, struct.pack("<I", evr_ok_word))
    uc.mem_write(VA_DCF_NAME_CAVE, dcf_cave)
    uc.mem_write(VA_DCF_DIR_WRAP, struct.pack("<I", dcf_entry_word))
    return uc


def run_tests(eg_path: Path, clang: Path, sdk_dir: Path) -> None:
    eg_bytes = eg_path.read_bytes()
    evr_ok_word, dcf_entry_word, evr_cave, dcf_cave = build_trampoline_blobs(clang, sdk_dir)
    uc = make_uc(eg_bytes, evr_ok_word, dcf_entry_word, evr_cave, dcf_cave)

    state = {
        "msg10_ready": 1,
        "evr_calls": [],
        "dcf_calls": [],
    }

    # Use explicit RET instruction in stubs where needed, and intercept before execution
    RET_INSN = struct.pack("<I", 0xD65F03C0)
    for stub in (STUB_MSG7_POLL, STUB_ERR_LOG, STUB_CHAN_READY, STUB_MSG10_RECV, STUB_POST_EVR, STUB_DCF_BASE, CB_EVR_VA, CB_DCF_VA):
        uc.mem_write(stub, RET_INSN)

    def hook_fn(uc_inst: Uc, address: int, _size: int, _user) -> None:
        if address == STUB_MSG7_POLL:
            buf = uc_inst.reg_read(UC_ARM64_REG_X3)
            uc_inst.mem_write(buf, struct.pack("<IIIIII", 0x11, 0x22, 0, 0, 0, 0))
            uc_inst.reg_write(UC_ARM64_REG_W0, 1)
        elif address == STUB_CHAN_READY:
            uc_inst.reg_write(UC_ARM64_REG_W0, 1)
        elif address == STUB_MSG10_RECV:
            if state["msg10_ready"]:
                buf = uc_inst.reg_read(UC_ARM64_REG_X3)
                # Offsets read by 0x41025424..0x41025460 inside buffer x23 (0x0a0298c638):
                # +0x04 -> +0x1216 (v3=89), +0x08 -> +0x11F4, +0x0C -> +0x1210 (v0=-321),
                # +0x14 -> +0x1218 (v4=-12), +0x18 -> +0x1200 (param32=0x12345678),
                # +0x1C -> +0x1212 (v1=1234), +0x20 -> +0x121A (v5=345), +0x24 -> +0x1214 (v2=-567)
                raw = bytearray(0x30)
                struct.pack_into("<h", raw, 0x04, 89)
                struct.pack_into("<I", raw, 0x08, 0xCAFEBABE)
                struct.pack_into("<h", raw, 0x0C, -321)
                struct.pack_into("<h", raw, 0x14, -12)
                struct.pack_into("<I", raw, 0x18, 0x12345678)
                struct.pack_into("<h", raw, 0x1C, 1234)
                struct.pack_into("<h", raw, 0x20, 345)
                struct.pack_into("<h", raw, 0x24, -567)
                uc_inst.mem_write(buf, bytes(raw))
                uc_inst.reg_write(UC_ARM64_REG_W0, 1)
            else:
                uc_inst.reg_write(UC_ARM64_REG_W0, 0)
        elif address == CB_EVR_VA:
            oscom = uc_inst.reg_read(UC_ARM64_REG_X0)
            mode = uc_inst.reg_read(UC_ARM64_REG_W1)
            evr_obj = uc_inst.reg_read(UC_ARM64_REG_X2)
            v = struct.unpack("<6h", uc_inst.mem_read(evr_obj + 0x1210, 12))
            p32 = struct.unpack("<I", uc_inst.mem_read(evr_obj + 0x1200, 4))[0]
            flags = tuple(uc_inst.mem_read(evr_obj + 0x11D8, 2))
            state["evr_calls"].append((oscom, mode, evr_obj, v, p32, flags))
        elif address == STUB_DCF_BASE:
            out_ptr = uc_inst.reg_read(UC_ARM64_REG_X2)
            uc_inst.mem_write(out_ptr, b"DSC_0042.~OV\x00")
            uc_inst.reg_write(UC_ARM64_REG_X0, out_ptr)
        elif address == CB_DCF_VA:
            name_ptr = uc_inst.reg_read(UC_ARM64_REG_X0)
            type_idx = uc_inst.reg_read(UC_ARM64_REG_W1)
            raw_s = bytes(uc_inst.mem_read(name_ptr, 48)).split(b"\x00", 1)[0].decode("ascii")
            state["dcf_calls"].append((raw_s, type_idx))

    for stub in (STUB_MSG7_POLL, STUB_CHAN_READY, STUB_MSG10_RECV, CB_EVR_VA, STUB_DCF_BASE, CB_DCF_VA):
        uc.hook_add(UC_HOOK_CODE, hook_fn, begin=stub, end=stub)

    evr_obj_va = SCRATCH_VA + 0x2000
    oscom_va = SCRATCH_VA + 0x1000
    sp_init = STACK_BASE + STACK_SIZE - 0x1000

    # Test A: OSCOM msg10 ready -> callback fires once with intact callee-saved regs & exact samples
    uc.mem_write(evr_obj_va, b"\x00" * 0x2000)
    uc.reg_write(UC_ARM64_REG_SP, sp_init)
    uc.reg_write(UC_ARM64_REG_LR, SENTINEL_PC)
    uc.reg_write(UC_ARM64_REG_X0, oscom_va)
    uc.reg_write(UC_ARM64_REG_W1, 3)
    uc.reg_write(UC_ARM64_REG_X2, evr_obj_va)
    uc.reg_write(UC_ARM64_REG_X19, 0x1111111111111111)
    uc.reg_write(UC_ARM64_REG_X20, 0x2222222222222222)
    uc.reg_write(UC_ARM64_REG_X21, 0x3333333333333333)
    uc.reg_write(UC_ARM64_REG_X29, 0x4444444444444444)
    state["msg10_ready"] = 1
    uc.emu_start(VA_EVR_MSG10, SENTINEL_PC, count=50000)
    assert uc.reg_read(UC_ARM64_REG_SP) == sp_init
    assert uc.reg_read(UC_ARM64_REG_X19) == 0x1111111111111111
    assert uc.reg_read(UC_ARM64_REG_X20) == 0x2222222222222222
    assert uc.reg_read(UC_ARM64_REG_X21) == 0x3333333333333333
    assert uc.reg_read(UC_ARM64_REG_X29) == 0x4444444444444444
    assert len(state["evr_calls"]) == 1
    got = state["evr_calls"][0]
    assert got == (oscom_va, 3, evr_obj_va, (-321, 1234, -567, 89, -12, 345), 0x12345678, (0x11, 0x22)), f"unexpected: {got}"

    # Test B: OSCOM msg10 not ready -> callback MUST NOT fire (no duplicate/stale push)
    state["evr_calls"].clear()
    state["msg10_ready"] = 0
    uc.reg_write(UC_ARM64_REG_SP, sp_init)
    uc.reg_write(UC_ARM64_REG_LR, SENTINEL_PC)
    uc.reg_write(UC_ARM64_REG_X0, oscom_va)
    uc.reg_write(UC_ARM64_REG_W1, 3)
    uc.reg_write(UC_ARM64_REG_X2, evr_obj_va)
    uc.emu_start(VA_EVR_MSG10, SENTINEL_PC, count=50000)
    assert uc.reg_read(UC_ARM64_REG_SP) == sp_init
    assert len(state["evr_calls"]) == 0

    # Test C: DCF_DIR_WRAP (0x408BCE90) -> full path captured & return value preserved
    path_obj_va = SCRATCH_VA + 0x5000
    prefix_va = SCRATCH_VA + 0x6000
    dir_prefix = b"A:\\DCIM\\100NCZ63"
    uc.mem_write(path_obj_va, dir_prefix + b"\x00" * 0x20)
    uc.mem_write(path_obj_va + 0x20, struct.pack("<I", len(dir_prefix)))
    uc.mem_write(prefix_va, b"DSC_\x00")
    uc.reg_write(UC_ARM64_REG_SP, sp_init)
    uc.reg_write(UC_ARM64_REG_LR, SENTINEL_PC)
    uc.reg_write(UC_ARM64_REG_X0, path_obj_va)
    uc.reg_write(UC_ARM64_REG_X1, prefix_va)
    uc.reg_write(UC_ARM64_REG_W2, 10)  # ~OV
    uc.emu_start(VA_DCF_DIR_WRAP, SENTINEL_PC, count=50000)
    assert uc.reg_read(UC_ARM64_REG_SP) == sp_init
    assert uc.reg_read(UC_ARM64_REG_X0) == path_obj_va
    assert state["dcf_calls"] == [("A:\\DCIM\\100NCZ63\\DSC_0042.~OV", 10)], f"unexpected dcf: {state['dcf_calls']}"

    print("verify_gyro_trampoline_unicorn: PASS (Test A EVR_MSG10_OK, Test B err-skip, Test C DCF_DIR_WRAP)")


def main() -> None:
    p = argparse.ArgumentParser()
    p.add_argument("--eg", type=Path, default=DEFAULT_EG_PATH)
    p.add_argument("--clang", type=Path, default=DEFAULT_CLANG)
    p.add_argument("--nloader-sdk", type=Path, default=DEFAULT_NLOADER_SDK)
    args = p.parse_args()
    run_tests(args.eg, args.clang, args.nloader_sdk)


if __name__ == "__main__":
    main()
