#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "common.h"
#include "crc32.h"
#include "endian.h"

/*
 * CRC32 table at 0x1FC00, shared by ME7.2 and ME7.8.
 * Pointer at 0x1FC00 is base+0x1FCBE. Count at 0x1FC04 is 2 or 3.
 * Each 12-byte descriptor at 0x1FC06 is start, end, CRC32. Ranges are
 * inclusive. CRC1 must cover 0x10000-0x1FC03. Same polynomial as crc32().
 */
#define CRC_TAB_PTR    0x1FC00u
#define CRC_TAB_COUNT  0x1FC04u
#define CRC_TAB_DESC   0x1FC06u
#define CRC_DESC_LEN   12u
#define CRC_CAL_START  0x10000u
#define CRC_CAL_END    0x1FC03u

static void crc_bad(struct me7sum *st, const char *name, uint32_t off, const char *msg)
{
    struct strbuf det;

    memset(&det, 0, sizeof(det));
    sbprintf(&det, "%s", msg);
    st->errors_uncorrectable++;
    csum_result(st, name, off, CSUM_UNCORRECTABLE, sbdetach(&det));
}

static int crc_file_off(const struct me7sum *st, const uint8_t *p, uint32_t *out)
{
    uint32_t cpu = ((uint32_t)le16toh(*(const uint16_t *)(p + 2)) << 16) |
        le16toh(*(const uint16_t *)p);

    if (cpu < st->config.base_address)
        return -1;
    *out = cpu - st->config.base_address;
    return *out < st->ih.len ? 0 : -1;
}

static void calibration_crc32(struct me7sum *st, const struct csum_job *job)
{
    static const char *const names[] = {
        "calibration CRC32", "ident CRC32", "high page CRC32",
    };
    struct ImageHandle *ih = &st->ih;
    uint32_t n, i;

    (void)job;
    if (ih->len < CRC_TAB_COUNT + 4 ||
        le32toh(*(const uint32_t *)(ih->d.u8 + CRC_TAB_PTR)) !=
        st->config.base_address + 0x1FCBE) {
        crc_bad(st, names[0], CRC_TAB_PTR,
            "ERROR calibration CRC32 record at 0x1FC00 is not the calibration pointer");
        return;
    }

    n = le32toh(*(const uint32_t *)(ih->d.u8 + CRC_TAB_COUNT));
    if (n < 2 || n > 3 || (n == 3 && ih->len < 0x100000) ||
        ih->len < CRC_TAB_DESC + n * CRC_DESC_LEN) {
        crc_bad(st, names[0], CRC_TAB_COUNT, "ERROR CRC32 table count is not 2 or 3");
        return;
    }

    for (i = 0; i < n; i++) {
        const uint8_t *d = ih->d.u8 + CRC_TAB_DESC + i * CRC_DESC_LEN;
        uint32_t start, end, crc_off = CRC_TAB_DESC + i * CRC_DESC_LEN + 8;
        uint32_t stored, calc;
        uint32_t *p32;
        struct Range r;
        struct ReportRecord *rr;

        if (crc_file_off(st, d, &start) || crc_file_off(st, d + 4, &end) || start > end) {
            crc_bad(st, names[i], crc_off, "ERROR CRC32 descriptor range is outside the image");
            return;
        }
        if (i == 0 && (start != CRC_CAL_START || end != CRC_CAL_END)) {
            crc_bad(st, names[i], crc_off, "ERROR calibration CRC32 range is not 0x10000-0x1FC03");
            return;
        }

        p32 = (uint32_t *)(ih->d.u8 + crc_off);
        stored = *p32;
        r.start = start;
        r.end = end;
        rr = CreateRecord(st, names[i], crc_off, 4);
        AddRange(st, rr, &r);
        calc = crc32(0, ih->d.u8 + start, end - start + 1);

        printfv(2, "%s%s @0x%05X (covers 0x%05X-0x%05X)\n",
            vv_pad(1), names[i], crc_off, start, end);
        printfv(1, "%sStored: %08X  Calc: %08X\n", vv_lead(2), stored, calc);

        st->checksums_found++;
        stored_u32(st, names[i], crc_off, p32, calc);
    }
}

CSUM_REGISTER(CSUM_CAL_CRC32, "Reading", "CRC32 table", calibration_crc32);

/* vim: set sw=4 ts=8 expandtab: */
