#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "crc32.h"
#include "endian.h"
#include "vag-csum.h"
#include "debug.h"

//
// Calculate the Bosch Motronic ME71 checksum for the given range
//
static uint32_t CalcChecksumBlk8(const struct ImageHandle *ih, const struct Range *r)
{
    uint32_t        nChecksum = 0, nIndex;

    for (nIndex = r->start; nIndex <= r->end; nIndex++) {
        nChecksum+=ih->d.u8[nIndex]; // 8 bit source, 32 bit accumulator
    }

    return nChecksum;
}

int FindMainCRCPreBlk(struct me7sum *st, const struct ImageHandle *ih)
{
    int found;
    uint32_t offset=0;
    uint32_t where=0;
    /* CRC of the short pre-block. Length is the high nibble of the
     * mov r14 immediate (ih->d.u8[where+9] >> 4).
     *   mov r12, #lo
     *   mov r13, #seg            0x80-0x8F
     *   mov r14, #len
     *   calls <varies>
     *   mov 0xF9xx, r4           store CRC low
     *   mov 0xF9xx, r5           store CRC high
     */
    //                                LL    LL                HH    HH          s
    uint8_t needle[] = {0xE6, 0xFC, 0x00, 0x00, 0xE6, 0xFD, 0x80, 0x00, 0xE0, 0x0E, 0xDA, 0x00, 0x00, 0x00, 0xF6, 0xF4};
    uint8_t   mask[] = {0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0x0f, 0xff, 0x00, 0x00, 0x00, 0xff, 0xff};

    printfv(2, "%sSearching for main data CRC pre block...\n", vv_pad(1));
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "CRC pre block", needle, mask, sizeof(needle), 1, 3, &offset, 1, &where);

    if (found==1) {
        // crc0 is reserved for pre-region
        st->config.crc[0].r.start=offset;
        st->config.crc[0].r.end=offset+(ih->d.u8[where+9]>>4)-1;    // s
        DEBUG_CRC("Found %s #%d 0x%x-0x%x (0x%x): ", "CRC pre block", 0, offset, st->config.crc[0].r.end, where);

        printfv(2, "%sOK\n", vv_pad(2));
        return 0;
    }

    if (found>1) {
        DEBUG_CRC("Too many matches (%d). CRC/csum block start find failed\n", found);
    }

    printfv(2, "%smissing\n", vv_pad(2));
    return 0;
}

/* r8/r9 already hold a pointer. Each block adds an offset, and r5 is the
 * exclusive end in that same segment. The first block has no add
 * immediate (bytes 08 80); its low half is 0.
 *   add r8, #lo              not present on the first block
 *   addc r9, #seg
 *   cmp r9, #seg
 *   jmpr cc_NE, +2
 *   cmp r8, #(end - gap - 1)
 *   mov r4, #gap
 *   mov r5, #end             exclusive
 * Returns 0 and fills st->config.crc[1..] when every match is in range.
 */
