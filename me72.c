#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "me7x.h"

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

/*
 * DoME72CRC - calibration CRC32.
 * 0x1FC00 holds a pointer to base+0x1FCBE. The CRC word at 0x1FC0E covers
 * 0x10000..0x1FC03. Same polynomial as crc32() in crc32.c.
 */
int DoME72CRC(struct me7sum *st)
{
    struct ImageHandle *ih = &st->ih;
    const uint32_t CAL_START = 0x10000;
    const uint32_t CAL_END   = 0x1FC04;  /* exclusive - byte AFTER last covered */
    const uint32_t CRC_OFF   = 0x1FC0E;
    uint32_t stored, calc;
    uint32_t *p32;

    if (ih->len < CRC_OFF + 4) {
        printf(" %s CalCRC: ROM too short\n", st->config.is_me78 ? "ME7.8" : "ME7.2");
        st->errors_uncorrectable++;
        return -1;
    }

    if (le32toh(*(const uint32_t *)(ih->d.u8 + 0x1FC00)) != st->config.base_address + 0x1FCBE) {
        printf(" %s CalCRC: record at 0x1FC00 is not the calibration pointer\n",
            st->config.is_me78 ? "ME7.8" : "ME7.2");
        st->errors_uncorrectable++;
        return -1;
    }

    p32 = (uint32_t *)(ih->d.u8 + CRC_OFF);
    stored = le32toh(*p32);
    {
        struct Range r = { CAL_START, CAL_END - 1 };
        struct ReportRecord *rr = CreateRecord(st, "Calibration CRC32", CRC_OFF, 4);
        AddRange(st, rr, &r);
    }

    /* crc32() from crc32.c: initial value 0xFFFFFFFF, final XOR 0xFFFFFFFF */
    calc = crc32(0, ih->d.u8 + CAL_START, CAL_END - CAL_START);

    printf(" %s Calibration CRC32 @0x%05X (covers 0x%05X-0x%05X)\n",
        st->config.is_me78 ? "ME7.8" : "ME7.2", CRC_OFF, CAL_START, CAL_END - 1);
    printf(" Stored: %08X  Calc: %08X", stored, calc);

    st->checksums_found++;

    if (stored != calc) {
        st->errors_found++;
        if (st->config.readonly) {
            printf(" ** NOT OK **\n");
            return -1;
        } else {
            *p32 = htole32(calc);
            st->errors_corrected++;
            printf(" ** FIXED **\n");
        }
    } else {
        printf("  CRC32 OK\n");
    }

    return 0;
}
