#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "endian.h"
#include "vag-me74.h"
#include "debug.h"

#if 0
static int sbprintdesc(struct strbuf *buf, const struct MultipointDescriptor *d)
{
    int ret=sbprintf(buf, " ");
    ret+=sbhexdump(buf, d, sizeof(*d));
    ret+=sbprintf(buf, "\n");
    ret+=sbprintf(buf, " %x-%x %x %x\n", d->r.start, d->r.end, d->csum.v, d->csum.iv);
    return ret;
}
#endif

#ifdef CHECK_BOOTROM_MP
/* returns 0 if desc[0] and [1] not in bootrom */
/* returns 1 if desc[0] and [1] are in bootrom, updates ih->bootrom_whitelist if whitelisted */
/* returns -1 if not in whitelist AND does not match next pair of non-bootrom descriptors */
int check_whitelist(struct me7sum *st, struct ImageHandle *ih, uint32_t addr)
{
    struct MultipointDescriptor desc[4];
    /* Check for hardcoded bootrom csums... if there, treat as ok */
    static const uint32_t whitelist[][2] = {{0x0fa0f5cf, 0x0f4716b3},
                                            {0x0e59d5c8, 0x1077fb35}};
    int i;

    for (i=0;i<4;i++)
        memcpy_from_le32(desc+i, ih->d.u8+addr+st->config.multipoint_desc_len*i,
            sizeof(struct MultipointDescriptor));

    for (i=0;i<2;i++) {
        if (desc[i].r.start>=desc[i].r.end) return 0;
        if (desc[i].r.start>=st->config.base_address) return 0;
        if (desc[i].r.end>=st->config.base_address) return 0;
    }

    if (desc[0].r.start!=0 || desc[0].r.end!=0x3fff) return 0;
    if (desc[1].r.start!=0x4000 || desc[1].r.end!=0x7fff) return 0;

    for (i=0;i<2;i++) {
        if (desc[0].csum.v==~desc[0].csum.iv &&
            desc[1].csum.v==~desc[1].csum.iv &&
            whitelist[i][0]==desc[0].csum.v &&
            whitelist[i][1]==desc[1].csum.v) {
            ih->bootrom_whitelist=1;
            return 1;
        }
    }

    if ((desc[0].csum.v != desc[2].csum.v) ||
        (desc[1].csum.v != desc[3].csum.v) ||
        (desc[0].csum.iv != desc[2].csum.iv) ||
        (desc[1].csum.iv != desc[3].csum.iv)) {
        {
            struct strbuf det;
            memset(&det, 0, sizeof(det));
            sbprintf(&det, "ERROR bootrom multipoint descriptors disagree");
            csum_result(st, "multipoint word sum", 0, CSUM_UNCORRECTABLE, sbdetach(&det));
        }
        st->errors_uncorrectable++;
        return -1;
    }

    return 1;
}
#endif

uint32_t CalcChecksumBlk16(const struct ImageHandle *ih, const struct Range *r)
{
    uint32_t        nChecksum = 0, nIndex;

    for (nIndex = r->start/2; nIndex <= r->end/2; nIndex++) {
        nChecksum+=le16toh(ih->d.u16[nIndex]);
    }

    return nChecksum;
}

/* A word sum whose pair sits inside the range substitutes the inverse so
 * those bytes cancel, then restores them. The caller writes the real pair. */
uint32_t word_sum_subst(const struct ImageHandle *ih, const struct Range *r,
    volatile struct ChecksumPair *pair, int inside)
{
    uint32_t sum, saved;

    if (!(inside && pair->iv != ~pair->v))
        return CalcChecksumBlk16(ih, r);
    saved = pair->iv;
    pair->iv = ~pair->v;
    sum = CalcChecksumBlk16(ih, r);
    pair->iv = saved;
    return sum;
}

