#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rsa.h"
#include "md5.h"
#include "common.h"
#include "crc32.h"
#include "endian.h"
#include "vag-me74.h"
#include "debug.h"

#define RSA_MODULUS_SIZE 1024
#define RSA_BLOCK_SIZE (RSA_MODULUS_SIZE/8)

int FindRSAOffsets(struct me7sum *st, const struct ImageHandle *ih)
{
    int s=0,n=0,e=0;
    int exponent=0;
    int i;
    int ret=0;
    static const uint8_t needle[2][14] = {
        //                                     LL    LL                HH    HH
        {0x80, 0x00, 0x88, 0x40, 0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x80, 0x00, 0x88, 0x50},
        {0xE0, 0x44, 0x88, 0x40, 0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x80, 0x00, 0x88, 0x50}
    };
    static const uint8_t mask[] =
        {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff};

    for (i=0;i<2;i++) {
        int found;
        uint32_t offset[2]={0,0};
        uint32_t where=0;

        printfv(2, "%sSearching for RSA offset #%d...\n", vv_pad(1), i);
        found=FindData(st, ih, "RSA offset", needle[i], mask, sizeof(needle[i]), 3, 5, offset, 2, &where);

        if (found==(i?1:2)) {
            DEBUG_RSA(" Found RSA offset[0] #%d 0x%x\n", i, offset[0]);

            if (i==0) {
                DEBUG_RSA(" Found RSA offset[1] #%d 0x%x\n", i, offset[1]);
                s=offset[0];
                n=offset[1];
            } else {
                e=offset[0];
            }

            printfv(2, "%sOK\n", vv_pad(2));
            continue;
        }

        if (found>(i?1:2)) {
            DEBUG_RSA("%d: Too many matches (%d). RSA find failed\n", i, found);
            continue;
        }

        printfv(2, "%smissing\n", vv_pad(2));
        ret=-1;
    }

    if (ret) return ret;

    if (s+RSA_BLOCK_SIZE>=ih->len) return -1;
    if (n+RSA_BLOCK_SIZE>=ih->len) return -1;
    if (e+4+RSA_BLOCK_SIZE>=ih->len) return -1;

    /* Big-endian in the image. ntohl() is winsock2 on Windows, and that
     * header has to come before rsa.h pulls in windows.h. */
    exponent=((uint32_t)ih->d.u8[e]<<24)|((uint32_t)ih->d.u8[e+1]<<16)|
        ((uint32_t)ih->d.u8[e+2]<<8)|ih->d.u8[e+3];

    if (exponent!=3) return -1;

    st->config.rsa.s=s;
    st->config.rsa.n=n;
    st->config.rsa.e=e;
    st->config.rsa.ds=e+4;
    st->config.rsa.exponent=exponent;

    printfv(1, "%s         Signature: @%x-%x\n", vv_pad(1), s, s+RSA_BLOCK_SIZE);
    printfv(0, "%s           Modulus: @%x-%x\n", vv_pad(1), n, n+RSA_BLOCK_SIZE);
    printfv(1, "%s          Exponent: @%x = %d\n", vv_pad(1), e, exponent);
    printfv(1, "%s Default Signature: @%x-%x\n", vv_pad(1), e+4, e+4+RSA_BLOCK_SIZE);

    return 0;
}

int FindMD5Ranges(struct me7sum *st, const struct ImageHandle *ih)
{
    /* MD5 range setup. The high nibble of byte 1 is count-1 (movb
     * immediate; mask 0xcf). Word 4 is the near address of the start
     * table, OR'd with 0x10000 below.
     *   movb RLn, #count-1
     *   movb <mem>, RLn          wildcard
     *   mov r4, <start table>
     *   mov r5, <end table>
     *   mov <mem>, r4            destination varies
     */
    //           r                                         LL    LL
    uint8_t needle[] =
        {0xE1, 0x08, 0xF7, 0xF8, 0x00, 0xF0, 0xF2, 0xF4, 0x00, 0x00, 0xF2, 0xF5, 0x00, 0x00, 0xF6, 0xF4};
    uint8_t   mask[] =
        {0xff, 0xcf, 0x00, 0x00, 0x00, 0xf0, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff};

    int found=0, i=0;
    int addr=-1;
    int table=0, count=0;

    printfv(2, "%sSearching for MD5 ranges...\n", vv_pad(1));
    for (i=0;i+sizeof(needle)+2<ih->len;i+=2) {
        i=search_image(ih, i, needle, mask, sizeof(needle), 2);
        if (i<0) break;
        found++;
        DEBUG_RSA(" Found possible MD5 ASM #%d @0x%x\n", found, i);
        addr=i;
    }

    if (found!=1) {
        printfv(2, "%smissing\n", vv_pad(2));
        return -1;
    } else {
        uint8_t *p = ih->d.u8+addr;
        uint16_t *p16 = ih->d.u16+(addr/2);

        count = ((p[1]&0xf0)>>4)+1;
        /* High half is not in the instruction. Images with this pattern
         * keep the table at 0x81xxxx, so OR the file offset with 0x10000. */
        table =le16toh(p16[4])|0x10000;
        // printf("MD5 arg2 0x%04x\n", le16toh(p16[6]));

        DEBUG_RSA(" Found MD5 ASM @0x%x (table=%x, count=%d)\n", addr, table,
            count);
        if (count>0 && count<=MD5_MAX_BLKS) {
            uint32_t buf[MD5_MAX_BLKS*2];
            memcpy_from_le32(buf, ih->d.u8+table, sizeof(buf));
            for (i=0;i<count;i++) {
                st->config.rsa.md5[i].start = buf[i];       /* first n are start */
                st->config.rsa.md5[i].end = buf[i+4];       /* next n are end */
                DEBUG_RSA("0x%08x: 0x%08x-0x%08x\n", table+i,
                    st->config.rsa.md5[i].start, st->config.rsa.md5[i].end);
                NormalizeRange(st, ih, st->config.rsa.md5+i);
            }
        }
    }

    printfv(2, "%sOK\n", vv_pad(2));

    printfv(1, "%sMD5 Block Offset Table @%05x [%d bytes]:\n", vv_lead(1),
        table, count * 2 * (int)sizeof(uint32_t));

    return 0;
}

static int mpz_export_buf(uint8_t *buf, int len, mpz_t x)
{
    size_t size = (mpz_sizeinbase(x, 256));
    int off = len-size;

    if (size>len) {
        error("Size %d>len %d\n", (int)size, len);
        return -1;
    }

    /* pad with zeros */
    if (off>0) memset(buf, 0, off);

    mpz_export(buf+off, &size, 1, 1, 0, 0, x);

    return size;
}

/* hexdump() prints on its own. Build one string and send it through printfv.
 * At -vv each line of the dump sits under the search that produced it. */
static void printfv_dump(int level, const void *p, int len, const char *fmt, ...)
{
    struct strbuf sb;
    va_list ap;
    const char *s, *nl, *pad;

    if (Verbose < level)
        return;
    memset(&sb, 0, sizeof(sb));
    va_start(ap, fmt);
    vsbprintf(&sb, fmt, ap);
    va_end(ap);
    sbhexdump(&sb, p, len);
    sbprintf(&sb, "\n");
    if (!sb.pbuf) {
        sbfree(&sb);
        return;
    }
    pad = Verbose >= 2 ? vv_pad(level >= 2 ? 2 : 1) : "";
    s = sb.pbuf;
    while ((nl = strchr(s, '\n')) != NULL) {
        printfv(level, "%s%.*s\n", pad, (int)(nl - s), s);
        s = nl + 1;
    }
    if (*s)
        printfv(level, "%s%s", pad, s);
    sbfree(&sb);
}

static int rsa_block_pad(uint8_t *blk, const uint8_t *data, int len)
{
    if (len+3>RSA_BLOCK_SIZE) {
        printfv(1, "Data too long %d+3>%d\n", len, RSA_BLOCK_SIZE);
        return -1;
    }

    blk[0]=0;
    blk[1]=1;
    memset(blk+2, 0xff, RSA_BLOCK_SIZE-2-len-1);
    blk[RSA_BLOCK_SIZE-len-1]=0;
    memcpy(blk+RSA_BLOCK_SIZE-len, data, len);
    return 0;
}

static int rsa_block_unpad(uint8_t *data, int len, const uint8_t *blk)
{
    int i;

    /* expect 00 01 prefix */
    if (blk[0]!=0x00 || blk[1]!=0x01) {
        printfv(2, "%sbad prefix [%x %x]!\n", vv_pad(2), blk[0], blk[1]);
        return 0;
    }

    for (i=2;blk[i] && i<RSA_BLOCK_SIZE-len;i++);

    if (i+1<11) {
        return -1;
    }

    if (len+i+1<RSA_BLOCK_SIZE) {
        printfv_dump(1, blk, RSA_BLOCK_SIZE,
            " Warning: Padded block is only %d (%d+%d+1) bytes of %d\n",
            len+i+1, len, i, RSA_BLOCK_SIZE);
    }

    if (blk[i]!=0) {
        printfv(1, "No null term! %x [%x] %x\n",
            blk[i-1], blk[i], blk[i+1]);

        return -1;
    }
    memcpy(data, blk+i+1, len);
    return 0;
}

static int RSASign(struct me7sum *st, struct ImageHandle *ih)
{
    uint8_t calc_md5[16];
    uint8_t msg[RSA_BLOCK_SIZE];
    uint8_t nmsg[RSA_BLOCK_SIZE];
    uint8_t n[RSA_BLOCK_SIZE];
    uint8_t sig[RSA_BLOCK_SIZE];
    private_key ku;
    public_key kp;
    mpz_t M, C;
    MD5_CTX ctx;
    int i;
    int ret;

    // Initialize public key
    mpz_init(kp.n);
    mpz_init(kp.e);
    // Initialize private key
    mpz_init(ku.n);
    mpz_init(ku.e);
    mpz_init(ku.d);
    mpz_init(ku.p);
    mpz_init(ku.q);

    /* assumes exp 3 */
    ret=generate_keys(&ku, &kp, st->rsa_seed);
    if (ret) goto out;

    /* put new modulus in place */
    memset(n, 0, sizeof(n));
    mpz_export_buf(n, sizeof(n), kp.n);
    printfv_dump(2, n, RSA_BLOCK_SIZE, "new n is:\n");
    memcpy(ih->d.u8+st->config.rsa.n, n, RSA_BLOCK_SIZE);

    /* recalc MD5 */
    MD5_Init(&ctx);
    for (i=0;i<MD5_MAX_BLKS;i++) {
        int len=st->config.rsa.md5[i].end-st->config.rsa.md5[i].start+1;
        if (len>0) {
            MD5_Update(&ctx, ih->d.u8+st->config.rsa.md5[i].start, len);
        }
    }
    MD5_Final(calc_md5, &ctx);

    /* pad msg, append md5 */
    rsa_block_pad(msg, calc_md5, 16);

    /* setup decryption */
    mpz_init(C);
    mpz_init(M);
    mpz_import(C, sizeof(msg), 1, 1, 0, 0, msg);
    block_decrypt(M, C, ku);

    memset(sig, 0, sizeof(sig));
    mpz_export_buf(sig, sizeof(sig), M);

    printfv_dump(2, msg, RSA_BLOCK_SIZE, "padded md5 is:\n");
    printfv_dump(2, sig, RSA_BLOCK_SIZE, "new sig is:\n");

    /* verify that the signature will generate the new MD5 with new pub key */
    block_encrypt(C, M, kp);
    memset(nmsg, 0, sizeof(nmsg));
    mpz_export_buf(nmsg, sizeof(nmsg), C);

    printfv_dump(2, nmsg, RSA_BLOCK_SIZE, "new padded md5 is:\n");

    if (memcmp(msg, nmsg, sizeof(msg))==0) {
        memcpy(ih->d.u8+st->config.rsa.s, sig, RSA_BLOCK_SIZE);
    } else {
        printfv_dump(2, msg, RSA_BLOCK_SIZE, "padded md5 is:\n");
        printfv_dump(2, nmsg, RSA_BLOCK_SIZE, "new padded md5 is:\n");
        ret=-1;
    }

    mpz_clear(C);
    mpz_clear(M);

out:
    mpz_clear(kp.n);
    mpz_clear(kp.e);
    mpz_clear(ku.n);
    mpz_clear(ku.e);
    mpz_clear(ku.d);
    mpz_clear(ku.p);
    mpz_clear(ku.q);

    return ret;
}

int DoRSA(struct me7sum *st, struct ImageHandle *ih)
{
    public_key kp;
    mpz_t M, DM, C, DC;
    uint8_t buf[RSA_BLOCK_SIZE];
    uint8_t dbuf[RSA_BLOCK_SIZE];
    uint8_t md5[16];
    uint8_t dmd5[16];
    uint8_t calc_md5[16];
    MD5_CTX ctx;
    int i;

    struct ReportRecord *rrn = CreateRecord(st, "RSA modulus", st->config.rsa.n, RSA_BLOCK_SIZE);
    struct ReportRecord *rrs = CreateRecord(st, "RSA signature", st->config.rsa.s, RSA_BLOCK_SIZE);

    memset(md5, 0, sizeof(md5));
    memset(dmd5, 0, sizeof(dmd5));
    memset(calc_md5, 0, sizeof(calc_md5));

    mpz_init(kp.n);
    mpz_init(kp.e);
    mpz_init(M);
    mpz_init(DM);
    mpz_init(C);
    mpz_init(DC);

    mpz_import(kp.n, RSA_BLOCK_SIZE, 1, 1, 0, 0, ih->d.u8+st->config.rsa.n);
    mpz_set_ui(kp.e, st->config.rsa.exponent);
    mpz_import(M, RSA_BLOCK_SIZE, 1, 1, 0, 0, ih->d.u8+st->config.rsa.s);
    mpz_import(DM, RSA_BLOCK_SIZE, 1, 1, 0, 0, ih->d.u8+st->config.rsa.ds);

    block_encrypt(C, M, kp);
    block_encrypt(DC, DM, kp);

    printfv_dump(2, ih->d.u8+st->config.rsa.n, RSA_BLOCK_SIZE, "modulus:\n");
    printfv_dump(2, ih->d.u8+st->config.rsa.s, RSA_BLOCK_SIZE, "signature:\n");

    memset(buf, 0, sizeof(buf));
    memset(dbuf, 0, sizeof(dbuf));

    mpz_export_buf(buf, sizeof(buf), C);
    mpz_export_buf(dbuf, sizeof(dbuf), DC);

    mpz_clear(kp.n);
    mpz_clear(kp.e);
    mpz_clear(M);
    mpz_clear(DM);
    mpz_clear(C);
    mpz_clear(DC);

    printfv_dump(2, buf, RSA_BLOCK_SIZE, "sig->padded MD5:\n");
    printfv_dump(2, dbuf, RSA_BLOCK_SIZE, "defsig->padded MD5:\n");

    st->checksums_found ++;

    MD5_Init(&ctx);
    for (i=0;i<MD5_MAX_BLKS;i++) {
        int len=st->config.rsa.md5[i].end-st->config.rsa.md5[i].start+1;
        if (len>0) {
            AddRange(st, rrn, st->config.rsa.md5+i);
            AddRange(st, rrs, st->config.rsa.md5+i);
            printfv(1, "%s%d) 0x%08X-0x%08X\n", vv_lead(2), i+1,
                st->config.rsa.md5[i].start,
                st->config.rsa.md5[i].end);
            MD5_Update(&ctx, ih->d.u8+st->config.rsa.md5[i].start, len);
        }
    }

    MD5_Final(calc_md5, &ctx);

    /*
    printf("DEncrMD5: ");
    if (rsa_block_unpad(dmd5, 16, dbuf))
        st->errors_uncorrectable++;
    else
        hexdump(dmd5, 16, "\n");
    */

    if (rsa_block_unpad(md5, 16, buf)) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        sbprintf(&det, "ERROR RSA signature padding");
        st->errors_uncorrectable++;
        csum_result(st, "RSA signature", st->config.rsa.s, CSUM_UNCORRECTABLE, sbdetach(&det));
    } else {
        printfv_dump(0, md5, 16, " EncrMD5: ");
    }

    printfv_dump(0, calc_md5, 16, " CalcMD5: ");

    if (memcmp(md5, calc_md5, 16)) {
        struct strbuf det;
        memset(&det, 0, sizeof(det));
        st->errors_found++;
        if (st->config.readonly) {
            sbprintf(&det, "ERROR RSA signature @%x modulus @%x",
                st->config.rsa.s, st->config.rsa.n);
            csum_result(st, "RSA signature", st->config.rsa.s, CSUM_MISMATCH, sbdetach(&det));
            return -1;
        } else if (RSASign(st, ih)) {
            sbprintf(&det, "ERROR RSA signature @%x could not be signed", st->config.rsa.s);
            st->errors_uncorrectable++;
            csum_result(st, "RSA signature", st->config.rsa.s,
                CSUM_UNCORRECTABLE, sbdetach(&det));
        } else {
            st->errors_corrected++;
            csum_result(st, "RSA signature", st->config.rsa.s, CSUM_CORRECTED, NULL);
        }
    } else {
        csum_result(st, "RSA signature", st->config.rsa.s, CSUM_MATCH, NULL);
        printfv(1, "%sOK\n", Verbose >= 2 ? vv_pad(2) : "  ");
    }

    return 0;
}

static int crc_table_fallback(const struct ImageHandle *ih, uint32_t *off)
{
    uint8_t needle[16];
    int i;
    int found=0;

    memcpy_to_le32(needle, crc32_tab, sizeof(needle));

    for (i=0;i+sizeof(needle)<ih->len;i+=2) {
        i=search_image(ih, i, needle, NULL, sizeof(needle), 2);
        if (i<0) break;
        else {
            printfv(2, "%sFound possible CRC table #%d @0x%06x\n", vv_pad(2), found+1, i);
            if (found<2) off[found]=i;
            found++;
        }
    }
    return found;
}

/* Reflected CRC-32 (poly 0xEDB88320) built in RAM, one bit at a time.
 * xor r4, #0x8320 / xor r5, #0xedb8 is one round. Called only when no
 * embedded table walk was found (8N0906018CB).
 */
static int crc_table_runtime(const struct ImageHandle *ih)
{
    static const uint8_t needle[] = {
        0x56,0xf4,0x20,0x83, 0x56,0xf5,0xb8,0xed
    };

    return search_image(ih, 0, needle, NULL, sizeof(needle), 2) >= 0;
}

static int locate_helper(struct me7sum *st, const struct ImageHandle *ih, uint32_t addr)
{
    uint8_t needle[6]={0,0,0,0,0,0};
    uint8_t mask[6]={0xff, 0xff, 0x00, 0x00, 0xff, 0xff};
    int i,found=0;

    addr+=st->config.base_address;

    needle[0] = addr&0xff;
    needle[1] = (addr>>8)&0xff;
    needle[4] = (addr>>16)&0xff;
    needle[5] = (addr>>24)&0xff;

    for (i=0;i+sizeof(needle)<ih->len;i+=2) {
        i=search_image(ih, i, needle, mask, sizeof(needle), 2);
        if (i<0) break;
        if (Verbose < 2)
            continue;
        printfv(2, "%sref #%d %08X @0x%06x\n", vv_pad(2), ++found, addr, i);
        fputs(vv_pad(2), stdout);
        hexdump(ih->d.u8+i-8, 8, " [");
        hexdump(ih->d.u8+i, 2, "] ");
        hexdump(ih->d.u8+i+2, 2, " [");
        hexdump(ih->d.u8+i+4, 2, "] ");
        hexdump(ih->d.u8+i+6, 8, "\n");
    }

    return 0;
}

/* Keep tables whose first word is zero. n is 1 or 2. */
static int store_crc_tab(struct me7sum *st, const struct ImageHandle *ih, uint32_t *off, int n, const char *how)
{
    int i, found=0;

    for (i=0;i<n && found<2;i++) {
        uint32_t crc0=le32toh(*((uint32_t *)(ih->d.u8+off[i])));
        if (crc0!=0) {
            {
                struct strbuf det;
                memset(&det, 0, sizeof(det));
                sbprintf(&det, "WARNING %s @0x%06x CRC[0]=%08X in %s",
                    how, off[i], crc0, ih->filename);
                csum_result(st, "CRC32 table", off[i], CSUM_MATCH, sbdetach(&det));
            }
            continue;
        }
        st->config.crctab[found++]=off[i];
    }
    return found;
}

int FindCRCTab(struct me7sum *st, const struct ImageHandle *ih)
{
    uint32_t off[2]={0,0};
    int i, found=0, no_walk;
    uint32_t where=0;


    /* Index a uint32 CRC table: zero-extend the data byte, then shl #2.
     * needle0 loads it from [r0] via RL3; needle1 zero-extends RL6.
     *   mov r4, #lo              even address
     *   mov r5, #seg             0x80-0x83
     *   movb RL3, [r0]           needle0
     *   movbz r2, RL3            needle0; needle1 is movbz r2, RL6
     *   shl r2, #2
     *   mov r3, #0
     *   add r4, r2
     *   addc r5, r3
     *   calls 0x00:xxxx          address varies; far load
     *   mov DPP0, #0x204         0xFE00
     */
    // E6 F4 02 D8 E6 F5 81 00 A9 60 C0 62 5C 22
    // E6 F4 6A E7 E6 F5 81 00 A9 60 C0 62 5C 22
    // e6 f4 5a 77 e6 f5 82 00 a9 60 c0 62 5c 22

    // E6 F4 A6 DF E6 F5 81 00 C0 C2 5C 22
    // E6 F4 52 DB E6 f5 81 00 C0 C2 5C 22
    // e6 f4 32 b5 e6 f5 81 00 c0 c2 5c 22
    // e6 f4 28 dc e6 f5 81 00 c0 c2 5c 22

    static const uint8_t
    //                     LL   LL             HH   HH
    needle0[]={0xe6,0xf4,0x00,0x00,0xe6,0xf5,0x80,0x00,0xa9,0x60,0xc0,0x62,0x5c,0x22},
          mask0[]={0xff,0xff,0x01,0x00,0xff,0xff,0xfc,0xff,0xff,0xff,0xff,0xff,0xff,0xff},

    needle1[]={0xe6,0xf4,0x00,0x00,0xe6,0xf5,0x80,0x00,0xc0,0xc2,0x5c,0x22},
          mask1[]={0xff,0xff,0x01,0x00,0xff,0xff,0xfc,0xff,0xff,0xff,0xff,0xff};


    printfv(2, "%sSearching for CRC table(s)...\n", vv_pad(1));
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "CRC table", needle0, mask0, sizeof(needle0), 1, 3, off, 2, &where);

    if (found<1 || found>2)
        found=FindData(st, ih, "CRC table", needle1, mask1, sizeof(needle1), 1, 3, off, 2, &where);

    no_walk = (found<1);

    if (found<1 || found>2)
        printfv(2, "%smissing\n", vv_pad(2));
    else
        found=store_crc_tab(st, ih, off, found, "ASM detect");

    if (found<1 || found>2) {
        int temp=crc_table_fallback(ih, off);
        printfv(2, "%sSearching for CRC table(s) using fallback...\n", vv_pad(1));
        found=(temp>=1 && temp<=2) ? store_crc_tab(st, ih, off, temp, "fallback") : 0;
        if (found<1) {
            if (no_walk && crc_table_runtime(ih)) {
                st->config.crc_runtime = 1;
                printfv(2, "%sgenerated at runtime\n", vv_pad(2));
                return 0;
            }
            printfv(2, "%sUNDEFINED\n", vv_pad(2));
            return -1;
        }

        for (i=0;i<found;i++)
            locate_helper(st, ih, st->config.crctab[i]);

        {
            struct strbuf det;
            memset(&det, 0, sizeof(det));
            sbprintf(&det, "WARNING ASM detect failed, fell back (found %d) in %s",
                found, ih->filename);
            csum_result(st, "CRC32 table", st->config.crctab[0], CSUM_MATCH, sbdetach(&det));
        }
    }

    printfv(2, "%sOK\n", vv_pad(2));
    return 0;
}

int DoCRCTab(struct me7sum *st, struct ImageHandle *ih)
{
    uint8_t letab[1024];
    int i;

    assert(sizeof(letab)==sizeof(crc32_tab));

    memcpy_to_le32(letab, crc32_tab, sizeof(letab));

    for (i=0;i<2;i++) {
        if (!st->config.crctab[i]) continue;
        CreateRecord(st, "CRC32 table", st->config.crctab[i], sizeof(letab));
        if (memcmp(ih->d.u8+st->config.crctab[i], letab, sizeof(letab))) {
            struct strbuf det;
            memset(&det, 0, sizeof(det));
            st->errors_found++;
            if (Verbose>2) {
                hexdump(ih->d.u8+st->config.crctab[i], 1024, "\n");
                hexdump(letab, 1024, "\n");
            }
            if (st->config.readonly) {
                sbprintf(&det, "ERROR CRC32 table #%d at 0x%x is not the standard table",
                    i, st->config.crctab[i]);
                csum_result(st, "CRC32 table", st->config.crctab[i],
                    CSUM_MISMATCH, sbdetach(&det));
                return -1;
            }
            memcpy(ih->d.u8+st->config.crctab[i], letab, sizeof(letab));
            st->errors_corrected++;
            sbprintf(&det, "WARNING CRC32 table #%d at 0x%x reverted",
                i, st->config.crctab[i]);
            csum_result(st, "CRC32 table", st->config.crctab[i],
                CSUM_CORRECTED, sbdetach(&det));
        } else {
            csum_result(st, "CRC32 table", st->config.crctab[i], CSUM_MATCH, NULL);
        }
    }

    printfv(1, "%sCRC table(s) OK\n", vv_lead(1));
    return 0;
}

static int BgDescOk(struct me7sum *st, const struct ImageHandle *ih, uint32_t off)
{
    struct MultipointDescriptor desc;
    uint32_t len;

    if (off + sizeof(desc) > ih->len)
        return 0;
    memcpy_from_le32(&desc, ih->d.u8+off, sizeof(desc));
    if (desc.csum.v != ~desc.csum.iv)
        return 0;
    if (desc.r.start < st->config.base_address || desc.r.end < st->config.base_address)
        return 0;
    if (desc.r.start >= st->config.base_address + ih->len ||
        desc.r.end >= st->config.base_address + ih->len)
        return 0;
    if (desc.r.start >= desc.r.end)
        return 0;
    len = desc.r.end - desc.r.start + 1;
    if ((len & 1) || len > BG_CSUM_MAX_LEN)
        return 0;
    return 1;
}

/* offs[] is earliest descriptor first. 0 if absent or ambiguous. */
int FindBgChecksums(struct me7sum *st, const struct ImageHandle *ih, uint32_t *offs, int max)
{
    uint32_t anchor = 0;
    uint32_t stack[BG_CSUM_MAX];
    uint32_t i, lim, d;
    int count;

    lim = ih->len < 0x20000 ? (uint32_t)ih->len : 0x20000;
    if (lim < 0x10000 + sizeof(struct MultipointDescriptor))
        return 0;

    for (i = 0x10000; i + sizeof(struct MultipointDescriptor) <= lim; i += 2) {
        struct MultipointDescriptor desc;

        memcpy_from_le32(&desc, ih->d.u8+i, sizeof(desc));
        if (desc.r.start == st->config.base_address + 0x14000 &&
            desc.r.end == st->config.base_address + i + 15) {
            if (anchor)
                return 0;
            anchor = i;
        }
    }
    if (!anchor || max < 1)
        return 0;

    count = 0;
    d = anchor;
    stack[count++] = d;
    while (count < BG_CSUM_MAX && count < max && d >= 0x10000 + 16) {
        uint32_t prev = d - 16;

        if (!BgDescOk(st, ih, prev))
            break;
        stack[count++] = prev;
        d = prev;
    }
    for (i = 0; i < (uint32_t)count; i++)
        offs[i] = stack[count - 1 - (int)i];
    return count;
}

int DoBgChecksums(struct me7sum *st, struct ImageHandle *ih)
{
    uint32_t offs[BG_CSUM_MAX];
    int n, i;

    printfv(2, "%sSearching for background checksums...\n", vv_pad(1));
    n = FindBgChecksums(st, ih, offs, BG_CSUM_MAX);
    if (n <= 0) {
        printfv(2, "%smissing\n", vv_pad(2));
        return 0;
    }
    printfv(2, "%sOK\n", vv_pad(2));
    for (i = 0; i < n; i++) {
        struct strbuf buf;

        memset(&buf, 0, sizeof(buf));
        sbprintf(&buf, "%2d) ", i+1);
        DoChecksumBlk(st, ih, offs[i], &buf, 0, "background word sum");
        if (buf.pbuf) {
            printfv(1, "%s%s", vv_pad(2), buf.pbuf);
            free(buf.pbuf);
        }
    }
    return 0;
}

static void run_crc_table(struct me7sum *st, const struct csum_job *job)
{
    (void)job;

    FindCRCTab(st, &st->ih);
    if (st->config.crctab[0])
        DoCRCTab(st, &st->ih);
    else if (!st->config.crc_runtime) {
        error("Couldn't find CRC table(s)\n");
        st->errors_uncorrectable++;
    }
}

CSUM_REGISTER(CSUM_CRC_TABLE, "Finding", "CRC table(s)", run_crc_table);

static void run_rsa(struct me7sum *st, const struct csum_job *job)
{
    (void)job;

    FindRSAOffsets(st, &st->ih);
    if (st->config.rsa.n && st->config.rsa.s && st->config.rsa.e) {
        FindMD5Ranges(st, &st->ih);
        if (st->config.rsa.md5[0].start && st->config.rsa.md5[0].end)
            DoRSA(st, &st->ih);
        else {
            error("Detected RSA signature, but no MD5 regions\n");
            st->errors_uncorrectable++;
        }
    }

    DEBUG_EXIT_RSA;
}

CSUM_REGISTER(CSUM_RSA, "Reading", "RSA signatures", run_rsa);

static void run_background(struct me7sum *st, const struct csum_job *job)
{
    (void)job;
    DoBgChecksums(st, &st->ih);
}

CSUM_REGISTER(CSUM_BACKGROUND, "Reading", "Background Checksums", run_background);

/* vim: set sw=4 ts=8 expandtab: */
