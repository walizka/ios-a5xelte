#!/bin/sh
# Build the beyond1lte (Galaxy S10, Exynos 9820) S-Boot Images:
# out/probe.Image (stage-0 handoff probe) and out/xnu_boot.Image (XNU loader).
# No packaging or flashing. Uses an aarch64 GCC when CROSS is set
# (CROSS=aarch64-linux-gnu- sh build.sh), otherwise clang + ld.lld.
set -eu
cd "$(dirname "$0")"
mkdir -p out
COMMON="-c -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -nostdlib -fno-asynchronous-unwind-tables -fno-jump-tables -mgeneral-regs-only -mstrict-align -Wall -Wextra -Werror"
if [ -n "${CROSS:-}" ]; then
    CC="${CROSS}gcc"; CFLAGS="$COMMON -mcpu=cortex-a55"
    LD="${CROSS}ld"; READELF="${CROSS}readelf"; OBJCOPY="${CROSS}objcopy"; NM="${CROSS}nm"
else
    CC=clang; CFLAGS="$COMMON --target=aarch64-none-elf -mcpu=cortex-a55"
    LD=ld.lld; READELF=llvm-readelf; OBJCOPY=llvm-objcopy; NM=llvm-nm
fi

image() {
    name=$1; shift
    objs=""
    for src in "$@"; do
        obj="out/${name}_$(basename "$src" | tr . _).o"
        "$CC" $CFLAGS "$src" -o "$obj"
        objs="$objs $obj"
    done
    "$LD" -static -T image.ld --build-id=none $objs -o "out/$name.elf"
    # A raw Image must be position independent: no absolute relocations.
    if "$READELF" -r $objs | grep -q 'ABS64'; then
        echo "$name: absolute relocation found" >&2
        exit 1
    fi
    "$OBJCOPY" -O binary "out/$name.elf" "out/$name.Image"
    end=$("$NM" "out/$name.elf" | awk '$3 == "_image_end" { print $1 }')
    python3 - "out/$name.Image" "$end" <<'PY'
import sys
from pathlib import Path
p = Path(sys.argv[1]).read_bytes()
assert p[56:60] == b'ARMd', 'missing arm64 Image magic'
# --append puts the payload at the 4 KiB-padded end, which must be _image_end.
assert (len(p) + 4095) // 4096 * 4096 == int(sys.argv[2], 16), '_image_end mismatch'
print(f'{sys.argv[1]}: {len(p)} bytes; arm64 Image header OK')
PY
}

image probe probe.S probe.c fbtext.c fdtmem.c ../fdt.c
image xnu_boot xnu_boot.S xnu_boot.c fbtext.c fdtmem.c ../fdt.c