int NormalizeRange(struct me7sum *st, const struct ImageHandle *ih, struct Range *r)
{
    // special case: leave end markers alone
    if (r->start==0xffffffff && r->end==0xffffffff) return 0;

    // We are only reading the ROM. Therefore the start address must be
    // after st->config.base_address. Ignore addresses lower than this and
    // remove the offset for addresses we're interested in.
    if (r->start < st->config.base_address || r->end < st->config.base_address) {
        // The checksum block is outside our range
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(&det, "ERROR range 0x%x-0x%x is below base 0x%x",
            r->start, r->end, st->config.base_address);
        csum_result(st, "range", r->start, CSUM_UNCORRECTABLE, sbdetach(&det));
        return -1;
    }

    r->start -= st->config.base_address;
    r->end   -= st->config.base_address;

    if (r->start>r->end) {
        // start is after end!
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(&det, "ERROR range start 0x%x is after end 0x%x", r->start, r->end);
        csum_result(st, "range", r->start, CSUM_UNCORRECTABLE, sbdetach(&det));
        return -1;
    }

    if (r->start>=ih->len || r->end>=ih->len) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(&det, "ERROR range 0x%x-0x%x is past file length 0x%x",
            r->start, r->end, (int)ih->len);
        csum_result(st, "range", r->start, CSUM_UNCORRECTABLE, sbdetach(&det));
        return -1;
    }

    return 0;
}

int FindROMSYS(struct me7sum *st, const struct ImageHandle *ih)
{
    /* autodetect? */
    /* verify stuff is in range? */
    st->config.romsys=0x8000;
    return 0;
}

/*
 * Require the layout DoROMSYS_* hardcodes, and a flash top that matches the
 * file length. One uncorrectable error covers every disagreeing word.
 * Returns 0 and sets st->config.romsys_header_ok on success.
 */
static int CheckROMSYSHeader(struct me7sum *st, const struct ImageHandle *ih, const struct ROMSYSDescriptor *desc)
{
    int ok = 1;
    struct strbuf det;

    st->config.romsys_header_ok = 0;
    memset(&det, 0, sizeof(det));

    if (desc->sections_off != ROMSYS_SECTIONS_OFF) {
        sbprintf(&det, "ERROR ROMSYS sections offset 0x%08X, expected 0x%08X\n",
            desc->sections_off, ROMSYS_SECTIONS_OFF);
        ok = 0;
    }
    if (desc->checksums_off != ROMSYS_CHECKSUMS_OFF) {
        sbprintf(&det, "ERROR ROMSYS checksums offset 0x%08X, expected 0x%08X\n",
            desc->checksums_off, ROMSYS_CHECKSUMS_OFF);
        ok = 0;
    }

    {
        uint32_t expect = st->config.expect_top;

        if (!expect) {
            if (ih->len == 512 * 1024)
                expect = ROMSYS_TOP_512K;
            else if (ih->len == 1024 * 1024)
                expect = ROMSYS_TOP_1MB;
            else {
                sbprintf(&det, "ERROR ROMSYS file length %u is not 512KB or 1MB\n",
                    (unsigned)ih->len);
                ok = 0;
            }
        }
        if (ok && ((st->config.expect_len && ih->len != st->config.expect_len) ||
            desc->flash_top != expect)) {
            sbprintf(&det, "ERROR ROMSYS flash top 0x%08X (file %u bytes), expected 0x%08X\n",
                desc->flash_top, (unsigned)ih->len, expect);
            ok = 0;
        }
    }

    if (!ok) {
        st->errors_uncorrectable++;
        csum_result(st, "ROMSYS", st->config.romsys, CSUM_UNCORRECTABLE, sbdetach(&det));
        return -1;
    }
    sbfree(&det);

    st->config.romsys_header_ok = 1;
    return 0;
}

static int DoROMSYS_Startup(struct me7sum *st, struct ImageHandle *ih, const struct ROMSYSDescriptor *desc)
{
    uint16_t *r16[2];
    uint32_t nCalcStartupSum;
    int off = st->config.romsys + offsetof(struct ROMSYSDescriptor, startup_sum);

    struct ReportRecord *rr = CreateRecord(st, "startup word pair", off, 3);
    AddRangeStartLength(st, rr, 0x8000, 2);
    AddRangeStartLength(st, rr, 0xFFFE, 2);

    r16[0]=(uint16_t *)(ih->d.u8 + 0x8000);
    r16[1]=(uint16_t *)(ih->d.u8 + 0xFFFE);
    nCalcStartupSum = le16toh(*r16[0])+le16toh(*r16[1]);

    printfv(2, "%sStartup section: word[0x008000]+word[0x00FFFE]\n", vv_pad(1));
    printfv(1, "%s@%05x Add=0x%08X CalcAdd=0x%08X\n", vv_lead(2), off,
        nCalcStartupSum, desc->startup_sum);

    st->checksums_found ++;

    {
        int rc = stored_u32(st, "startup word pair", off,
            (uint32_t *)(ih->d.u8 + off), nCalcStartupSum);
        if (rc < 0)
            return -1;
    }

    return 0;
}

static int DoROMSYS_ParamPage(struct me7sum *st, struct ImageHandle *ih, struct ROMSYSDescriptor *desc)
{
    uint16_t *r16[2];
    uint32_t *p32;
    int off;
    uint32_t nAllParamSum, nCalcAllParamSum;

    struct ReportRecord *rr;

    if (desc->all_param_sum_p<st->config.base_address ||
        desc->all_param_sum_p-st->config.base_address>=ih->len) {
        {
            struct strbuf det;
            memset(&det, 0, sizeof(det));
            sbprintf(&det, "ERROR param page address 0x%x", desc->all_param_sum_p);
            csum_result(st, "param page word pair", 0, CSUM_UNCORRECTABLE, sbdetach(&det));
        }
        return -1;
    }

    off = desc->all_param_sum_p-st->config.base_address;
    rr = CreateRecord(st, "param page word pair", off, 4);

    p32 = (uint32_t *)(ih->d.u8 + off);
    nAllParamSum=*p32;

    NormalizeRange(st, ih, &desc->all_param);

    AddRangeStartLength(st, rr, desc->all_param.start, 2);
    AddRangeStartLength(st, rr, desc->all_param.end, 2);

    r16[0]=(uint16_t *)(ih->d.u8 + desc->all_param.start);
    r16[1]=(uint16_t *)(ih->d.u8 + desc->all_param.end);
    nCalcAllParamSum = le16toh(*r16[0])+le16toh(*r16[1]);

    printfv(2, "%sAll param page: word[0x%06X]+word[0x%06X]\n", vv_pad(1),
        desc->all_param.start, desc->all_param.end);
    printfv(1, "%s@%06x Add=0x%06X CalcAdd=0x%06X\n", vv_lead(2), off,
        nAllParamSum, nCalcAllParamSum);

    st->checksums_found ++;

    {
        int rc = stored_u32(st, "param page word pair", off, p32, nCalcAllParamSum);
        if (rc < 0)
            return -1;
    }

    return 0;
}

int romsys_erased(struct me7sum *st, const struct ImageHandle *ih)
{
    if (!st->config.romsys || st->config.romsys+sizeof(struct ROMSYSDescriptor)>ih->len)
        return 0;

    return bytecmp(ih->d.u8+st->config.romsys, 0xff, sizeof(struct ROMSYSDescriptor))==0;
}

int DoROMSYS(struct me7sum *st, struct ImageHandle *ih)
{
    struct ROMSYSDescriptor desc;
    int result = 0;

    if (ih->d.u16[0]==0) {
        {
            struct strbuf det;
            memset(&det, 0, sizeof(det));
            sbprintf(&det, "ERROR first word is zero");
            csum_result(st, "ROMSYS", 0, CSUM_UNCORRECTABLE, sbdetach(&det));
        }
        st->errors_uncorrectable++;
    }

    memcpy_from_le32(&desc, ih->d.u8+st->config.romsys, sizeof(desc));

    if (romsys_erased(st, ih)) {
        printfv(2, "%sNo ROMSYS block\n", vv_pad(1));
        return 0;
    }

    DEBUG_ROMSYS("00 0x%08X 0x%08X sections 0x%08X checksums 0x%08X\n",
        desc.res00_07[0], desc.res00_07[1],
        desc.sections_off, desc.checksums_off);

    DEBUG_ROMSYS("allparam csum @0x%08X\n", desc.all_param_sum_p);

    DEBUG_ROMSYS("flash top 0x%08X 0x%08X 0x%08X\n",
        desc.flash_top, desc.res18_1F[0],
        desc.res18_1F[1]);

    DEBUG_ROMSYS("20 0x%08X 0x%08X 0x%08X 0x%08X\n",
        desc.res20_2F[0], desc.res20_2F[1],
        desc.res20_2F[2], desc.res20_2F[3]);

    DEBUG_ROMSYS("allparam first/last: 0x%08X, 0x%08X\n",
        desc.all_param.start, desc.all_param.end);

    DEBUG_ROMSYS("startup_sum %08X\n", desc.startup_sum);

    DEBUG_ROMSYS("program_pages_csum %08X\n", desc.program_pages_csum);

    if (CheckROMSYSHeader(st, ih, &desc))
        return -1;

    result |= DoROMSYS_Startup(st, ih, &desc);
    result |= DoROMSYS_ParamPage(st, ih, &desc);

    return result;
}

/* which=0 needle is base+0x24000, which is also the outer background block. */
static int IsBgChecksumBlk(struct me7sum *st, const struct ImageHandle *ih, uint32_t off)
{
    uint32_t offs[BG_CSUM_MAX];
    int n, k;

    n = FindBgChecksums(st, ih, offs, BG_CSUM_MAX);
    for (k = 0; k < n; k++)
        if (offs[k] == off)
            return 1;
    return 0;
}

/* which=0: MP block #1 */
/* which=1: MP block #2 */
int FindChecksumBlks(struct me7sum *st, const struct ImageHandle *ih, int which, int endmark)
{
    int i, found=0, offset=0;
    uint32_t needle[2];
    int size=0;

    printfv(2, "%sSearching for multipoint block descriptor #%d...\n",
        vv_pad(1), which+1);
    DEBUG_FLUSH_MULTIPOINT;

    if (which==0) {
        needle[0]=htole32(st->config.base_address+0x24000);
        /* actually, mp #1 isn't allowed to match this,
           its in mp #2 */
        needle[1]=htole32(st->config.base_address+0x27fff);
        size=4;
    } else {
#ifdef CHECK_BOOTROM_MP
        needle[0]=htole32(0);
        needle[1]=htole32(0x3fff);
#else
        needle[0]=htole32(st->config.base_address);
        needle[1]=htole32(st->config.base_address+0x3fff);
#endif
        size=8;
    }

    for (i=0x10000;i+st->config.multipoint_desc_len<ih->len;i+=2) {
        DEBUG_MULTIPOINT("%d: Searching starting at 0x%d\n", which+1, i);
        i=search_image(ih, i, needle, NULL, size, 2);
        if (i<0) break;
        else {
            struct MultipointDescriptor *desc =
                (struct MultipointDescriptor *)(ih->d.u8+i);

            /* for mp block 1, don't be picky about inv */
            if ((which==0) || desc->csum.v==~desc->csum.iv) {
                /* outer BG block starts at base+0x24000; it is not MP table 1 */
                if (which==0 && IsBgChecksumBlk(st, ih, (uint32_t)i))
                    continue;
                /* make sure we don't match the mp #2 when looking for #1 */
                if (which || desc->r.end != needle[1]) {
                    DEBUG_MULTIPOINT("%d: Found possible multipoint descriptor #%d at 0x%x\n",
                        which+1, found+1, i);
                    DEBUG_MULTIPOINT("0x%x-0x%x\n", desc->r.start, desc->r.end);
                    offset=i;
                    found++;
                }
            }
        }
    }

    if (found==1) {
        /* test next block to make sure it looks reasonable */
        struct MultipointDescriptor *desc =
            (struct MultipointDescriptor *)(ih->d.u8+offset+st->config.multipoint_desc_len);

        /* for mp block 1, don't be picky about inv */
        if ((which==0) || desc->csum.v==~desc->csum.iv) {
            DEBUG_MULTIPOINT("Found descriptor #%d at 0x%x\n", which+1,
                offset);
            st->config.multipoint_block_start[which]=offset;
            printfv(2, "%sOK\n", vv_pad(2));
            return 0;
        }
    }

    /* Block 1 is two descriptors then an end marker. The first range starts
     * at base+0x34000. Block 2 also has a descriptor with that start, so the
     * end marker is what makes this the table. */
    if (endmark && which == 0) {
        uint32_t want = st->config.base_address + 0x34000;
        int hits = 0, hit = 0;
        int span = 3 * (int)st->config.multipoint_desc_len;

        for (i = 0x10000; i + span <= (int)ih->len; i += 2) {
            struct MultipointDescriptor d, next, end;

            memcpy_from_le32(&d, ih->d.u8 + i, sizeof(d));
            if (d.r.start != want || d.csum.v != ~d.csum.iv)
                continue;
            memcpy_from_le32(&next, ih->d.u8 + i + st->config.multipoint_desc_len, sizeof(next));
            if (next.csum.v != ~next.csum.iv)
                continue;
            memcpy_from_le32(&end, ih->d.u8 + i + 2 * st->config.multipoint_desc_len, sizeof(end));
            if (end.r.start != 0xffffffffu || end.r.end != 0xffffffffu)
                continue;
            hit = i;
            hits++;
        }
        if (hits == 1) {
            st->config.multipoint_block_start[which] = hit;
            printfv(2, "%sOK\n", vv_pad(2));
            return 0;
        }
    }

    printfv(2, "%s%s", vv_pad(2), which==0?"missing\n":"FAIL\n");
    return -1;
}

static int MP_callback(void *data, struct ReportRecord *rr)
{
    struct me7sum *st = data;
    struct ChecksumPair *pcsum, csum;
    struct ImageHandle *ih = &st->ih;
    uint32_t nCalcChksum = 0;
    struct RangeList *rl;
    struct Range full={0xffffffff,0};

    /* assume we already corrected v vs iv */
    list_for_each_entry(rl, &rr->data.list, list) {
        if (rl->r.start<full.start) full.start=rl->r.start;
        if (rl->r.end>full.end) full.end=rl->r.end;
        nCalcChksum += CalcChecksumBlk16(ih, &rl->r);
    }

    pcsum=(struct ChecksumPair *)(ih->d.u8+rr->checksum.start);
    memcpy_from_le32(&csum, pcsum, sizeof(csum));
    if (csum.v != nCalcChksum) {
        st->errors_found++;
        csum.v = nCalcChksum;
        csum.iv = ~nCalcChksum;
        if (st->config.readonly) {
            csum_result(st, rr->name, rr->checksum.start, CSUM_MISMATCH, NULL);
        } else {
            memcpy_to_le32(pcsum, &csum, sizeof(csum));
            st->errors_corrected++;
            csum_result(st, rr->name, rr->checksum.start, CSUM_CORRECTED, NULL);
        }
        if (st->nresult)
            st->result[st->nresult - 1].recheck = 1;
    } else {
        printfv(1, "    <%x>  0x%06X-0x%06X Chk: %08X CalcChk: %08X OK (recheck)\n",
            rr->checksum.start-8, full.start, full.end, csum.v, nCalcChksum);
    }

    return 0;
}