static int FindIndirectCRCBlks(struct me7sum *st, const struct ImageHandle *ih)
{
    static const uint8_t n[] = {
        0x16, 0xF9, 0x00, 0x00, 0x46, 0xF9, 0x00, 0x00, 0x3D, 0x02,
        0x46, 0xF8, 0x00, 0x00, 0x9D, 0x05, 0xE6, 0xF4, 0x00, 0x00,
        0xC4, 0x40, 0x02, 0x00, 0x0D, 0x0A, 0xE7, 0xF8, 0x00, 0x00,
        0xF7, 0xF8, 0x00, 0xF9, 0xF0, 0x48, 0xE6, 0xF5, 0x00, 0x00
    };
    static const uint8_t m[] = {
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
        0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00,
        0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00
    };
    int i, found = 0;
    uint32_t start[MAX_CRC_BLKS], end[MAX_CRC_BLKS];

    for (i = 0; i + (int)sizeof(n) < (int)ih->len; i += 2) {
        uint16_t seg, seg2, start_lo, end_lo, gap, cmpv;
        uint32_t abs_s, abs_e, fs, fe;

        i = search_image(ih, i, n, m, sizeof(n), 2);
        if (i < 0)
            break;

        if (i >= 4 && ih->d.u8[i - 4] == 0x06 && ih->d.u8[i - 3] == 0xF8)
            start_lo = le16toh(ih->d.u16[(i - 2) / 2]);
        else if (i >= 2 && ih->d.u8[i - 2] == 0x08 && ih->d.u8[i - 1] == 0x80)
            start_lo = 0;
        else
            continue;

        seg = le16toh(ih->d.u16[(i + 2) / 2]);
        seg2 = le16toh(ih->d.u16[(i + 6) / 2]);
        cmpv = le16toh(ih->d.u16[(i + 12) / 2]);
        gap = le16toh(ih->d.u16[(i + 18) / 2]);
        end_lo = le16toh(ih->d.u16[(i + 38) / 2]);
        if (seg != seg2 || end_lo <= start_lo)
            continue;
        if ((uint16_t)(end_lo - gap - 1) != cmpv)
            continue;

        abs_s = ((uint32_t)seg << 16) | start_lo;
        abs_e = ((uint32_t)seg << 16) | end_lo;
        if (abs_s < st->config.base_address || abs_e <= st->config.base_address)
            continue;
        fs = abs_s - st->config.base_address;
        fe = abs_e - 1 - st->config.base_address;
        if (fs >= ih->len || fe >= ih->len || fs > fe)
            continue;

        if (found < MAX_CRC_BLKS) {
            start[found] = fs;
            end[found] = fe;
        }
        found++;
    }

    if (found < 1 || found > MAX_CRC_BLKS)
        return -1;

    for (i = 0; i < found; i++) {
        DEBUG_CRC("Found indirect CRC/csum block #%d 0x%x-0x%x\n",
            i + 1, start[i], end[i]);
        st->config.crc[i + 1].r.start = start[i];
        st->config.crc[i + 1].r.end = end[i];
    }
    return 0;
}

int FindMainCRCBlks(struct me7sum *st, const struct ImageHandle *ih)
{
    int i, found, ret0=-1, ret1=-1;
    uint32_t offset[MAX_CRC_BLKS];
    /* Block start in r8/r9. <mem> is 0xF9xx or 0xFAxx.
     *   mov r8, #lo
     *   mov r9, #seg             0x80-0x8F
     *   mov r4, <mem>
     *   sub <mem>, 0xFF1E        0xFF1E reads as 0xFFFF
     *   mov r5, r4
     */
    //                            LL    LL                HH    HH
    uint8_t n0[] = {0xE6, 0xF8, 0x00, 0x00, 0xE6, 0xF9, 0x80, 0x00, 0xF2, 0xF4 /*, 0x00, 0x00, 0x24, 0x8F */};
    uint8_t m0[] = {0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff /*, 0x00, 0x00, 0xff, 0xff */};
    /* Length = end - (start + scale). Preceded by mov r11,#0; add r8,r10.
     *   addc r9, r11
     *   mov r4, #lo              block end
     *   mov r5, #seg
     *   sub <mem>, #step         0xF0 on the byte-sum walker; low byte varies
     *   subc r5, #0
     *   sub r4, r8
     *   subc r5, r9
     */
    //                                        LL    LL                HH    HH                step
    uint8_t n1[] = {0x10, 0x9B, 0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x80, 0x00, 0x26, 0xF4, 0xF0, 0x00};
    uint8_t m1[] = {0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff, 0x00, 0xff};

    printfv(2, "%sSearching for main data CRC/csum blocks...\n", vv_pad(1));
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "CRC/csum block starts", n0, m0, sizeof(n0), 1, 3, offset, MAX_CRC_BLKS, NULL);

    if (found>0 && found<=MAX_CRC_BLKS) {
        for (i=0;i<found;i++) {
            DEBUG_CRC("Found %s #%d at 0x%x\n", "CRC/csum block start", i+1, offset[i]);
            // crc0 is reserved for pre-region
            if (i<MAX_CRC_BLKS)
                st->config.crc[i+1].r.start=offset[i];
            ret0=0;
        }
    }

    if (!found) {
        DEBUG_CRC("CRC/csum block start find failed\n");
    } else if (found>MAX_CRC_BLKS) {
        DEBUG_CRC("Too many matches (%d). CRC/csum block start find failed\n", found);
    }

    found=FindData(st, ih, "CRC/csum block end", n1, m1, sizeof(n1), 2, 4, offset, MAX_CRC_BLKS, NULL);

    if (found>0 && found<=MAX_CRC_BLKS) {
        for (i=0;i<found;i++) {
            DEBUG_CRC("Found %s #%d at 0x%x\n", "CRC/csum block end", i+1, offset[i]);
            // crc0 is reserved for pre-region
            if (i<MAX_CRC_BLKS)
                st->config.crc[i+1].r.end=offset[i];
            ret1=0;
        }
    }

    if (!found) {
        DEBUG_CRC("CRC/csum block end find failed\n");
    } else if (found>MAX_CRC_BLKS) {
        DEBUG_CRC("Too many matches (%d). CRC/csum block end find failed\n", found);
    }

    if (ret0 && ret1 && FindIndirectCRCBlks(st, ih) == 0)
        ret0 = ret1 = 0;

    printfv(2, "%s%s\n", vv_pad(2), (ret0||ret1)?"FAIL":"OK");
    return ret0||ret1;
}

