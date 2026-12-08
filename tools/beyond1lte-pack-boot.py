#!/usr/bin/env python3
"""Inspect or repack a Samsung beyond1lte (Galaxy S10 SM-G973F) boot image.

Host-side only: never opens a block device and never flashes the phone.
Keep the stock boot image and every output off Git.

  info  STOCK                         print the header (v0/v1/v2) and kernel Image header
  pack  STOCK IMAGE OUT [--append P] [--partition-size N]
        replace the kernel with IMAGE (probe or XNU loader from shim/beyond1lte),
        optionally append the SWEETXNU payload to IMAGE (the loader finds it at
        its _image_end), keep ramdisk, second, recovery DTBO and DTB as they are.

The S10's DTB lives in its own "dtb" partition, so unlike the S7 there is
normally no DT section here. Samsung's signature is dropped and the
SEANDROIDENFORCE marker kept: this needs an OEM-unlocked bootloader with
vbmeta verification disabled (as for TWRP or Magisk on this phone).
"""
import argparse
import hashlib
from pathlib import Path
import struct
import sys

ARM64_MAGIC = b"ARMd"
BOOT_PARTITION = 57671680       # SM-G973F "boot", 55 MiB


def parse(boot):
    if boot[:8] != b"ANDROID!":
        raise SystemExit("not an Android boot image")
    (kernel_size, kernel_addr, ramdisk_size, ramdisk_addr, second_size,
     second_addr, tags_addr, page, word10, os_version) = struct.unpack_from("<10I", boot, 8)
    if page not in (2048, 4096):
        raise SystemExit(f"unexpected page size {page}")
    # Word 10 is header_version for v1+, Samsung's dt_size on old v0 images (S7).
    version, dt_size = (word10, 0) if word10 in (1, 2) else (0, word10)
    align = lambda size: (size + page - 1) // page * page
    h = {"version": version, "page": page, "kernel_addr": kernel_addr, "ramdisk_addr": ramdisk_addr,
         "second_addr": second_addr, "tags_addr": tags_addr, "os_version": os_version, "align": align,
         "name": boot[48:64].split(b"\0")[0].decode(errors="replace"),
         "cmdline": boot[64:576].split(b"\0")[0].decode(errors="replace")}
    recovery_dtbo_size = dtb_size = 0
    if version >= 1:
        recovery_dtbo_size, _rdo_offset, header_size = struct.unpack_from("<IQI", boot, 1632)
        h["header_size"] = header_size
    if version >= 2:
        dtb_size, h["dtb_addr"] = struct.unpack_from("<IQ", boot, 1648)
    off = page
    sections = []
    for name, size in (("kernel", kernel_size), ("ramdisk", ramdisk_size), ("second", second_size),
                       ("recovery_dtbo", recovery_dtbo_size), ("dtb", dtb_size), ("dt", dt_size)):
        if off + size > len(boot):
            raise SystemExit(f"image is truncated in {name}")
        h[name] = boot[off:off + size]
        sections.append(name)
        off += align(size)
    h["tail"] = boot[off:]
    return h


def image_header(kernel):
    if len(kernel) < 64 or kernel[56:60] != ARM64_MAGIC:
        return None
    return struct.unpack_from("<3Q", kernel, 8)


def cmd_info(args):
    boot = args.stock.read_bytes()
    b = parse(boot)
    print(f"bytes={len(boot)} sha256={hashlib.sha256(boot).hexdigest()}")
    print(f"header v{b['version']} page={b['page']} name={b['name']!r} os_version={b['os_version']:#x}")
    for name in ("kernel", "ramdisk", "second", "recovery_dtbo", "dtb", "dt"):
        print(f"{name}={len(b[name])}")
    print(f"kernel_addr={b['kernel_addr']:#x} ramdisk_addr={b['ramdisk_addr']:#x} tags={b['tags_addr']:#x}")
    print(f"cmdline={b['cmdline']!r}")
    print(f"tail={len(b['tail'])} bytes, starts {b['tail'][:16]!r}")
    hdr = image_header(b["kernel"])
    if hdr:
        print("arm64 Image: text_offset={:#x} image_size={:#x} flags={:#x}".format(*hdr))
    else:
        print(f"kernel is not a raw arm64 Image (starts {b['kernel'][:4].hex()})")


def cmd_pack(args):
    if args.output.exists():
        raise SystemExit("output exists; choose a new private path")
    stock = args.stock.read_bytes()
    b = parse(stock)
    image = bytearray(args.image.read_bytes())
    if image[56:60] != ARM64_MAGIC:
        raise SystemExit("IMAGE lacks the arm64 Image header")
    if args.append:
        payload = args.append.read_bytes()
        if payload[:8] != b"SWEETXNU":
            raise SystemExit("--append payload is not a SWEETXNU container")
        image.extend(b"\0" * (-len(image) % 4096))
        image.extend(payload)
    stock_hdr = image_header(b["kernel"])
    text_offset, _, flags = stock_hdr if stock_hdr else struct.unpack_from("<3Q", image, 8)
    if not stock_hdr:
        print("note: stock kernel is not a raw Image; keeping IMAGE's text_offset/flags", file=sys.stderr)
    # image_size covers the loaded file plus 64 KiB of zeroed headroom.
    struct.pack_into("<3Q", image, 8, text_offset, (len(image) + 0x10000 + 0xfff) & ~0xfff, flags)

    page, align, version = b["page"], b["align"], b["version"]
    parts = [bytes(image), b["ramdisk"], b["second"]]
    if version >= 1:
        parts.append(b["recovery_dtbo"])
    if version >= 2:
        parts.append(b["dtb"])
    if version == 0 and b["dt"]:
        parts.append(b["dt"])
    header = bytearray(stock[:page])
    struct.pack_into("<I", header, 8, len(image))
    digest = hashlib.sha1()
    for part in parts:
        digest.update(part)
        digest.update(struct.pack("<I", len(part)))
    header[576:596] = digest.digest()
    header[596:608] = b"\0" * 12
    if version >= 1 and b["recovery_dtbo"]:
        # recovery_dtbo_offset: where the section starts in this image.
        rdo = page + sum(align(len(p)) for p in parts[:3])
        struct.pack_into("<Q", header, 1636, rdo)
    out = bytearray(header)
    for part in parts:
        out.extend(part)
        out.extend(b"\0" * (align(len(part)) - len(part)))
    out.extend(b"SEANDROIDENFORCE")
    limit = args.partition_size or BOOT_PARTITION
    if len(out) > limit:
        raise SystemExit(f"candidate {len(out)} exceeds the boot partition {limit}")
    args.output.write_bytes(out)
    print("candidate only; no device write")
    print(f"stock_sha256={hashlib.sha256(stock).hexdigest()}")
    print(f"candidate_sha256={hashlib.sha256(out).hexdigest()}")
    print(f"bytes={len(out)} (partition {limit}) header v{version} kernel={len(image)}")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    info = sub.add_parser("info")
    info.add_argument("stock", type=Path)
    pack = sub.add_parser("pack")
    pack.add_argument("stock", type=Path)
    pack.add_argument("image", type=Path)
    pack.add_argument("output", type=Path)
    pack.add_argument("--append", type=Path, help="SWEETXNU payload appended to IMAGE (kernel slot)")
    pack.add_argument("--partition-size", type=int,
                      help=f"boot partition bytes (blockdev --getsize64; default {BOOT_PARTITION})")
    args = ap.parse_args()
    {"info": cmd_info, "pack": cmd_pack}[args.cmd](args)


if __name__ == "__main__":
    main()