// Reads the individual checksum blocks that start at nStartBlk
// -2 for ignored bootrom block
// -1 for error
//  0 for no error
//  1 for last block
int DoChecksumBlk(struct me7sum *st, struct ImageHandle *ih, uint32_t nStartBlk, struct strbuf *buf, int bootrom, const char *name)
{
    // read the ROM byte by byte to make this code endian independant
    // C16x processors are little endian
    struct MultipointDescriptor desc;
    struct MultipointDescriptor *pDesc;
    uint32_t nCsumAddr, nCalcChksum;
    int errors=0;
    int inside=0;

    sbprintf(buf, "<%05x> ", nStartBlk);

    if (nStartBlk + sizeof(desc) >= ih->len) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(&det, "ERROR multipoint descriptor 0x%x is past file length %ld",
            nStartBlk, (long)ih->len);
        st->errors_uncorrectable++;
        csum_result(st, name, nStartBlk, CSUM_UNCORRECTABLE, sbdetach(&det));
        return -1;
    }

    nCsumAddr = nStartBlk + offsetof(struct MultipointDescriptor, csum.v);

    // C16x processors are little endian
    // copy from (le) buffer into our descriptor
    memcpy_from_le32(&desc, ih->d.u8+nStartBlk, sizeof(desc));

    /* A range below the ROM base is internal flash, which this file does not hold.
     * Bootrom descriptors are file offsets and stay in the check below. */
    if (!bootrom && desc.r.start!=0xffffffff &&
        desc.r.start<st->config.base_address && desc.r.end<st->config.base_address) {
        if (desc.csum.v != ~desc.csum.iv) {
            sbprintf(buf, " 0x%08X-0x%08X outside image, bad complement\n",
                desc.r.start, desc.r.end);
            st->errors_uncorrectable++;
            return -1;
        }
        sbprintf(buf, " 0x%08X-0x%08X outside image\n", desc.r.start, desc.r.end);
        return 0;
    }

    if (!bootrom) {
        if (NormalizeRange(st, ih, &desc.r)) {
            st->errors_uncorrectable++;
            return -1;
        }
    }

    /*
    if (Verbose>2) {
        sbprintf(buf, "\n");
        sbprintdesc(buf, &desc);
    }
    */

    sbprintf(buf, " 0x%06X-0x%06X ", desc.r.start, desc.r.end);

    if (desc.r.start==0xffffffff) {
        sbprintf(buf, " END\n");
        return 1;       // end of blks
    }

    sbprintf(buf, "Chk: %08X", desc.csum.v);

    /* test if checksum is inside block, if so, mark it */
    if (nCsumAddr+8 >= desc.r.start && nCsumAddr <= desc.r.end) inside++;

    if (bootrom && ih->bootrom_whitelist) {
        /* whitelisted */
        nCalcChksum = desc.csum.v;
        sbprintf(buf, " Boot: (whitelisted)");
    } else {
        struct ReportRecord *rr = CreateRecord(st, name, nCsumAddr, sizeof(desc.csum));
        rr->callback = MP_callback;
        rr->cb_data = st;
        AddRange(st, rr, &desc.r);

        /*
         * Empty blocks: start == end signals an empty
         * descriptor slot whose stored checksum is always 0x00000000 and
         * inv is 0xFFFFFFFF.  CalcChecksumBlk16 over a single-word range
         * would return that word's value (non-zero), so we must short-circuit.
         */
        if (desc.r.start == desc.r.end)
            nCalcChksum = 0;
        else
            nCalcChksum = word_sum_subst(ih, &desc.r,
                (volatile struct ChecksumPair *)(ih->d.u8 + nCsumAddr), inside);

        sbprintf(buf, " CalcChk: %08X", nCalcChksum);
        st->checksums_found ++;

        if (desc.csum.v != nCalcChksum) { errors++; }
    }

    if (desc.csum.iv != ~desc.csum.v) { errors++; }

    if (!errors) {
        sbprintf(buf, " OK%s\n", inside?" (i)":"");
        csum_result(st, name, nCsumAddr, CSUM_MATCH, NULL);
        return bootrom?-2:0;
    }

    st->errors_found+=errors;

    if (st->config.readonly) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(buf, " ** NOT OK **\n");
        if (desc.csum.iv != ~desc.csum.v) {
            sbprintf(&det, "WARNING %s @%x inverse %08X != %08X",
                name, nCsumAddr, desc.csum.iv, ~desc.csum.v);
            sbprintf(buf, "%26s%08X!=%08X, ChkInv: %08X ** NOT OK **\n",
                "", desc.csum.v, ~desc.csum.iv, desc.csum.iv);
            if (inside) {
                sbprintf(&det, " WARNING checksum offset %x inside 0x%x-0x%x",
                    nCsumAddr, desc.r.start, desc.r.end);
                sbprintf(buf, "*** WARNING! Checksum offset %x inside block 0x%x-0x%x!\n",
                    nCsumAddr, desc.r.start, desc.r.end);
            }
        }
        csum_result(st, name, nCsumAddr, CSUM_MISMATCH, sbdetach(&det));
        return -1;
    }

    desc.csum.v = nCalcChksum;
    desc.csum.iv = ~nCalcChksum;
    pDesc=(struct MultipointDescriptor *)(ih->d.u8+nStartBlk);
    memcpy_to_le32(&pDesc->csum, &desc.csum, sizeof(desc.csum));

    sbprintf(buf, " ** FIXED **\n");
    st->errors_corrected+=errors;
    csum_result(st, name, nCsumAddr, CSUM_CORRECTED, NULL);
    return 0;
}

