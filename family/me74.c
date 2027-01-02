#include <stdio.h>

#include "csum/common.h"
#include "crc32.h"
#include "endian.h"
#include "me74.h"

/* 0261208376 only. detect calls this after ME7.2 and ME7.8 miss. */
int me74_layout(const struct me7sum *st)
{
    const struct ImageHandle *ih = &st->ih;
    uint32_t sections, checksums, top, pages;

    if (ih->len != 512 * 1024 || st->info.EPK.off)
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

    st->checksums_found++;
    stored_u32(st, name, off, p32, calc);
}

static void boot_crc32(struct me7sum *st, const struct csum_job *job)
{
    struct ImageHandle *ih = &st->ih;
    struct Range r = { 0x8000, 0xF9FF };
    struct ReportRecord *rr = CreateRecord(st, "boot CRC32", 0x0FFF0, 4);
    uint32_t calc = crc32(0, ih->d.u8 + 0x8000, 0xF9FF - 0x8000 + 1);

    (void)job;
    AddRange(st, rr, &r);
    crc32_result(st, "boot CRC32", 0x0FFF0, calc);
}

CSUM_REGISTER(CSUM_BOOT_CRC32, "Reading", "boot CRC32", boot_crc32);

/* Not calibration_crc32(): that walks the ME7.2/ME7.8 CRC table at 0x1FC00. */
static void cal_crc32(struct me7sum *st, const struct csum_job *job)
{
    struct ImageHandle *ih = &st->ih;
    struct Range r = { 0x10000, 0x1FFED };
    struct ReportRecord *rr = CreateRecord(st, "calibration CRC32", 0x1FFFA, 4);
    uint32_t calc = crc32(0, ih->d.u8 + 0x10000, 0x1FFED - 0x10000 + 1);

    (void)job;
    AddRange(st, rr, &r);
    crc32_result(st, "calibration CRC32", 0x1FFFA, calc);
}

CSUM_REGISTER(CSUM_ME74_CAL_CRC32, "Reading", "calibration CRC32", cal_crc32);

static void program_crc32(struct me7sum *st, const struct csum_job *job)
{
    struct ImageHandle *ih = &st->ih;
    struct Range r = { 0, 0x7FFF };
    struct ReportRecord *rr = CreateRecord(st, "program CRC32", 0x1FFF2, 4);
    uint32_t calc = crc32(crc32(0, ih->d.u8, 0x8000), ih->d.u8 + 0x20000, ih->len - 0x20000);

    (void)job;
    AddRange(st, rr, &r);
    r.start = 0x20000;
    r.end = ih->len - 1;
    AddRange(st, rr, &r);
    crc32_result(st, "program CRC32", 0x1FFF2, calc);
}

CSUM_REGISTER(CSUM_PROGRAM_CRC32, "Reading", "program CRC32", program_crc32);

CSUM_JOBS(me74_jobs,
    { CSUM_ROMSYS },
    { CSUM_CRC_TABLE },
    { CSUM_RSA },
    { CSUM_MULTIPOINT, 0, ME74_MP_DESCS, 0 },
    { CSUM_BOOT_CRC32 },
    { CSUM_ME74_CAL_CRC32 },
    { CSUM_PROGRAM_CRC32 },
    { CSUM_RECHECK })
