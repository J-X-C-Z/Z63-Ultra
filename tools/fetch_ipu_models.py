#!/usr/bin/env python3
"""
Download and verify Tier-1 EXPEED 7 IPU optimized subject-detection models
(PCNNP 700/740/744 V2 & V3/750/754) from YCX81/expeed7-models.
"""

from __future__ import annotations

import argparse
import hashlib
from pathlib import Path
import struct
import urllib.request
import zlib

RAW_BASE = "https://raw.githubusercontent.com/YCX81/expeed7-models/main/"
DEFAULT_OUT = Path(__file__).resolve().parents[1] / "out" / "models"

MODELS = (
    {
        "name": "PCNNP700.BIN",
        "rel": "optimized_models/ipu/PCNNP700.BIN",
        "bytes": 1301036,
        "sha256": "f5b0800857bbe9aacd9e4ae0ff8da704c2f79c941d11779a7a06bc94450df556",
        "plen": 0x13D9EC,
        "hoff": 0xF0,
        "model_ver": 700,
        "pcrc": 0x6C6F51CD,
    },
    {
        "name": "PCNNP740.BIN",
        "rel": "optimized_models/ipu/PCNNP740.BIN",
        "bytes": 1165700,
        "sha256": "7601c2aa6877a81c729c79a21ca12973ab5905f1f440818b9fd9cb29e3d15d1b",
        "plen": 0x11C944,
        "hoff": 0xB0,
        "model_ver": 740,
        "pcrc": 0xEE2F6617,
    },
    {
        "name": "PCNNP744_V2.BIN",
        "rel": "optimized_models/ipu/PCNNP744_V2.BIN",
        "bytes": 1543790,
        "sha256": "608ef3d22fa15d9b7522d21735b3a87d3e41c13ae103de785b6c32a41c6b2196",
        "plen": 0x178E2E,
        "hoff": 0xB0,
        "model_ver": 2,
        "pcrc": 0x4BAEC45A,
    },
    {
        "name": "PCNNP744_V3.BIN",
        "rel": "optimized_models/ipu/PCNNP744_V3.BIN",
        "bytes": 1543790,
        "sha256": "76ac843ec014c259cb7078922aa7890ba89bbc3367da5d83ed853858c3ed2543",
        "plen": 0x178E2E,
        "hoff": 0xB0,
        "model_ver": 3,
        "pcrc": 0x1EDAC0E6,
    },
    {
        "name": "PCNNP750.BIN",
        "rel": "optimized_models/ipu/PCNNP750.BIN",
        "bytes": 1130174,
        "sha256": "943f6f89c3da241546383c5d0e1eefa3d5a7907597cddf041e5b227d3152992d",
        "plen": 0x113E7E,
        "hoff": 0xB0,
        "model_ver": 750,
        "pcrc": 0x0EAAFA29,
    },
    {
        "name": "PCNNP754.BIN",
        "rel": "optimized_models/ipu/PCNNP754.BIN",
        "bytes": 1540614,
        "sha256": "ebfdf5c2a568799c7ecc74f3bfd0fadc8c0f325c96d1368c0e90c8034b332682",
        "plen": 0x1781C6,
        "hoff": 0xB0,
        "model_ver": 754,
        "pcrc": 0xDC47CABD,
    },
)


def verify_model_bytes(data: bytes, spec: dict) -> None:
    if len(data) != spec["bytes"]:
        raise ValueError(f"{spec['name']}: length {len(data)} != {spec['bytes']}")
    sha = hashlib.sha256(data).hexdigest()
    if sha != spec["sha256"]:
        raise ValueError(f"{spec['name']}: sha256 {sha} != {spec['sha256']}")
    magic, ver, _, _, plen, pcrc, _, hoff, mver = struct.unpack_from("<9I", data, 0)
    hcrc = struct.unpack_from("<I", data, 0x3C)[0]
    if magic != 0x314D385A or ver != 1:
        raise ValueError(f"{spec['name']}: bad Z8M1 header")
    if (zlib.crc32(data[:0x3C]) & 0xFFFFFFFF) != hcrc:
        raise ValueError(f"{spec['name']}: header CRC32 mismatch")
    if plen != spec["plen"] or hoff != spec["hoff"] or mver != spec["model_ver"]:
        raise ValueError(f"{spec['name']}: metadata mismatch")
    if (zlib.crc32(data[0x40:]) & 0xFFFFFFFF) != pcrc or pcrc != spec["pcrc"]:
        raise ValueError(f"{spec['name']}: payload CRC32 mismatch")


def main() -> int:
    ap = argparse.ArgumentParser(description="Fetch and verify EXPEED 7 IPU optimized models")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    args = ap.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    for spec in MODELS:
        dst = args.out / spec["name"]
        if dst.is_file():
            try:
                verify_model_bytes(dst.read_bytes(), spec)
                print(f"[SKIP] {spec['name']} ({spec['bytes']} B, sha256 ok)")
                continue
            except Exception:
                pass
        url = RAW_BASE + spec["rel"]
        print(f"[GET ] {url}")
        data = urllib.request.urlopen(url, timeout=60).read()
        verify_model_bytes(data, spec)
        dst.write_bytes(data)
        print(f"[OK  ] {spec['name']} ({len(data)} B, crc32={spec['pcrc']:#010x})")
    print(f"All 6 IPU models verified in {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
