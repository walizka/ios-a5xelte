#!/usr/bin/env python3
"""Build the beyond1lte (Galaxy S10 SM-G973F, Exynos 9820) ADT for the BEYOND1LTE XNU config.

Derived from mkadt_herolte.py (Galaxy S7). Addresses come from Samsung's
exynos9820.dts / exynos9820-rmem.dtsi / beyond1lte board files and
uniLoader's board-beyond1lte.c (docs/beyond1lte-bringup.md). None is
device-verified under XNU yet.

  RAM       XNU owns 0x900000000.. (third DRAM declaration of exynos9820.dts,
            no reserved-memory node in it; 1.5 GiB by default, see --mem-mb)
  GIC-400   distributor 0x10101000, CPU interface 0x10102000, vtimer INTID 27
  UFS       0x13D60000: HCI +0, vendor HCI +0x1100, FMP PRDT 128 bytes,
            PRDT length = entries * 16 + 16 (ufs-exynos.c / ufshcd.c, 9820)
  Display   S-Boot's buffer 0xca000000, 1440x3040 ARGB8888 (DECON_F 0x19030000)
  CPUs      A55 MPIDR 0x0-0x3 (boot: 0x0), A75 0x4-0x5, Mongoose M4 0x100-0x101
"""
import argparse
import os
from pathlib import Path

import mkadt
import adt
from mkadt_herolte import set_prop, child, add_haptics, add_bluetooth_isp

DRAM_BASE = 0x900000000
DRAM_SIZE = 0x60000000          # 1.5 GiB: herolte's 2 GiB bank panicked in write_pte_fast
DRAM_MAX = 0x80000000           # the whole declaration
SOC_BASE = 0x10000000           # arm-io ranges base; child regs are relative
FB_BASE, FB_WIDTH, FB_HEIGHT = 0xca000000, 1440, 3040
GICD, GICC = 0x10101000, 0x10102000
UFS_BASE = 0x13D60000
CANVAS = (1125, 2436)           # iPhone X, centered unscaled on the 1440x3040 panel

# Logical CPU -> (MPIDR, compatible, clock Hz, L2 id). Logical 0 is the boot A55.
CPUS = [
    (0x000, 'arm,cortex-a55', 1950000000, 0),
    (0x001, 'arm,cortex-a55', 1950000000, 0),
    (0x002, 'arm,cortex-a55', 1950000000, 0),
    (0x003, 'arm,cortex-a55', 1950000000, 0),
    (0x004, 'arm,cortex-a75', 2310000000, 1),
    (0x005, 'arm,cortex-a75', 2310000000, 1),
    (0x100, 'samsung,mongoose-m4', 2730000000, 2),
    (0x101, 'samsung,mongoose-m4', 2730000000, 2),
]


def ensure_product(root):
    """mkadt.build adds /product only with the iPhone X donor tree (research/ipsw-x/d22ap.adt or
    --donor). Without it, a minimal node so the rest still builds; MobileGestalt needs the real one."""
    try:
        return child(root, 'product')
    except ValueError:
        print('warning: no donor /product (pass --donor DeviceTree.d22ap); using a minimal one')
        product = mkadt.node('product', [
            ('AAPL,phandle', mkadt.u32(900)),
            ('artwork-device-subtype', mkadt.u32(2436)),
            ('artwork-scale-factor', mkadt.u32(3)),
            ('product-name', mkadt.cstr('iPhone X')),
        ])
        root.children.append(product)
        return product


