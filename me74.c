#include <stdio.h>

#include "me74.h"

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
static void crc32_result(struct me7sum *st, const char *name, uint32_t off, uint32_t calc)
{
    struct ImageHandle *ih = &st->ih;
    uint32_t *p32 = (uint32_t *)(ih->d.u8 + off);
    uint32_t stored = le32toh(*p32);

    printf(" %s @%05x CRC: %08X CalcCRC: %08X", name, off, stored, calc);
    st->checksums_found++;
    if (stored == calc) {
        printf("  CRC OK\n");
        return;
    }
    st->errors_found++;
    if (st->config.readonly) {
        printf(" ** NOT OK **\n");
        return;
    }
    *p32 = htole32(calc);
    st->errors_corrected++;
    printf(" ** FIXED **\n");
}

void boot_crc32(struct me7sum *st)
{
    struct ImageHandle *ih = &st->ih;
    struct Range r = { 0x8000, 0xF9FF };
    struct ReportRecord *rr = CreateRecord(st, "boot CRC32", 0x0FFF0, 4);
    uint32_t calc = crc32(0, ih->d.u8 + 0x8000, 0xF9FF - 0x8000 + 1);

    AddRange(st, rr, &r);
    crc32_result(st, "boot CRC32", 0x0FFF0, calc);
}

/* Not calibration_crc32(): that one is the ME7.2/ME7.8 word at 0x1FC0E. */
void cal_crc32(struct me7sum *st)
{
    struct ImageHandle *ih = &st->ih;
    struct Range r = { 0x10000, 0x1FFED };
    struct ReportRecord *rr = CreateRecord(st, "calibration CRC32", 0x1FFFA, 4);
    uint32_t calc = crc32(0, ih->d.u8 + 0x10000, 0x1FFED - 0x10000 + 1);

    AddRange(st, rr, &r);
    crc32_result(st, "calibration CRC32", 0x1FFFA, calc);
}

void program_crc32(struct me7sum *st)
{
    struct ImageHandle *ih = &st->ih;
    struct Range r = { 0, 0x7FFF };
    struct ReportRecord *rr = CreateRecord(st, "program CRC32", 0x1FFF2, 4);
    uint32_t calc = crc32(crc32(0, ih->d.u8, 0x8000), ih->d.u8 + 0x20000, ih->len - 0x20000);

    AddRange(st, rr, &r);
    r.start = 0x20000;
    r.end = ih->len - 1;
    AddRange(st, rr, &r);
    crc32_result(st, "program CRC32", 0x1FFF2, calc);
}
