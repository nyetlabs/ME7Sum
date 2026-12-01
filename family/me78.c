#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "csum/common.h"
#include "endian.h"
#include "me78.h"

/* 1MB, same flash_top as ME7.2. VAG 1MB uses 0x008FFFFF. */
int me78_layout(const struct ImageHandle *ih)
{
    uint32_t sections, checksums, top;

    if (ih->len != 1024 * 1024)
        return 0;
    sections = le32toh(*(const uint32_t *)(ih->d.u8 + 0x8008));
    checksums = le32toh(*(const uint32_t *)(ih->d.u8 + 0x800C));
    top = le32toh(*(const uint32_t *)(ih->d.u8 + 0x8014));
    return sections == ROMSYS_SECTIONS_OFF && checksums == ROMSYS_CHECKSUMS_OFF &&
        top == ROMSYS_TOP_ME72;
}

static int me78_copy(const struct ImageHandle *ih, uint32_t off, uint32_t len, struct me7x_str *out)
{
    uint32_t i;

    if (!len || len >= sizeof(out->s) || off + len > ih->len)
        return 0;
    for (i = 0; i < len; i++) {
        unsigned char c = ih->d.u8[off + i];
        if (c < 0x20 || c > 0x7e)
            return 0;
        out->s[i] = (char)c;
    }
    out->s[len] = 0;
    out->off = off;
    out->len = (uint8_t)len;
    return 1;
}

static int me78_digits(const char *s, uint32_t len)
{
    uint32_t i;
    for (i = 0; i < len; i++)
        if (!isdigit((unsigned char)s[i]))
            return 0;
    return 1;
}

static int me78_run(const struct ImageHandle *ih, uint32_t off)
{
    int i;

    for (i = 0; i < 6; i++) {
        struct string_desc d;
        if (off + (uint32_t)(i + 1) * sizeof(d) > ih->len)
            return 0;
        memcpy(&d, ih->d.u8 + off + (uint32_t)i * sizeof(d), sizeof(d));
        if (d.tag != 0x60 || d.len < 1 || d.len > 32)
            return 0;
    }
    return 1;
}

void fill_me78_ident(struct me7sum *st)
{
    struct ImageHandle *ih = &st->ih;
    struct info_config *info = &st->info;
    struct me7x_str tab[ME7X_STRS];
    int n = 0, i;
    uint32_t off;

    for (off = 0x8000; off + 6 * sizeof(struct string_desc) < ih->len; off += 2) {
        if (!me78_run(ih, off))
            continue;
        n = 0;
        info->part_number.off = 0;
        for (i = 0; i < 24 && n < ME7X_STRS; i++) {
            struct string_desc d;
            struct me7x_str item;
            uint32_t addr, so;

            memcpy(&d, ih->d.u8 + off + (uint32_t)i * sizeof(d), sizeof(d));
            if (d.tag != 0x60 || !d.len)
                continue;
            addr = ((uint32_t)le16toh(d.seg) << 14) | le16toh(d.ptr);
            if (addr <= st->config.base_address || addr + d.len > st->config.base_address + ih->len)
                continue;
            so = addr - st->config.base_address;
            if (!me78_copy(ih, so, d.len, &item))
                continue;
            tab[n++] = item;
            if (item.len == 10 && me78_digits(item.s, 10) && memcmp(item.s, "0261", 4) == 0) {
                info->part_number.off = item.off;
                info->part_number.len = 10;
                info->hw_number = info->part_number;
            } else if (item.len == 10 && me78_digits(item.s, 10) && memcmp(item.s, "1037", 4) == 0) {
                info->sw_number.off = item.off;
                info->sw_number.len = 10;
            } else if (item.len == 11 && me78_digits(item.s, 11) &&
                memcmp(item.s + 3, "618", 3) == 0 &&
                info->part_number.off &&
                item.off == info->part_number.off + info->part_number.len) {
                info->dme_number.off = item.off;
                info->dme_number.len = 11;
            }
        }
        if (info->part_number.off)
            break;
    }
    me7x_set_sw_version(tab, n, info);
}

CSUM_JOBS(me78_jobs,
    { CSUM_ROMSYS },
    { CSUM_PAGE_ENDS },
    { CSUM_MULTIPOINT, 0, MAX_MP_BLOCK_LEN, 0 },
    { CSUM_CAL_CRC32 },
    { CSUM_RECHECK })
