/* SPDX-License-Identifier: GPL-2.0-only
 * beyond1lte (SM-G973F, Exynos 9820) S-Boot Image wrapper that hands off to
 * 4 KiB XNU. Adapted from shim/herolte/xnu_boot.S. No storage accesses.
 * Errors are shown on screen, then the Exynos 9820 PMU requests recovery.
 */
#include "common.S"
.section .text.head, "ax"
.global _start
_start:
    B1_IMAGE_HEADER
entry:
    msr daifset, #15
    mov x19, x0              /* FDT from S-Boot */
    B1_EL1                   /* x20 = entry EL */
    mrs x21, sctlr_el1
    /* Log page 0x8ffff000, low DRAM bank; XNU marks +0x100 (A5XELTE_MARKER_PA). */
    ldr x13, =0x8ffff000
    mov x14, x13
    add x15, x13, #4096
inval_log:
    dc ivac, x14
    add x14, x14, #64
    cmp x14, x15
    b.lo inval_log
    dsb sy
    mov x14, x13
zero_log:
    stp xzr, xzr, [x14], #16
    cmp x14, x15
    b.lo zero_log
    ldr x14, =0x31544c3142584e58 /* "XNXB1LT1" */
    str x14, [x13]
    str x20, [x13, #8]
    str x21, [x13, #16]
    str x19, [x13, #24]
    adr x14, _start
    str x14, [x13, #32]
    adr x14, b1_boot_stack_top
    mov sp, x14
    mov x0, x19
    mov x1, x13
    mov x2, x20
    mov x3, x21
    bl b1_prepare_xnu
    ldr x13, =0x8ffff000
    cbz x0, fail
    mov x16, x0
    ldr x0, [x13, #136]       /* boot_args physical address (log[17]) */
    /* C cleaned the copied ranges and the log. XNU's entry needs MMU and caches off. */
    mrs x14, sctlr_el1
    bic x14, x14, #1
    bic x14, x14, #4
    bic x14, x14, #0x1000
    msr sctlr_el1, x14
    isb
    br x16
fail:
    B1_RECOVERY
    .ltorg

.section .data, "aw"
.balign 16
b1_boot_stack:
    .space 16384
b1_boot_stack_top:
