/* SPDX-License-Identifier: GPL-2.0-only
 * beyond1lte (Galaxy S10 SM-G973F, Exynos 9820) S-Boot loader for
 * mkpayload.py version 1 (adapted from shim/herolte/xnu_boot.c).
 *
 * XNU's RAM is a window of the DRAM at 0x900000000 (exynos9820.dts
 * memory@900000000, no reserved-memory in it); the payload is appended to
 * this Image (kernel slot, low bank) as on the S7. Before copying, the live
 * FDT must show the window inside a /memory range and clear of every
 * /reserved-memory and /memreserve/ range, and the log page 0x8ffff000
 * (XNU's early marker) free too; otherwise the reason is shown on the panel.
 * The boot CPU must be MPIDR Aff1:Aff0 = 0 (A5XELTE_BOOT_MPIDR).
 */
#include <stdint.h>
#include "../fdt.h"
#include "fbtext.h"
#include "fdtmem.h"

#define LOG_BASE 0x8ffff000UL
#define WINDOW_BASE 0x880000000UL       /* memory@880000000 and memory@900000000 */
#define WINDOW_END  0xa00000000UL
#ifndef DRAM_LOW
#define DRAM_LOW 0x80000000UL     /* host tests (QEMU virt) override it */
#endif
#define PAGE_SIZE 4096UL
#define BOOT_LINE_LENGTH 608
#define FAIL_DELAY_S 30U

static struct fdt_mem mem;

struct payload_seg {
    uint64_t vmaddr, vmsize, file_off, file_size;
};
struct payload {
    char magic[8];
    uint32_t version, nsegs;
    uint64_t virt_base, entry_va, adt_off, adt_size, kernel_end;
    uint64_t phys_base, mem_size;
    char cmdline[BOOT_LINE_LENGTH];
    struct payload_seg segs[];
};
struct boot_video {
    uint64_t v_baseAddr, v_display, v_rowBytes, v_width, v_height, v_depth;
};
struct boot_args {
    uint16_t Revision, Version;
    uint64_t virtBase, physBase, memSize, topOfKernelData;
    struct boot_video Video;
    uint32_t machineType;
    uint64_t deviceTreeP;
    uint32_t deviceTreeLength;
    char CommandLine[BOOT_LINE_LENGTH];
    uint64_t bootFlags, memSizeActual;
};

_Static_assert(__builtin_offsetof(struct payload, segs) == 0x2a8, "payload layout");
_Static_assert(__builtin_offsetof(struct boot_args, CommandLine) == 108, "boot_args layout");
_Static_assert(sizeof(struct boot_args) == 736, "boot_args size");

static void zero_bytes(uintptr_t dst, uint64_t size)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    for (uint64_t i = 0; i < size; ++i)
        d[i] = 0;
}

static void copy_bytes(uintptr_t dst, uintptr_t src, uint64_t size)
{
    volatile uint8_t *d = (volatile uint8_t *)dst;
    volatile const uint8_t *s = (volatile const uint8_t *)src;
    for (uint64_t i = 0; i < size; ++i)
        d[i] = s[i];
}

static void clean_bytes(uintptr_t start, uintptr_t end)
{
    uint64_t ctr;
    __asm__ volatile("mrs %0, CTR_EL0" : "=r" (ctr));
    uintptr_t line = 4UL << ((ctr >> 16) & 0xf);
    for (uintptr_t p = start & ~(line - 1); p < end; p += line)
        __asm__ volatile("dc cvac, %0" : : "r" (p) : "memory");
    __asm__ volatile("dsb sy" : : : "memory");
}

static int magic_ok(const char *value)
{
    const char *want = "SWEETXNU";
    for (unsigned i = 0; i < 8; ++i)
        if (value[i] != want[i])
            return 0;
    return 1;
}

