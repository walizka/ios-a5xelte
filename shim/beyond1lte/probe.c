/* SPDX-License-Identifier: GPL-2.0-only
 * beyond1lte stage-0 probe: print the S-Boot handoff of the Galaxy S10 on
 * the firmware framebuffer (EL, FDT, MPIDR, RAM ranges from the FDT and
 * whether the XNU window 0x900000000 and the log page are free), then
 * return so probe.S reboots into recovery.
 */
#include <stdint.h>
#include "../fdt.h"
#include "fbtext.h"
#include "fdtmem.h"

#define RECOVERY_DELAY_S 90U
#define XNU_BASE 0x900000000UL
#define XNU_SIZE 0x60000000UL
#define LOG_BASE 0x8ffff000UL

static struct fdt_mem mem;

static uint64_t counter(void)
{
    uint64_t value;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r" (value));
    return value;
}

void b1_probe_main(uintptr_t fdt, uint64_t el, uint64_t sctlr, uint64_t image)
{
    uint64_t midr, mpidr, mmfr0, pfr0, isar0, freq, cur, start = 0, end = 0;
    uint32_t trig_before = hero_fb_enable();

    __asm__ volatile("mrs %0, midr_el1" : "=r" (midr));
    __asm__ volatile("mrs %0, mpidr_el1" : "=r" (mpidr));
    __asm__ volatile("mrs %0, id_aa64mmfr0_el1" : "=r" (mmfr0));
    __asm__ volatile("mrs %0, id_aa64pfr0_el1" : "=r" (pfr0));
    __asm__ volatile("mrs %0, id_aa64isar0_el1" : "=r" (isar0));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r" (freq));
    __asm__ volatile("mrs %0, CurrentEL" : "=r" (cur));

    unsigned row = 0;
    hero_fb_text(row++, "BEYOND1LTE XNU PROBE 1");
    hero_fb_hex(row++, "ENTRY EL", el >> 2);
    hero_fb_hex(row++, "NOW EL", cur >> 2);
    hero_fb_hex(row++, "SCTLR", sctlr);
    hero_fb_hex(row++, "FDT", fdt);
    hero_fb_hex(row++, "IMAGE", image);
    hero_fb_hex(row++, "MIDR", midr);
    hero_fb_hex(row++, "MPIDR", mpidr);
    hero_fb_hex(row++, "MMFR0", mmfr0);
    hero_fb_hex(row++, "PFR0", pfr0);
    hero_fb_hex(row++, "ISAR0", isar0);
    hero_fb_hex(row++, "CNTFRQ", freq);
    hero_fb_hex(row++, "TRIG", trig_before);
    if (fdt && !(fdt & 7) && fdt_chosen_u64(fdt, "linux,initrd-start", &start) &&
        fdt_chosen_u64(fdt, "linux,initrd-end", &end)) {
        hero_fb_hex(row++, "INITRD", start);
        hero_fb_hex(row++, "INITRD END", end);
    } else {
        hero_fb_text(row++, "INITRD ?");
    }
    if (fdt_mem_scan(fdt, &mem)) {
        hero_fb_hex(row++, "MEM RANGES", mem.nmem);
        for (unsigned i = 0; i < mem.nmem && i < 6; ++i) {
            hero_fb_hex(row++, " BASE", mem.mem[i].base);
            hero_fb_hex(row++, " SIZE", mem.mem[i].size);
        }
        hero_fb_hex(row++, "RESERVED", mem.nres);
        hero_fb_text(row++, fdt_mem_inside(&mem, XNU_BASE, XNU_SIZE) ? "XNU RAM: IN MEMORY" : "XNU RAM: NOT IN MEMORY");
        unsigned hit = fdt_mem_reserved_hit(&mem, XNU_BASE, XNU_SIZE);
        if (hit) {
            hero_fb_hex(row++, "XNU RAM HITS", mem.res[hit - 1].base);
        } else {
            hero_fb_text(row++, "XNU RAM: FREE");
        }
        hit = fdt_mem_reserved_hit(&mem, LOG_BASE - 0x1000, 0x2000);
        hero_fb_text(row++, hit ? "LOG PAGE: RESERVED" : "LOG PAGE: FREE");
    } else {
        hero_fb_text(row++, "FDT ?");
    }
    /* MMFR0[23:20] TGran16: 0 means no 16 KiB pages. */
    hero_fb_text(row++, ((mmfr0 >> 20) & 15U) ? "16K PAGES: YES" : "16K PAGES: NO");
    /* PFR0... ISAR0[23:20] atomics: 2 means LSE. */
    hero_fb_text(row++, ((isar0 >> 20) & 15U) >= 2 ? "LSE: YES" : "LSE: NO");

    if (!freq)
        freq = 26000000U;   /* exynos9820.dts timer clock-frequency */
    uint64_t t0 = counter();
    unsigned shown = ~0U;
    for (;;) {
        uint64_t elapsed = (counter() - t0) / freq;
        if (elapsed >= RECOVERY_DELAY_S)
            return;
        unsigned left = RECOVERY_DELAY_S - (unsigned)elapsed;
        if (left != shown) {
            char line[] = "RECOVERY IN 00 S";
            line[12] = (char)('0' + left / 10);
            line[13] = (char)('0' + left % 10);
            hero_fb_text(row + 1, line);
            shown = left;
        }
    }
}