#ifdef DEBUG_CRC_MATCHING
#define MAX_CRC_OFFSETS 10
#else
#define MAX_CRC_OFFSETS MAX_CRC_BLKS
#endif
int FindMainCRCOffsets(struct me7sum *st, const struct ImageHandle *ih)
{
    int i, found;
    uint32_t offset[MAX_CRC_OFFSETS];
    /* Address of a stored CRC in r4/r5. The previous word is mov <mem>, r4.
     *   mov <mem>, r5
     *   mov r4, #lo              even
     *   mov r5, #seg             0x80-0x8F
     *   calls 0x00:xxxx          target varies
     *   mov DPP0, #0x204
     *   nop
     */
    //                                                        LL    LL                HH    HH
    uint8_t needle[] = {0xF6, 0xF5, 0x00, 0x00, 0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x80, 0x00, 0xDA, 0x00 /*, 0x00, 0x00, 0xe6, 0x00, 0x04, 0x02 */};
    uint8_t   mask[] = {0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x01, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff /*, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff */};

    printfv(2, "%sSearching for main data CRC offsets...\n", vv_pad(1));
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "CRC offset", needle, mask, sizeof(needle), 3, 5, offset, MAX_CRC_OFFSETS, NULL);

    if (found>0 && found<=MAX_CRC_OFFSETS) {
        for (i=0;i<found;i++) {
            DEBUG_CRC("Found CRC offset #%d at 0x%x\n", i+1, offset[i]);
            // crc0 is reserved for pre-region
            if (i<MAX_CRC_BLKS)
                st->config.crc[i+1].offset=offset[i];
        }
    }

    if (found!=3) {
        DEBUG_CRC("Did not find exactly 3 matches (got %d). CRC offset find failed\n", found);
        for (i=1;i<MAX_CRC_BLKS;i++) {
            st->config.crc[i].offset=0;
        }
        printfv(2, "%smissing\n", vv_pad(2));
        return -1;
    }

    /* if we found exactly 3 crc values, and region 4 exists, use region 3's crc for calcing 3+4 */
    if (st->config.crc[4].r.start && st->config.crc[4].r.end) {
        st->config.crc[4].offset=st->config.crc[3].offset;
        st->config.crc[3].offset=0;
    }

    printfv(2, "%sOK\n", vv_pad(2));
    return 0;
}

/* 8-bit accumulator. r8/r9 is the far pointer, one byte per iteration.
 *   exts r9, #1
 *   movb RL4, [r8]
 *   movbz r10, RL4
 *   mov r11, #0
 *   mov r4, [r0+#4]
 *   mov r5, [r0+#6]
 *   add r4, r10
 *   addc r5, r11
 *   mov [r0+#4], r4
 *   mov [r0+#6], r5
 *   add r8, #1
 *   addc r9, #0
 * A hit selects CalcChecksumBlk8 for the main checksum.
 */
int FindByteSum(struct me7sum *st, const struct ImageHandle *ih)
{
    static const uint8_t n[] = {
        0xDC, 0x09, 0xA9, 0x88, 0xC0, 0x8A, 0xE0, 0x0B,
        0xD4, 0x40, 0x04, 0x00, 0xD4, 0x50, 0x06, 0x00,
        0x00, 0x4A, 0x10, 0x5B, 0xC4, 0x40, 0x04, 0x00,
        0xC4, 0x50, 0x06, 0x00, 0x08, 0x81, 0x18, 0x90
    };
    int found = 0;
    int i;

    printfv(2, "%sSearching for main data byte sum...\n", vv_pad(1));

    for (i = 0; i + (int)sizeof(n) < (int)ih->len; i += 2) {
        i = search_image(ih, i, n, NULL, sizeof(n), 2);
        if (i < 0)
            break;
        found++;
    }

    if (found < 1) {
        printfv(2, "%smissing\n", vv_pad(2));
        return -1;
    }

    st->config.csm_bytesum = 1;
    printfv(2, "%sOK\n", vv_pad(2));

    return 0;
}

int FindMainCSMOffsets(struct me7sum *st, const struct ImageHandle *ih)
{
    int found;
    uint32_t offset;
    /* Address of the stored byte-checksum in r4/r5.
     * needle0 begins at movb RL6, #0.
     * needle1 begins on the #4 of the preceding movb [r0+#4], RL5
     * (E1 0A E4 A0 is the previous two words: movb RL5, #0).
     *   mov r4, #lo              even
     *   mov r5, #seg             0x80-0x8F
     *   calls 0x00:xxxx          target varies
     *   mov DPP0, #0x204
     *   nop
     */
    //                                             LL    LL                HH    HH
    uint8_t needle0[] = {0xE1, 0x0C, 0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x80, 0x00, 0xDA, 0x00 /*, 0xf0, 0xe1, 0x0c, 0xe6 */};
    uint8_t needle1[] = {0x04, 0x00, 0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x80, 0x00, 0xDA, 0x00 /*, 0xd8, 0x7e, 0xe6, 0x00 */};
    uint8_t    mask[] = {0xff, 0xff, 0xff, 0xff, 0x01, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff /*, 0xf0, 0xff, 0xff, 0xff */};

    printfv(2, "%sSearching for main data checksum offsets...\n", vv_pad(1));
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "Checksum offset", needle0, mask, sizeof(needle0), 2, 4, &offset, 1, NULL);

    if (found<1) {
        /* try alternate pattern */
        found=FindData(st, ih, "Checksum offset", needle1, mask, sizeof(needle1), 2, 4, &offset, 1, NULL);
        if (found!=1) {
            printfv(2, "%smissing\n", vv_pad(2));
            return -1;
        }
    } else if (found>1) {
        DEBUG_CRC("Did not find exactly 1 match (got %d). Checksum offset find failed\n", found);
        printfv(2, "%smissing\n", vv_pad(2));
        return -1;
    }

    DEBUG_CRC("Found checksum offset at 0x%x\n", offset);
    st->config.csm_offset=offset;
    printfv(2, "%sOK\n", vv_pad(2));
    return 0;
}

int DoMainCRCs(struct me7sum *st, struct ImageHandle *ih)
{
    int result=0;
    int i;
    uint32_t nCalcCRCSeed = 0;

    printfv(1, "%sMain CRCs:\n", vv_lead(1));
    for (i=0; i<5; i++) {
        if (st->config.crc[i].r.start && st->config.crc[i].r.end) {
            uint32_t nStart = st->config.crc[i].r.start;
            size_t nLen = st->config.crc[i].r.end - st->config.crc[i].r.start + 1;
            uint32_t nCRCAddr = st->config.crc[i].offset;
            uint32_t nCRC;
            uint32_t nCalcCRC;
            uint32_t *p32;

            nCalcCRC = crc32(nCalcCRCSeed, ih->d.u8+nStart, nLen);

            printfv(1, "%s%d) 0x%06X-0x%06X", vv_lead(2), i, st->config.crc[i].r.start, st->config.crc[i].r.end);

            if (nCRCAddr+4>ih->len) {
                {
                    struct strbuf det;
                    memset(&det, 0, sizeof(det));
                    sbprintf(&det, "ERROR CRC32 blocks address 0x%x", nCRCAddr);
                    csum_result(st, "CRC32 blocks", nCRCAddr, CSUM_UNCORRECTABLE, sbdetach(&det));
                }
            } else if (nCRCAddr) {
                struct ReportRecord *rr = CreateRecord(st, "CRC32 blocks", nCRCAddr, 3);
                AddRangeStartLength(st, rr, nStart, nLen);

                /* possibly unaligned, so we cant do tricks wtih ih->d.u32 */
                p32=(uint32_t *)(ih->d.u8 + nCRCAddr);
                nCRC=*p32;

                printfv(1, " @%05x CRC: %08X CalcCRC: %08X%s\n", nCRCAddr, nCRC, nCalcCRC, nCalcCRCSeed?"(r)":"");
                st->checksums_found ++;

                {
                    if (stored_u32(st, "CRC32 blocks", nCRCAddr, p32, nCalcCRC) < 0)
                        result|=-1;
                }
            } else {
                printfv(1, "                      CalcCRC: %08X%s\n", nCalcCRC, nCalcCRCSeed?"(r)":"   ");
            }

            if (st->config.crc[0].r.start && st->config.crc[0].r.end)
                nCalcCRCSeed=nCalcCRC;
        } else {
            DEBUG_CRC(" %d) 0x%06X-0x%06X SKIPPED\n", i,
                st->config.crc[0].r.start, st->config.crc[0].r.end);
        }
    }
    return result;
}

