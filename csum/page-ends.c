#include <stdio.h>
#include <string.h>

#include "common.h"
#include "endian.h"
#include "page-ends.h"
#include "debug.h"

static uint32_t ProgramPageSum(struct me7sum *st, const struct ImageHandle *ih, const struct Range *r, struct ReportRecord *rr)
{
    uint32_t sum=0;
    int addr;
    for (addr=r->start;addr<r->end;addr+=8*1024) {
        uint16_t *p16[2];
        p16[0]=(uint16_t *)(ih->d.u8+addr);             /* first word of page */
        AddRangeStartLength(st, rr, addr, 2);
        p16[1]=(uint16_t *)(ih->d.u8+addr+8*1024-2);    /* last word of page */
        AddRangeStartLength(st, rr, addr+8*1024-2, 2);
        printfv(5, "      word[0x%06X]+word[0x%06X]\n",
            addr, addr+8*1024-2);
        sum+=le16toh(*p16[0]) + le16toh(*p16[1]);
    }
    return sum;
}

int DoROMSYS_ProgramPages(struct me7sum *st, const struct ImageHandle *ih)
{
    uint32_t nCalcProgramPagesSum;
    struct Range r;
    int off = st->config.romsys + offsetof(struct ROMSYSDescriptor, program_pages_csum);
    uint32_t *p32 = (uint32_t *)(ih->d.u8 + off);
    struct ReportRecord *rr;
    uint32_t prog_end;

    /*
     * Read upper program page boundary from ROMSYS+0x14 (flash_top).
     * This field stores the absolute ROM end address (e.g. 0x0083FFFF for
     * VAG 256k, 0x0087FFFF for VAG 512k, 0x00837FFF for ME7.2).
     * Subtracting base_address gives the ROM-file offset.  Fallback to
     * ih->len-1 if the stored value is out of range (e.g. zeroed header).
     */
    {
        const struct ROMSYSDescriptor *rs =
            (const struct ROMSYSDescriptor *)(ih->d.u8 + st->config.romsys);
        uint32_t prog_end_abs = le32toh(rs->flash_top);
        if (prog_end_abs > st->config.base_address &&
            prog_end_abs - st->config.base_address < ih->len) {
            prog_end = prog_end_abs - st->config.base_address;
        } else {
            prog_end = ih->len - 1;  /* safe fallback */
        }
    }

    printfv(2, "%sProgram pages: 8k page first+last in 0x0000-0xFFFF and 0x20000-0x%X\n",
        vv_pad(1), prog_end);

    rr = CreateRecord(st, "page ends", off, 4);

    r.start=0x00000; r.end=0x0FFFF;
    nCalcProgramPagesSum=ProgramPageSum(st, ih, &r, rr);

    r.start=0x20000; r.end=prog_end;
    nCalcProgramPagesSum+=ProgramPageSum(st, ih, &r, rr);

    printfv(1, "%s@%06x Add=0x%06X CalcAdd=0x%06X\n", vv_lead(2), off,
        nCalcProgramPagesSum, *p32);

    st->checksums_found ++;

    /* *p32 is the stored word. stored_u32 does not convert it: on a
     * little-endian host le32toh is (x), so the raw load is the value. */
    if (stored_u32(st, "page ends", off, p32, nCalcProgramPagesSum) < 0)
        return -1;

    return 0;
}

static void run_page_ends(struct me7sum *st, const struct csum_job *job)
{
    (void)job;

    if (st->config.romsys) {
        if (st->config.romsys_header_ok)
            DoROMSYS_ProgramPages(st, &st->ih);
        else if (romsys_erased(st, &st->ih))
            printfv(2, "No ROMSYS program pages\n");
        else
            printfv(2, "Skipping ROMSYS Program Pages (header check failed)\n");
    } else {
        error("Skipping ROMSYS Program Pages.. UNDEFINED\n");
        st->errors_uncorrectable++;
    }

    DEBUG_EXIT_ROMSYS_PP;
}

CSUM_REGISTER(CSUM_PAGE_ENDS, NULL, "ROMSYS Program Pages", run_page_ends);

/* vim: set sw=4 ts=8 expandtab: */