def build(canvas=CANVAS, dram=(DRAM_BASE, DRAM_SIZE), donor=None, ncpus=8):
    root = mkadt.build(seed=os.urandom(64), qemu=True, donor=donor)
    product = ensure_product(root)
    board, machine, target = 'D22AP', 'iPhone10,3', 'D22'
    # 'samsung,a5xelte' keeps SweetPlatformExpert's IONameMatch (KernelConfigTables.cpp).
    set_prop(root, 'compatible', mkadt.cstr(board) + mkadt.cstr(machine) +
             mkadt.cstr('samsung,a5xelte') + mkadt.cstr('samsung,beyond1lte') +
             mkadt.cstr('samsung,exynos9820') + mkadt.cstr('AppleARM'))
    set_prop(root, 'model', mkadt.cstr(machine))
    set_prop(root, 'target-type', mkadt.cstr(target))
    set_prop(root, 'target-sub-type', mkadt.cstr(board))
    chosen = child(root, 'chosen')
    set_prop(chosen, 'dram-base', mkadt.u64(dram[0]))
    set_prop(chosen, 'dram-size', mkadt.u64(dram[1]))
    set_prop(chosen, 'firmware-version', mkadt.cstr('beyond1lte-entry'))
    set_prop(chosen, 'system-firmware-version', mkadt.cstr('beyond1lte-entry'))
    # Synthetic, locally administered addresses (MobileGestalt's UDID), not the phone's.
    for name, last in (('wifi0', 1), ('bluetooth0', 2), ('ethernet0', 3)):
        set_prop(chosen, f'mac-address-{name}', bytes((0x02, 0x42, 0x31, 0x4c, 0x54, last)))
    set_prop(product, 'artwork-display-gamut', mkadt.cstr('sRGB'))
    add_haptics(root)
    add_bluetooth_isp(root)

    cpus = child(root, 'cpus')
    cpu0 = child(cpus, 'cpu0')
    mpidr, compat, clock, l2 = CPUS[0]
    # SweetCPU matches IONameMatch 'arm,cortex-a53' (KernelConfigTables.cpp): keep it last.
    set_prop(cpu0, 'compatible', mkadt.cstr(compat) + mkadt.cstr('arm,cortex-a53') + mkadt.cstr('ARM,v8'))
    set_prop(cpu0, 'reg', mkadt.u32(mpidr))
    set_prop(cpu0, 'timebase-frequency', mkadt.u32(26000000))
    for logical in range(1, ncpus):
        mpidr, compat, clock, l2 = CPUS[logical]
        cpus.children.append(mkadt.node(f'cpu{logical}', [
            ('device_type', mkadt.cstr('cpu')),
            ('compatible', mkadt.cstr(compat) + mkadt.cstr('arm,cortex-a53') + mkadt.cstr('ARM,v8')),
            ('reg', mkadt.u32(mpidr)),
            ('cpu-id', mkadt.u32(logical)),
            ('cluster-id', mkadt.u32(0)),
            ('cluster-type', mkadt.u32(0)),
            ('die-cluster-id', mkadt.u32(0)),
            ('cluster-core-id', mkadt.u32(logical)),
            ('l2-cache-id', mkadt.u32(l2)),
            ('l3-cache-id', mkadt.u32(0)),
            ('state', mkadt.cstr('stopped')),
            ('timebase-frequency', mkadt.u32(26000000)),
            ('clock-frequency', mkadt.u32(clock)),
            ('bus-frequency', mkadt.u32(100000000)),
            ('memory-frequency', mkadt.u32(2093000000)),
            ('peripheral-frequency', mkadt.u32(26000000)),
            ('fixed-frequency', mkadt.u32(26000000)),
        ]))

    arm_io = child(root, 'arm-io')
    set_prop(arm_io, 'device_type', mkadt.cstr('beyond1lte-io'))
    set_prop(arm_io, 'compatible', mkadt.cstr('samsung,exynos9820-io') + mkadt.cstr('arm-io'))
    set_prop(arm_io, 'ranges', mkadt.u64(0, SOC_BASE, 0xf0000000))
    arm_io.children = [n for n in arm_io.children if n.prop('name') == mkadt.cstr('wdt')]
    arm_io.children.append(mkadt.node('gic', [
        ('compatible', mkadt.cstr('arm,cortex-a15-gic')),
        ('interrupt-controller', mkadt.cstr('master')),
        ('virtual-timer-intid', mkadt.u32(27)),
        ('reg', mkadt.u64(GICD - SOC_BASE, 0x1000, GICC - SOC_BASE, 0x2000)),
    ]))
    arm_io.children.append(mkadt.node('disp0', [
        ('device_type', mkadt.cstr('display-subsystem')),
        ('compatible', mkadt.cstr('samsung,a5xelte-display') + mkadt.cstr('samsung,beyond1lte-display')),
        ('canvas-width', mkadt.u32(canvas[0])),
        ('canvas-height', mkadt.u32(canvas[1])),
    ]))
    # launchd starts wifid only with a "wlan" node; there is no Wi-Fi driver for the S10 yet.
    arm_io.children.append(mkadt.node('wlan', [
        ('device_type', mkadt.cstr('wlan')),
        ('compatible', mkadt.cstr('beyond1lte,bcm4375')),
    ]))
    root.children = [n for n in root.children if n.prop('name') not in
                     (mkadt.cstr('sweet-fbcon'), mkadt.cstr('sweet-ufs'))]
    # bsd/dev/herolte_ufs.c reads this node (absolute address).
    root.children.append(mkadt.node('herolte-ufs', [
        ('reg', mkadt.u64(UFS_BASE, 0x1300)),
        ('vs-offset', mkadt.u32(0x1100)),
        ('prdt-stride', mkadt.u32(128)),
        ('prdt-len-extra', mkadt.u32(16)),
    ]))
    # pe_serial.c draws the kprintf console here.
    root.children.append(mkadt.node('a5xelte-fbcon', [
        ('reg', mkadt.u64(FB_BASE, FB_WIDTH * FB_HEIGHT * 4)),
        ('width', mkadt.u32(FB_WIDTH)),
        ('height', mkadt.u32(FB_HEIGHT)),
        ('stride', mkadt.u32(FB_WIDTH * 4)),
    ]))
    return root


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('output', type=Path)
    parser.add_argument('--canvas', default=f'{CANVAS[0]}x{CANVAS[1]}', help='presented display WxH')
    parser.add_argument('--mem-mb', type=int, default=DRAM_SIZE >> 20,
                        help='MiB of RAM from 0x900000000 for XNU (max 2048)')
    parser.add_argument('--cpus', type=int, default=8, help='CPUs described (boot with cpus=1 first)')
    parser.add_argument('--donor', type=Path,
                        help='iPhone X DeviceTree (DeviceTree.d22ap payload) for /product')
    args = parser.parse_args()
    canvas = tuple(int(v) for v in args.canvas.lower().split('x'))
    mem = min(args.mem_mb << 20, DRAM_MAX)
    blob = adt.serialize(build(canvas, (DRAM_BASE, mem), str(args.donor) if args.donor else None,
                               max(1, min(args.cpus, 8))))
    args.output.write_bytes(blob)
    print(f'{args.output}: {len(blob)} bytes, RAM {DRAM_BASE:#x}+{mem:#x}')