int DoMainCSMs(struct me7sum *st, struct ImageHandle *ih)
{
    int result=0;
    int i;
    uint32_t nCalcCSM = 0;
    uint32_t nCSMAddr = st->config.csm_offset;
    uint32_t *p32;
    uint32_t nCSM, nCSMinv;
    struct ReportRecord *rr;

    if (nCSMAddr+4>ih->len) {
        {
            struct strbuf det;
            memset(&det, 0, sizeof(det));
            sbprintf(&det, "ERROR byte sum address 0x%x", nCSMAddr);
            csum_result(st, "byte sum", nCSMAddr, CSUM_UNCORRECTABLE, sbdetach(&det));
        }
        return -1;
    }

    /* possibly unaligned, so we cant do tricks wtih ih->d.u32 */
    p32 =(uint32_t *)(ih->d.u8 + nCSMAddr);
    nCSM = p32[0];
    nCSMinv = p32[1];

    printfv(1, "%sMain Checksums:\n", vv_lead(1));
    rr = CreateRecord(st, "byte sum", nCSMAddr, 3);

    for (i=1; i<5; i++) {
        if (st->config.crc[i].r.start && st->config.crc[i].r.end) {
            AddRange(st, rr, &st->config.crc[i].r);
            printfv(1, "%s%d) 0x%06X-0x%06X", vv_lead(2), i,
                st->config.crc[i].r.start, st->config.crc[i].r.end);

            /* 8-bit accumulator. FindByteSum selects this when its loop is present;
             * the main checksum is a byte sum on images without that loop too. */
            nCalcCSM += CalcChecksumBlk8(ih, &st->config.crc[i].r);

            printfv(1, " CalcCSM: %08X\n", nCalcCSM);
        }
    }

    printfv(1, "%s@%05x CSM: %08X CalcCSM: %08X\n", vv_lead(2), nCSMAddr, nCSM, nCalcCSM);
    st->checksums_found ++;

    if (nCalcCSM != nCSM) {
        {
            int rc = stored_u32(st, "byte sum", nCSMAddr, p32, nCalcCSM);
            if (rc < 0)
                result|=-1;
            else if (rc > 0)
                p32[1] = ~nCalcCSM;
        }
    } else if (nCSM != ~nCSMinv) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(&det, "WARNING byte sum @%x inverse %08X != %08X",
            nCSMAddr, nCSMinv, ~nCSM);
        st->errors_found++;
        if (st->config.readonly) {
            csum_result(st, "byte sum", nCSMAddr, CSUM_MISMATCH, sbdetach(&det));
            result|=-1;
        } else {
            p32[1] = ~nCSM;
            st->errors_corrected++;
            csum_result(st, "byte sum", nCSMAddr, CSUM_CORRECTED, sbdetach(&det));
        }
    } else {
        csum_result(st, "byte sum", nCSMAddr, CSUM_MATCH, NULL);
    }
    return result;
}

int FindMainProgramOffset(struct me7sum *st, const struct ImageHandle *ih)
{
    int i, found=0, offset=0;
    uint32_t needle[4];
    uint32_t mask[4];

    printfv(2, "%sSearching for main program checksum..\n", vv_pad(1));
    DEBUG_FLUSH_MAIN;

    needle[0]=htole32(st->config.base_address);         /* 0x000000 */
    needle[1]=htole32(st->config.base_address+0x0fbff); /* 0x00fbff */
    needle[2]=htole32(st->config.base_address+0x20000); /* 0x020000 */
    needle[3]=htole32(st->config.base_address+0xf00ff); /* 0x07ffff 512k flash
                                                       0x0febff oddball?
                                                       0x0fffff 1M flash */
    mask[0]=htole32(0xffffffff);
    mask[1]=htole32(0xffffffff);
    mask[2]=htole32(0xffffffff);
    mask[3]=htole32(0xfff700ff);

    for (i=0;i+sizeof(needle)<ih->len;i+=2) {
        i=search_image(ih, i, needle, mask, sizeof(needle), 2);
        if (i<0) break;
        DEBUG_MAIN("Found possible main block descriptor at 0x%x\n", i);
        offset=i;
        found++;
    }

    if (found==1) {
        DEBUG_MAIN("Found main block descriptor at 0x%x\n", offset);
        st->config.main_checksum_offset=offset;
        printfv(2, "%sOK\n", vv_pad(2));
        return 0;
    } else if (found>1) {
        DEBUG_MAIN("Found %d main block descriptor matches\n", found);
    }

    printfv(2, "%sFAIL\n", vv_pad(2));
    return -1;
}

int main_program_absent(const struct ImageHandle *ih)
{
    const uint8_t *p;
    uint16_t mark;

    if (ih->len<0x20) return 0;

    p=ih->d.u8+ih->len-0x20;

    if (bytecmp(p, 0xff, 0x1e)!=0) return 0;

    memcpy(&mark, p+0x1e, sizeof(mark));

    return le16toh(mark)==0xA5A5;
}

int FindMainProgramFinal(struct me7sum *st, const struct ImageHandle *ih)
{
    int offset=ih->len-0x20;
    struct ChecksumPair *csum = (struct ChecksumPair *)(ih->d.u8+offset);

    if (csum->v == ~csum->iv) {
        DEBUG_MAIN("Found main csum at 0x%x\n", offset);
        st->config.main_checksum_final=offset;
        return 0;
    }

    return -1;
}

//
// Reads the main checksum for the whole ROM
//
int DoMainProgramCSM(struct me7sum *st, struct ImageHandle *ih)
{
    int errors=0;
    struct Range r[2];
    struct ChecksumPair csum;
    uint32_t nCsumAddr = st->config.main_checksum_final;
    uint32_t nCalcChksum;
    uint32_t nCalcChksum2;
    int inside=0;

    struct ReportRecord *rr = CreateRecord(st, "main program word sum", nCsumAddr, 8);

    printfv(1, "%sROM Checksum Block Offset Table @%05x [16 bytes]:\n",
        vv_lead(1), st->config.main_checksum_offset);

    // C16x processors are little endian
    // copy from (le) buffer into our descriptor
    memcpy_from_le32(r, ih->d.u8+st->config.main_checksum_offset, sizeof(r));

    if (NormalizeRange(st, ih, r) || NormalizeRange(st, ih, r+1) ||
        r[0].start==0xffffffff || r[1].start==0xffffffff) {
        {
            struct strbuf det;
            memset(&det, 0, sizeof(det));
            sbprintf(&det, "ERROR main program word sum descriptor");
            csum_result(st, "main program word sum", nCsumAddr, CSUM_UNCORRECTABLE, sbdetach(&det));
        }
        st->errors_uncorrectable++;
        return -1;
    }

    // block 1. The hole before block 2 is skipped, so it stays unregistered.
    nCalcChksum = CalcChecksumBlk16(ih, &r[0]);
    printfv(1, "%s1) 0x%06X-0x%06X CalcChk: %08X\n", vv_lead(2), r[0].start, r[0].end, nCalcChksum);
    AddRange(st, rr, &r[0]);

    if (r[0].end + 1 != r[1].start) {
        struct Range sr={};
        uint32_t ss, sc;
        sr.start = r[0].end+1;
        sr.end = r[1].start-1;
        ss = CalcChecksumBlk16(ih, &sr);
        sc = crc32(0, ih->d.u8+sr.start, sr.end-sr.start+1);
        printfv(1, "%s0x%06X-0x%06X CalcChk: %08X CalcCRC: %08X SKIPPED\n",
            Verbose >= 2 ? vv_pad(3) : "    ", sr.start, sr.end, ss, sc);
    }

    // C16x processors are little endian
    // copy from (le) buffer
    memcpy_from_le32(&csum, ih->d.u8+nCsumAddr, sizeof(csum));

    // block 2
    /* test if checksum is inside block, if so, mark it */
    if (nCsumAddr+8 >= r[1].start && nCsumAddr <= r[1].end) inside++;

    AddRange(st, rr, &r[1]);
    nCalcChksum2 = word_sum_subst(ih, &r[1],
        (volatile struct ChecksumPair *)(ih->d.u8 + nCsumAddr), inside);

    nCalcChksum += nCalcChksum2;

    printfv(1, "%s2) 0x%06X-0x%06X CalcChk: %08X\n", vv_lead(2), r[1].start, r[1].end,
        nCalcChksum);

    printfv(1, "%s@%05x Chk: %08X CalcChk: %08X\n", vv_lead(2), nCsumAddr, csum.v, nCalcChksum);
    st->checksums_found ++;
    if (csum.v != nCalcChksum) { errors++; }

    if (csum.iv != ~csum.v) { errors++; }

    if (!errors) {
        printfv(2, "%sOK%s\n", vv_pad(2), inside?" (i)":"");
        csum_result(st, "main program word sum", nCsumAddr, CSUM_MATCH, NULL);
        return 0;
    }

    st->errors_found+=errors;

    if (st->config.readonly) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        if (csum.iv != ~csum.v) {
            sbprintf(&det, "WARNING main program word sum @%x inverse %08X != %08X",
                nCsumAddr, csum.iv, ~csum.iv);
            if (inside)
                sbprintf(&det, " WARNING checksum offset %x inside 0x%x-0x%x",
                    nCsumAddr, r[1].start, r[1].end);
        }
        csum_result(st, "main program word sum", nCsumAddr, CSUM_MISMATCH, sbdetach(&det));
        return -1;
    }

    csum.v = nCalcChksum;
    csum.iv = ~nCalcChksum;

    memcpy_to_le32(ih->d.u8+nCsumAddr, &csum, sizeof(csum));

    st->errors_corrected+=errors;
    csum_result(st, "main program word sum", nCsumAddr, CSUM_CORRECTED, NULL);
    return 0;
}

