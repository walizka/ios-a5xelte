/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <stdint.h>

#define FDTMEM_MAX 48

struct fdt_range {
    uint64_t base, size;
};

struct fdt_mem {
    unsigned nmem, nres;
    struct fdt_range mem[FDTMEM_MAX];       /* /memory* reg entries */
    struct fdt_range res[FDTMEM_MAX];       /* /reserved-memory/... reg and /memreserve/ */
    int truncated;
};

/* Collect RAM and reserved ranges of the live FDT. Returns 0 if the blob is not an FDT. */
int fdt_mem_scan(uintptr_t fdt, struct fdt_mem *out);
/* [base, base+size) inside one /memory range? */
int fdt_mem_inside(const struct fdt_mem *m, uint64_t base, uint64_t size);
/* Index+1 of a reserved range overlapping [base, base+size), 0 if none. */
unsigned fdt_mem_reserved_hit(const struct fdt_mem *m, uint64_t base, uint64_t size);
