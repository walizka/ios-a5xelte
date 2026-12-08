/* SPDX-License-Identifier: GPL-2.0-only
 * Samsung beyond1lte (SM-G973F, Exynos 9820) stage-0 handoff probe.
 * Diagnostic only: no storage, EFS, PMIC or MMU changes. It records the
 * S-Boot handoff on the firmware framebuffer, then reboots into recovery.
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
    adr x22, _start
    adr x14, b1_probe_stack_top
    mov sp, x14
    mov x0, x19
    mov x1, x20
    mov x2, x21
    mov x3, x22
    bl b1_probe_main         /* returns only to request recovery */
    B1_RECOVERY
    .ltorg

.section .data, "aw"
.balign 16
b1_probe_stack:
    .space 16384
b1_probe_stack_top:
