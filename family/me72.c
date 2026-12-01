#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "csum/common.h"
#include "endian.h"
#include "me72.h"

/* 512KB, no EPK, ROMSYS flash_top is the first 224KB. VAG 512KB uses 0x0087FFFF. */
int me72_layout(const struct ImageHandle *ih, const struct info_config *info)
{
    uint32_t sections, checksums, top;

    if (ih->len != 512 * 1024 || info->EPK.off)
        return 0;
    sections = le32toh(*(const uint32_t *)(ih->d.u8 + 0x8008));
    checksums = le32toh(*(const uint32_t *)(ih->d.u8 + 0x800C));
    top = le32toh(*(const uint32_t *)(ih->d.u8 + 0x8014));
    return sections == ROMSYS_SECTIONS_OFF && checksums == ROMSYS_CHECKSUMS_OFF &&
        top == ROMSYS_TOP_ME72;
}

/* Classify one tag-0x60 string. Lengths come from the descriptor. */
static void take_me72_ident(const struct ImageHandle *ih, uint32_t off, uint32_t len,
    struct me7x_str *tab, int *n, struct info_config *info)
{
    const unsigned char *s;
    uint32_t i;

    if (!len || off + len > ih->len)
        return;
    s = ih->d.u8 + off;
    for (i = 0; i < len; i++)
        if (s[i] < 0x20 || s[i] > 0x7e)
            return;
    if (*n < ME7X_STRS && len < sizeof(tab->s)) {
        memcpy(tab[*n].s, s, len);
        tab[*n].s[len] = 0;
        tab[*n].off = off;
        tab[*n].len = (uint8_t)len;
        (*n)++;
    }

    if (len == 10 && memcmp(s, "0261", 4) == 0) {
        int digits = 1;
        for (i = 0; i < len; i++)
            if (!isdigit(s[i]))
                digits = 0;
        if (digits) {
            info->part_number.off = off;
            info->part_number.len = 10;
            info->hw_number = info->part_number;
        }
    } else if (len == 11 && memcmp(s + 3, "618605", 6) == 0) {
        info->dme_number.off = off;
        info->dme_number.len = 11;
    } else if (len == 10 && memcmp(s, "1037", 4) == 0) {
        int digits = 1;
        for (i = 0; i < len; i++)
            if (!isdigit(s[i]))
                digits = 0;
        if (digits) {
            info->sw_number.off = off;
            info->sw_number.len = 10;
        }
    }
}

static void walk_me72_ident(struct me7sum *st, uint32_t table,
    struct me7x_str *tab, int *n)
{
    int i;

    for (i = 0; i < 24; i++) {
        struct string_desc d;
        uint32_t addr, off;

        if (table + (uint32_t)(i + 1) * sizeof(d) > st->ih.len)
            break;
        memcpy(&d, st->ih.d.u8 + table + (uint32_t)i * sizeof(d), sizeof(d));
        if (d.tag != 0x60 || !d.len)
            continue;
        addr = ((uint32_t)le16toh(d.seg) << 14) | le16toh(d.ptr);
        if (addr <= st->config.base_address || addr + d.len > st->config.base_address + st->ih.len)
            continue;
        off = addr - st->config.base_address;
        take_me72_ident(&st->ih, off, d.len, tab, n, &st->info);
    }
}

/* Same needles as FindECUID. The table uses tag 0x60, so that search prints missing. */
void fill_me72_ident(struct me7sum *st)
{
    int found;
    struct me7x_str tab[ME7X_STRS];
    int n = 0;
    uint32_t offset[2] = {0, 0};
    uint32_t where = 0;
    uint8_t needle0[] = {0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x06, 0x02, 0xF6, 0xF4, 0x42, 0xE2, 0xF6, 0xF5, 0x44, 0xE2};
    uint8_t needle1[] = {0xE6, 0xFE, 0x00, 0x00, 0xE6, 0xFF, 0x06, 0x02, 0xF6, 0xFE, 0x40, 0xE2, 0xF6, 0xFF, 0x42, 0xE2};
    uint8_t    mask[] = {0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff, 0xf0, 0xff};
    uint8_t needle2[] = {0xD7, 0x40, 0x39, 0x02, 0xF4, 0x8E, 0x00, 0x00, 0xC0, 0x84};
    uint8_t   mask2[] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff};

    found = FindData(st, &st->ih, "ident table", needle0, mask, sizeof(needle0), 1, 3, offset, 2, &where);
    if (found < 1)
        found = FindData(st, &st->ih, "ident table", needle1, mask, sizeof(needle1), 1, 3, offset, 2, &where);
    if (found < 1)
        found = FindData(st, &st->ih, "ident table", needle2, mask2, sizeof(needle2), 3, 1, offset, 2, &where);
    if (found < 1)
        return;
    walk_me72_ident(st, offset[0], tab, &n);
    if (!st->info.part_number.off && found > 1) {
        n = 0;
        walk_me72_ident(st, offset[1], tab, &n);
    }
    me7x_set_sw_version(tab, n, &st->info);
}

CSUM_JOBS(me72_jobs,
    { CSUM_ROMSYS },
    { CSUM_PAGE_ENDS },
    { CSUM_MULTIPOINT, 1, MAX_MP_BLOCK_LEN, 1 },
    { CSUM_CAL_CRC32 },
    { CSUM_RECHECK })

/* vim: set sw=4 ts=8 expandtab: */
