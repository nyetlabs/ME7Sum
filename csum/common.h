#ifndef CSUM_COMMON_H
#define CSUM_COMMON_H

#include "me7x.h"
#include "str.h"

#define CHECK_BOOTROM_MP

/* Images with 2+64 main mp descriptors do not have an end marker */
#ifdef CHECK_BOOTROM_MP
#define MAX_MP_BLOCK_LEN 66
#else
#define MAX_MP_BLOCK_LEN 64
#endif
#define ME74_MP_DESCS 34 /* mp_checksum walks while index < 0x22 */

/* Background checksum descriptors: at most the anchor plus a few predecessors. */
#define BG_CSUM_MAX 4
#define BG_CSUM_MAX_LEN (64*1024)

struct ChecksumPair {
    uint32_t v;
    uint32_t iv;
};

struct MultipointDescriptor {
    struct Range r;
    struct ChecksumPair csum;
};

struct ROMSYSDescriptor {
    uint32_t res00_07[2];       /* +0x00-0x07 */
    uint32_t sections_off;      /* +0x08 flash_sections_table offset */
    uint32_t checksums_off;     /* +0x0C flash_checksums_table offset */
    uint32_t all_param_sum_p;   /* +0x10 */
    uint32_t flash_top;         /* +0x14 absolute ROM end address */
    uint32_t res18_1F[2];       /* +0x18-0x1F */
    uint32_t res20_2F[4];       /* +0x20-0x2F */
    struct Range all_param;     /* +0x30-0x37 */
    uint32_t startup_sum;       /* +0x38 */
    uint32_t program_pages_csum; /* +0x3C */
};

#ifdef CHECK_BOOTROM_MP
int check_whitelist(struct me7sum *st, struct ImageHandle *ih, uint32_t addr);
#endif

/* Stored checksum words are little-endian in the image. On a little-endian
 * host endian.h defines le32toh and htole32 as (x), so a raw uint32_t load
 * is already the stored value and neither call is needed. Returns 0 when
 * the word matches, 1 when it was written, -1 when it differs and the
 * image is not being corrected. */
static inline int stored_u32(struct me7sum *st, const char *name, uint32_t off,
    uint32_t *word, uint32_t calc)
{
    if (*word == calc) {
        csum_result(st, name, off, CSUM_MATCH, NULL);
        return 0;
    }
    st->errors_found++;
    if (st->config.readonly) {
        csum_result(st, name, off, CSUM_MISMATCH, NULL);
        return -1;
    }
    *word = calc;
    st->errors_corrected++;
    csum_result(st, name, off, CSUM_CORRECTED, NULL);
    return 1;
}

uint32_t CalcChecksumBlk16(const struct ImageHandle *ih, const struct Range *r);
uint32_t word_sum_subst(const struct ImageHandle *ih, const struct Range *r,
    volatile struct ChecksumPair *pair, int inside);
int NormalizeRange(struct me7sum *st, const struct ImageHandle *ih, struct Range *r);
int FindROMSYS(struct me7sum *st, const struct ImageHandle *ih);
int romsys_erased(struct me7sum *st, const struct ImageHandle *ih);
int DoROMSYS(struct me7sum *st, struct ImageHandle *ih);
int FindChecksumBlks(struct me7sum *st, const struct ImageHandle *ih, int which,
    int endmark);
int DoChecksumBlk(struct me7sum *st, struct ImageHandle *ih, uint32_t nStartBlk,
    struct strbuf *buf, int bootrom, const char *name);

#endif
