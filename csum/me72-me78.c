#include <stdio.h>
#include <stdint.h>
#include <string.h>

#include "common.h"
#include "crc32.h"
#include "endian.h"

/*
 * calibration CRC32, shared by ME7.2 and ME7.8.
 * 0x1FC00 holds a pointer to base+0x1FCBE. The CRC word at 0x1FC0E covers
 * 0x10000..0x1FC03. Same polynomial as crc32() in crc32.c.
 */
static void calibration_crc32(struct me7sum *st, const struct csum_job *job)
{
    struct ImageHandle *ih = &st->ih;
    const uint32_t CAL_START = 0x10000;
    const uint32_t CAL_END   = 0x1FC04;  /* exclusive - byte AFTER last covered */
    const uint32_t CRC_OFF   = 0x1FC0E;
    uint32_t stored, calc;
    uint32_t *p32;

    (void)job;
    if (ih->len < CRC_OFF + 4) {
        st->errors_uncorrectable++;
        csum_result(st, "calibration CRC32", CRC_OFF, CSUM_UNCORRECTABLE,
            NULL);
        return;
    }

    if (le32toh(*(const uint32_t *)(ih->d.u8 + 0x1FC00)) != st->config.base_address + 0x1FCBE) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(&det, "ERROR calibration CRC32 record at 0x1FC00 is not the calibration pointer");
        st->errors_uncorrectable++;
        csum_result(st, "calibration CRC32", CRC_OFF, CSUM_UNCORRECTABLE, sbdetach(&det));
        return;
    }

    p32 = (uint32_t *)(ih->d.u8 + CRC_OFF);
    stored = *p32;
    {
        struct Range r = { CAL_START, CAL_END - 1 };
        struct ReportRecord *rr = CreateRecord(st, "calibration CRC32", CRC_OFF, 4);
        AddRange(st, rr, &r);
    }

    /* crc32() from crc32.c: initial value 0xFFFFFFFF, final XOR 0xFFFFFFFF */
    calc = crc32(0, ih->d.u8 + CAL_START, CAL_END - CAL_START);

    printfv(2, "%scalibration CRC32 @0x%05X (covers 0x%05X-0x%05X)\n",
        vv_pad(1), CRC_OFF, CAL_START, CAL_END - 1);
    printfv(1, "%sStored: %08X  Calc: %08X\n", vv_lead(2), stored, calc);

    st->checksums_found++;
    stored_u32(st, "calibration CRC32", CRC_OFF, p32, calc);
}

CSUM_REGISTER(CSUM_CAL_CRC32, "Reading", "calibration CRC32", calibration_crc32);

/* vim: set sw=4 ts=8 expandtab: */
