#include <stdio.h>

#include "me7x.h"

/* 0261208376 only. VAG 512KB uses 0x0087FFFF; ME7.2 is already rejected. */
int me74_layout(const struct me7sum *st)
{
    const struct ImageHandle *ih = &st->ih;
    uint32_t sections, checksums, top, pages;

    if (st->config.is_me72 || ih->len != 512 * 1024 || st->info.EPK.off)
        return 0;
    sections = le32toh(*(const uint32_t *)(ih->d.u8 + 0x8008));
    checksums = le32toh(*(const uint32_t *)(ih->d.u8 + 0x800C));
    top = le32toh(*(const uint32_t *)(ih->d.u8 + 0x8014));
    pages = le32toh(*(const uint32_t *)(ih->d.u8 + 0x803C));
    return sections == ROMSYS_SECTIONS_OFF && checksums == ROMSYS_CHECKSUMS_OFF &&
        top == ROMSYS_TOP_ME74 && pages == 0xffffffffu;
}

/* romsys_crc, SYSCON bit 0x400: inclusive ranges, stored words outside them. */
void DoME74CRCs(struct me7sum *st)
{
    struct ImageHandle *ih = &st->ih;
    const uint32_t calc[] = {
        crc32(0, ih->d.u8 + 0x8000, 0xF9FF - 0x8000 + 1),
        crc32(0, ih->d.u8 + 0x10000, 0x1FFED - 0x10000 + 1),
        crc32(crc32(0, ih->d.u8, 0x8000), ih->d.u8 + 0x20000, ih->len - 0x20000),
    };
    static const uint32_t off[] = { 0x0FFF0, 0x1FFFA, 0x1FFF2 };
    static const char *const what[] = {
        "ME7.4 boot CRC32", "ME7.4 cal CRC32", "ME7.4 program CRC32",
    };
    int i;

    for (i = 0; i < 3; i++) {
        uint32_t *p32 = (uint32_t *)(ih->d.u8 + off[i]);
        uint32_t stored = le32toh(*p32);
        struct ReportRecord *rr = CreateRecord(st, what[i], off[i], 4);
        struct Range r;

        if (i == 0) {
            r.start = 0x8000;
            r.end = 0xF9FF;
            AddRange(st, rr, &r);
        } else if (i == 1) {
            r.start = 0x10000;
            r.end = 0x1FFED;
            AddRange(st, rr, &r);
        } else {
            r.start = 0;
            r.end = 0x7FFF;
            AddRange(st, rr, &r);
            r.start = 0x20000;
            r.end = ih->len - 1;
            AddRange(st, rr, &r);
        }

        printf(" %s @%05x CRC: %08X CalcCRC: %08X", what[i], off[i], stored, calc[i]);
        st->checksums_found++;
        if (stored == calc[i]) {
            printf("  CRC OK\n");
            continue;
        }
        st->errors_found++;
        if (st->config.readonly) {
            printf(" ** NOT OK **\n");
            continue;
        }
        *p32 = htole32(calc[i]);
        st->errors_corrected++;
        printf(" ** FIXED **\n");
    }
}
