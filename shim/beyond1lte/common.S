/* SPDX-License-Identifier: GPL-2.0-only
 * Shared entry code of the beyond1lte (Galaxy S10, Exynos 9820) Images.
 *
 * B1_EL1: if S-Boot entered at EL2 (Samsung's hypervisor is normally the one
 * at EL2, but nothing guarantees it), drop to EL1 with the MMU off: AArch64
 * EL1, timers usable from EL1, no stage 2. x20 keeps the EL we were entered at.
 *
 * B1_RECOVERY: reboot into recovery as Samsung's sec_reboot.c does for
 * "recovery" on the 9820: PMU 0x15860000 INFORM2 (+0x808) = 0x12345678,
 * INFORM3 (+0x80c) = 0x12345674, SYSIP_DAT0 (+0x810) = 0xff
 * (exynos-reboot.c REBOOT_MODE_RECOVERY), SWRESET (+0x3a00) bit 1.
 */
.macro B1_EL1
    mrs x20, CurrentEL
    cmp x20, #8
    b.ne 1f
    mov x14, #(1 << 31)          /* HCR_EL2.RW: EL1 is AArch64, nothing trapped */
    msr hcr_el2, x14
    mov x14, #3                  /* CNTHCTL_EL2: EL1PCTEN | EL1PCEN */
    msr cnthctl_el2, x14
    msr cntvoff_el2, xzr
    msr vttbr_el2, xzr
    ldr x14, =0x30d00800         /* SCTLR_EL1: RES1 bits, MMU and caches off */
    msr sctlr_el1, x14
    mrs x14, midr_el1
    msr vpidr_el2, x14
    mrs x14, mpidr_el1
    msr vmpidr_el2, x14
    mov x14, #0x3c5              /* SPSR: EL1h, DAIF masked */
    msr spsr_el2, x14
    adr x14, 1f
    msr elr_el2, x14
    isb
    eret
1:
.endm

.macro B1_RECOVERY
    ldr x0, =0x15860000
    ldr w14, =0x12345678
    str w14, [x0, #0x808]
    ldr w14, =0x12345674
    str w14, [x0, #0x80c]
    mov w14, #0xff
    str w14, [x0, #0x810]
    dsb sy
    mov x1, #0x3a00
    mov w14, #2
    str w14, [x0, x1]
    dsb sy
2:
    wfe
    b 2b
.endm

.macro B1_IMAGE_HEADER
    b entry
    .long 0
    .quad 0x80000            /* text_offset: replaced by the packer */
    .quad 0                  /* image_size: replaced by the packer */
    .quad 0xa                /* flags: LE, 4 KiB, anywhere (replaced by the packer) */
    .quad 0, 0, 0
    .byte 0x41, 0x52, 0x4d, 0x64
    .long 0
.endm