static void run_romsys(struct me7sum *st, const struct csum_job *job)
{
    (void)job;

    if (st->config.romsys==0)
        FindROMSYS(st, &st->ih);

    if (st->config.romsys)
        DoROMSYS(st, &st->ih);
    else {
        error("Skipping ROMSYS.. UNDEFINED\n");
        st->errors_uncorrectable++;
    }

    DEBUG_EXIT_ROMSYS;
}

CSUM_REGISTER(CSUM_ROMSYS, "Reading", "ROMSYS", run_romsys);

static void run_multipoint(struct me7sum *st, const struct csum_job *job)
{
    int i;

    for (i=0;i<2;i++) {
        FindChecksumBlks(st, &st->ih, i, job->endmark);

        if (st->config.multipoint_block_start[i]) {
            int iTemp;
            int bootrom=0;
            int printed_dots=0;

#ifdef CHECK_BOOTROM_MP
            /* Only check for whitelist in main multipoint block */
            if (i==1)
                bootrom = check_whitelist(st, &st->ih, st->config.multipoint_block_start[i]);
#endif

            /* Images with 2+64 main MP descriptors do not have an end marker */
            for (iTemp=0; iTemp<job->max_desc; iTemp++) {
                int result=0;
                struct strbuf buf;

                if (iTemp>1) bootrom=0;

                memset(&buf, 0, sizeof(buf));
                sbprintf(&buf, "%2d) ",iTemp+1);
                result = DoChecksumBlk(st, &st->ih,
                    st->config.multipoint_block_start[i]+(st->config.multipoint_desc_len*iTemp),
                    &buf, bootrom, "multipoint word sum");
                if (buf.pbuf) {
                    if (Verbose >= 2 && (iTemp<3 || result<0 || iTemp>MAX_MP_BLOCK_LEN-4)) {
                        printfv(2, "%s%s", vv_pad(2), buf.pbuf);
                        printed_dots=0;
                    }
                    else if (Verbose >= 2 && !printed_dots) {
                        printed_dots=1;
                        printfv(2, "%s..........\n", vv_pad(2));
                    }
                    free (buf.pbuf);
                }

                if (result == 1) { break; } /* end of blocks */
            }
            printfv(1, "%sMultipoint #%d: [%d blocks x <16> = %d bytes]\n",
                vv_lead(1), i+1, iTemp, iTemp*16);
        } else if (i!=0 || job->block0_required) {
            error("Skipping Multipoint Checksum Block... UNDEFINED\n");
            st->errors_uncorrectable++;
        }
    }

    DEBUG_EXIT_MULTIPOINT;
}

CSUM_REGISTER(CSUM_MULTIPOINT, "Reading", "Multipoint Checksum Blocks", run_multipoint);

static void run_recheck(struct me7sum *st, const struct csum_job *job)
{
    int errs;

    (void)job;
    if ((errs=ProcessRecordDeps(st))) {
        printf("\n*** WARNING! Unsatisfied rechecks. You may have to rerun ME7Sum on this file!\n");
        st->errors_found+=errs;
    }
}

CSUM_REGISTER(CSUM_RECHECK, "Looking for", "rechecks", run_recheck);

/* vim: set sw=4 ts=8 expandtab: */