static void run_main_data(struct me7sum *st, const struct csum_job *job)
{
    (void)job;

    FindMainCRCPreBlk(st, &st->ih);
    FindMainCRCBlks(st, &st->ih);
    /* crc0 and crc4 have no stored offset of their own. */
    FindMainCRCOffsets(st, &st->ih);
    FindMainCSMOffsets(st, &st->ih);

    if (st->config.csm_offset && !st->config.csm_bytesum)
        FindByteSum(st, &st->ih);               /* 8-bit accumulator loop */

    if (st->config.crc[1].r.start && st->config.crc[1].r.end &&
        (st->config.crc[1].offset || st->config.csm_offset)) {
        if (Verbose > 0 && st->config.csm_offset) {
            if (st->config.crc[1].offset) {
                printf(" %s has both main CRC and checksum offsets!\n",
                    st->ih.filename);
            } else {
                warn("%s has no main CRC offset(s) but does have a main checksum offset!\n",
                    st->ih.filename);
                DoMainCRCs(st, &st->ih);
            }
        }

        /* Note: both CRC and checksum are possible! */
        if (st->config.crc[1].offset)
            DoMainCRCs(st, &st->ih);

        if (st->config.csm_offset)
            DoMainCSMs(st, &st->ih);
    } else {
        error("Skipping Main Data checksums ... UNDEFINED\n");
#ifdef DEBUG_CRC_MATCHING
        DoMainCRCs(st, &st->ih);
        DoMainCSMs(st, &st->ih);
#endif
        st->errors_uncorrectable++;
    }

    DEBUG_EXIT_CRC;
}

CSUM_REGISTER(CSUM_MAIN_DATA, "Reading", "Main Data CRC/Checksums", run_main_data);

static void run_main_program(struct me7sum *st, const struct csum_job *job)
{
    (void)job;

    FindMainProgramOffset(st, &st->ih);
    FindMainProgramFinal(st, &st->ih);

    if (st->config.main_checksum_offset && st->config.main_checksum_final)
        DoMainProgramCSM(st, &st->ih);
    else if (main_program_absent(&st->ih))
        printfv(2, "%sabsent\n", vv_pad(2));
    else {
        error("Skipping Main Program Checksums.. UNDEFINED\n");
        st->errors_uncorrectable++;
    }

    DEBUG_EXIT_MAIN;
}

CSUM_REGISTER(CSUM_MAIN_PROGRAM, "Reading", "Main Program Checksums", run_main_program);

/* vim: set sw=4 ts=8 expandtab: */