static uintptr_t align_page(uintptr_t value)
{
    return (value + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
}

static uint64_t counter(void)
{
    uint64_t value;
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r" (value));
    return value;
}

/* Show why the loader stopped, give time for a photo, then request TWRP. */
static uintptr_t fail(volatile uint64_t *log, int64_t step, const char *why)
{
    uint64_t freq;
    log[10] = (uint64_t)step;
    clean_bytes(LOG_BASE, LOG_BASE + PAGE_SIZE);
    hero_fb_text(3, "LOADER FAIL:");
    hero_fb_text(4, why);
    hero_fb_text(5, "RECOVERY IN 30 S");
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r" (freq));
    if (!freq)
        freq = 26000000U;
    uint64_t t0 = counter();
    while ((counter() - t0) / freq < FAIL_DELAY_S)
        ;
    return 0;
}

/* Returns entry PA or zero. Status stays in the log page at LOG_BASE. */
uintptr_t b1_prepare_xnu(uintptr_t fdt, volatile uint64_t *log, uint64_t el, uint64_t sctlr)
{
    uint64_t rd_start, rd_end, cur, mpidr;
    log[77] = hero_fb_enable();
    hero_fb_text(0, "BEYOND1LTE XNU LOADER");
    __asm__ volatile("mrs %0, CurrentEL" : "=r" (cur));
    __asm__ volatile("mrs %0, mpidr_el1" : "=r" (mpidr));
    log[78] = el;
    log[79] = mpidr;
    if (el == 8)
        hero_fb_text(6, "ENTERED AT EL2: NOW EL1");
    if (cur != 4)
        return fail(log, -10, "NOT EL1");
    if (mpidr & 0xffffU)
        return fail(log, -12, "BOOT CPU MPIDR NOT 0");
    if (sctlr & 1)
        return fail(log, -11, "MMU ALREADY ON");
    /* Appended payload first: its length is bounded by the Image header. */
    extern char _start[], _image_end[];
    uint64_t image_size = *(volatile uint64_t *)(uintptr_t)(_start + 16);
    rd_start = (uintptr_t)_image_end;
    rd_end = (uintptr_t)_start + image_size;
    if (rd_end <= rd_start || !magic_ok((const char *)rd_start)) {
        if (!fdt || (fdt & 7) ||
            !fdt_chosen_u64(fdt, "linux,initrd-start", &rd_start) ||
            !fdt_chosen_u64(fdt, "linux,initrd-end", &rd_end) ||
            rd_end <= rd_start)
            return fail(log, -1, "NO PAYLOAD");
    }
    if (rd_start < DRAM_LOW || rd_end > WINDOW_BASE ||
        (rd_start < LOG_BASE + PAGE_SIZE && LOG_BASE < rd_end))
        return fail(log, -1, "PAYLOAD OVERLAPS LOG OR XNU RAM");
    log[11] = rd_start;
    log[12] = rd_end;

    const struct payload *p = (const struct payload *)(uintptr_t)rd_start;
    uint64_t length = rd_end - rd_start;
    if (length < sizeof(*p) || !magic_ok(p->magic) || p->version != 1 ||
        !p->nsegs || p->nsegs > 32 ||
        __builtin_offsetof(struct payload, segs) + p->nsegs * sizeof(struct payload_seg) > length ||
        p->adt_off > length || p->adt_size > length - p->adt_off)
        return fail(log, -2, "BAD SWEETXNU PAYLOAD");
    /* The payload itself sits in the low bank, below the window. */
    if (p->phys_base < WINDOW_BASE || p->phys_base >= WINDOW_END ||
        !p->mem_size || p->mem_size > WINDOW_END - p->phys_base ||
        p->entry_va < p->virt_base || p->kernel_end < p->virt_base)
        return fail(log, -3, "PAYLOAD RAM OUTSIDE WINDOW");
    hero_fb_hex(2, "RAM BASE", p->phys_base);
    hero_fb_hex(7, "RAM SIZE", p->mem_size);
    /* What S-Boot tells Linux about RAM must agree with the window. */
    if (!fdt_mem_scan(fdt, &mem))
        return fail(log, -7, "NO FDT FROM S-BOOT");
    log[80] = mem.nmem;
    log[81] = mem.nres;
    for (unsigned i = 0; i < mem.nmem && i < 6; ++i) {
        log[82 + 2 * i] = mem.mem[i].base;
        log[83 + 2 * i] = mem.mem[i].size;
    }
    if (!fdt_mem_inside(&mem, p->phys_base, p->mem_size)) {
        for (unsigned i = 0; i < mem.nmem && i < 6; ++i) {
            hero_fb_hex(8 + 2 * i, "MEM BASE", mem.mem[i].base);
            hero_fb_hex(9 + 2 * i, "MEM SIZE", mem.mem[i].size);
        }
        return fail(log, -8, "XNU RAM NOT IN FDT MEMORY");
    }
    unsigned hit = fdt_mem_reserved_hit(&mem, p->phys_base, p->mem_size);
    if (hit) {
        hero_fb_hex(8, "RESERVED BASE", mem.res[hit - 1].base);
        hero_fb_hex(9, "RESERVED SIZE", mem.res[hit - 1].size);
        return fail(log, -9, "XNU RAM OVERLAPS RESERVED");
    }
    if (fdt_mem_reserved_hit(&mem, LOG_BASE - PAGE_SIZE, 2 * PAGE_SIZE))
        return fail(log, -9, "LOG PAGE RESERVED");
    log[13] = p->phys_base;
    log[14] = p->mem_size;
    uintptr_t memory_end = p->phys_base + p->mem_size;
    uintptr_t kernel_end = p->phys_base + (p->kernel_end - p->virt_base);
    if (kernel_end >= memory_end)
        return fail(log, -3, "KERNEL TOO LARGE");

    hero_fb_text(1, "COPYING KERNEL");
    for (uint32_t i = 0; i < p->nsegs; ++i) {
        const struct payload_seg *s = &p->segs[i];
        if (s->vmaddr < p->virt_base || s->file_size > s->vmsize ||
            s->file_off > length || s->file_size > length - s->file_off ||
            s->vmsize > p->mem_size || s->vmaddr - p->virt_base > p->mem_size - s->vmsize)
            return fail(log, -4, "BAD SEGMENT");
        uintptr_t dst = p->phys_base + (s->vmaddr - p->virt_base);
        copy_bytes(dst, rd_start + s->file_off, s->file_size);
        zero_bytes(dst + s->file_size, s->vmsize - s->file_size);
        clean_bytes(dst, dst + s->vmsize);
    }
    log[10] = 4;
    uintptr_t adt_pa = kernel_end;
    uintptr_t ba_pa = align_page(adt_pa + p->adt_size);
    if (ba_pa + PAGE_SIZE > memory_end || ba_pa < adt_pa)
        return fail(log, -5, "NO ROOM FOR BOOT ARGS");
    copy_bytes(adt_pa, rd_start + p->adt_off, p->adt_size);
    zero_bytes(ba_pa, PAGE_SIZE);
    volatile struct boot_args *ba = (volatile struct boot_args *)ba_pa;
    ba->Revision = 2;
    ba->Version = 2;
    ba->virtBase = p->virt_base;
    ba->physBase = p->phys_base;
    ba->memSize = p->mem_size;
    ba->topOfKernelData = ba_pa + PAGE_SIZE;
    ba->deviceTreeP = p->virt_base + (adt_pa - p->phys_base);
    ba->deviceTreeLength = (uint32_t)p->adt_size;
    for (unsigned i = 0; i < BOOT_LINE_LENGTH; ++i)
        ba->CommandLine[i] = p->cmdline[i];
    ba->memSizeActual = p->mem_size;
    clean_bytes(adt_pa, ba_pa + PAGE_SIZE);

    uintptr_t entry_pa = p->phys_base + (p->entry_va - p->virt_base);
    if (entry_pa >= kernel_end)
        return fail(log, -6, "ENTRY OUTSIDE KERNEL");
    log[15] = entry_pa;
    log[16] = p->nsegs;
    log[17] = ba_pa;
    log[10] = 5;
    hero_fb_hex(1, "ENTRY", entry_pa);
    hero_fb_hex(2, "BOOTARGS", ba_pa);
    hero_fb_text(3, "JUMP TO XNU");
    clean_bytes(LOG_BASE, LOG_BASE + PAGE_SIZE);
    __asm__ volatile("ic iallu; dsb sy; isb" : : : "memory");
    return entry_pa;
}
