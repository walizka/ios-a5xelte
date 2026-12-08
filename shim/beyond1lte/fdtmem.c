/* SPDX-License-Identifier: GPL-2.0-only
 * Minimal FDT walk for the beyond1lte loader: the RAM (/memory@...) and
 * the reserved ranges (/reserved-memory children with reg, /memreserve/)
 * S-Boot hands to Linux, so the loader can check that the XNU window and
 * its log page are free before it copies anything. Honors #address-cells
 * and #size-cells of each parent (exynos9820.dts: 2 and 1).
 */
#include "fdtmem.h"

#define FDT_MAGIC 0xd00dfeedU
#define FDT_BEGIN_NODE 1U
#define FDT_END_NODE 2U
#define FDT_PROP 3U
#define FDT_NOP 4U
#define FDT_END 9U
#define MAX_DEPTH 16

static uint32_t be32(uintptr_t a)
{
    const volatile uint8_t *p = (const volatile uint8_t *)a;
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint64_t cells(uintptr_t p, uint32_t n)
{
    uint64_t v = 0;
    for (uint32_t i = 0; i < n; ++i)
        v = (v << 32) | be32(p + 4 * i);
    return v;
}

static int prefix(const char *s, const char *want)
{
    while (*want)
        if (*s++ != *want++)
            return 0;
    return *s == 0 || *s == '@';
}

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

static void add(struct fdt_range *r, unsigned *n, int *trunc, uint64_t base, uint64_t size)
{
    if (!size)
        return;
    if (*n >= FDTMEM_MAX) {
        *trunc = 1;
        return;
    }
    r[*n].base = base;
    r[*n].size = size;
    ++*n;
}

int fdt_mem_scan(uintptr_t fdt, struct fdt_mem *out)
{
    out->nmem = out->nres = 0;
    out->truncated = 0;
    if (!fdt || (fdt & 3) || be32(fdt) != FDT_MAGIC)
        return 0;
    uintptr_t st = fdt + be32(fdt + 8), strs = fdt + be32(fdt + 12);
    uintptr_t rsv = fdt + be32(fdt + 16);
    for (unsigned i = 0; i < 64; ++i, rsv += 16) {
        uint64_t b = cells(rsv, 2), s = cells(rsv + 8, 2);
        if (!b && !s)
            break;
        add(out->res, &out->nres, &out->truncated, b, s);
    }
    /* Per depth: cells this node gives its children, and what kind of node it is. */
    uint32_t acells[MAX_DEPTH], scells[MAX_DEPTH];
    int kind[MAX_DEPTH];        /* 0 other, 1 memory, 2 reserved-memory or below */
    int depth = -1;
    uintptr_t p = st;
    for (unsigned guard = 0; guard < 200000; ++guard) {
        uint32_t tok = be32(p);
        p += 4;
        if (tok == FDT_BEGIN_NODE) {
            const char *name = (const char *)p;
            uintptr_t q = p;
            while (*(const volatile char *)q)
                ++q;
            p = (q + 4) & ~(uintptr_t)3;
            if (++depth >= MAX_DEPTH)
                return 0;
            acells[depth] = 2;
            scells[depth] = 1;
            kind[depth] = 0;
            if (depth == 1 && prefix(name, "memory"))
                kind[depth] = 1;
            else if (depth == 1 && prefix(name, "reserved-memory"))
                kind[depth] = 2;
            else if (depth > 1 && kind[depth - 1] == 2)
                kind[depth] = 2;
        } else if (tok == FDT_END_NODE) {
            if (--depth < -1)
                return 0;
        } else if (tok == FDT_PROP) {
            uint32_t len = be32(p), nameoff = be32(p + 4);
            uintptr_t val = p + 8;
            const char *pname = (const char *)(strs + nameoff);
            p = (val + len + 3) & ~(uintptr_t)3;
            if (depth < 0)
                continue;
            if (streq(pname, "#address-cells") && len == 4)
                acells[depth] = be32(val);
            else if (streq(pname, "#size-cells") && len == 4)
                scells[depth] = be32(val);
            else if (streq(pname, "reg") && depth >= 1 && kind[depth]) {
                uint32_t ac = acells[depth - 1], sc = scells[depth - 1];
                if (ac < 1 || ac > 2 || sc > 2 || (kind[depth] == 2 && depth == 1))
                    continue;   /* the reserved-memory node's own reg, if any */
                uint32_t stride = 4 * (ac + sc);
                for (uint32_t off = 0; stride && off + stride <= len; off += stride) {
                    uint64_t b = cells(val + off, ac), s = sc ? cells(val + off + 4 * ac, sc) : 0;
                    if (kind[depth] == 1)
                        add(out->mem, &out->nmem, &out->truncated, b, s);
                    else
                        add(out->res, &out->nres, &out->truncated, b, s);
                }
            }
        } else if (tok == FDT_NOP) {
            continue;
        } else if (tok == FDT_END) {
            return 1;
        } else {
            return 0;
        }
    }
    return 0;
}

int fdt_mem_inside(const struct fdt_mem *m, uint64_t base, uint64_t size)
{
    for (unsigned i = 0; i < m->nmem; ++i)
        if (base >= m->mem[i].base && base + size <= m->mem[i].base + m->mem[i].size &&
            base + size > base)
            return 1;
    return 0;
}

unsigned fdt_mem_reserved_hit(const struct fdt_mem *m, uint64_t base, uint64_t size)
{
    for (unsigned i = 0; i < m->nres; ++i)
        if (base < m->res[i].base + m->res[i].size && m->res[i].base < base + size)
            return i + 1;
    return 0;
}
