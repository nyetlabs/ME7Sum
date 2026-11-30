#ifndef ME7X_H
#define ME7X_H

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "crc32.h"
#include "range.h"
#include "utils.h"

struct info_item {
    uint32_t off;
    uint32_t len;
};

enum bin_kind {
    BIN_VAG = 0,   /* ME7.1 / ME7.5 and anything the layouts below reject */
    BIN_ME72,      /* 512K, no EPK, flash_top 0x00837FFF */
    BIN_ME78,      /* 1MB, flash_top 0x00837FFF */
    BIN_ME74       /* 512K, flash_top 0x0080FFFF, program-page slot unused */
};

#define MAX_CRC_BLKS 4
#define MD5_MAX_BLKS 4

/* Stock VAG images store these; ME7Check indexes the sums through them. */
#define ROMSYS_SECTIONS_OFF     0x20u
#define ROMSYS_CHECKSUMS_OFF    0x38u
#define ROMSYS_TOP_512K         0x0087FFFFu
#define ROMSYS_TOP_1MB          0x008FFFFFu
#define ROMSYS_TOP_ME72         0x00837FFFu  /* program pages end at file offset 0x37FFF */
#define ROMSYS_TOP_ME74         0x0080FFFFu  /* first 64KB; program-page sum is unused */

struct rom_config {
    int             readonly;
    int             is_me72;        /* 512KB layout, flash_top 0x00837FFF */
    int             is_me78;        /* 1MB layout, flash_top 0x00837FFF */
    int             is_me74;        /* non-zero if ME7.4 layout detected */
    uint32_t        base_address;   /* rom base address */

    struct {
        uint32_t        n;              /* offset of modulus */
        uint32_t        e;              /* offset of exponent */
        uint32_t        s;              /* offset of signature */
        uint32_t        ds;             /* offset of default signature (unused?) */
        int             exponent;       /* actual exponent */
        struct Range    md5[MD5_MAX_BLKS];
    } rsa;
    uint32_t        romsys;
    int             romsys_header_ok; /* set once DoROMSYS accepts the header */
    uint32_t        crctab[2];
    int             crc_runtime;   /* table is built in RAM; none embedded */
    uint32_t        multipoint_block_start[2];
    uint32_t        multipoint_desc_len;
    uint32_t        main_checksum_offset;
    uint32_t        main_checksum_final;
    struct {
        struct Range r;
        uint32_t     offset;
    } crc[MAX_CRC_BLKS+1];
    uint32_t        csm_offset;                     /* ME7.1.1 */
    int             csm_bytesum;                    /* adder loop is an 8-bit sum */
};

struct info_config {
    struct info_item EPK;
    struct info_item sw_number;
    struct info_item hw_number;
    struct info_item part_number;
    struct info_item sw_version;
    struct info_item engine_id;
    struct info_item dme_number;    /* 996/986.618.605.xx */
};

/* Owned by main. Ident lives here. Checksums still use the Config global. */
struct me7sum {
    struct info_config info;
};

struct string_desc {
    uint8_t tag;
    uint8_t len;
    uint16_t ptr;
    uint16_t seg;
};

#define ME7X_STRS 16

struct me7x_str {
    uint32_t off;
    uint8_t len;
    char s[24];
};

extern struct rom_config Config;
extern int ChecksumsFound;
extern int ErrorsUncorrectable;
extern int ErrorsFound;
extern int ErrorsCorrected;

/* Software version is the last 8 characters of the calibration id.
 * The id is the longest 0041 string in the tag-0x60 table. A longer
 * string is not the id when the characters past a shorter 0041 string
 * are the end of a different table entry. Trailing spaces do not count. */
static inline void me7x_set_sw_version(const struct me7x_str *tab, int n,
    struct info_config *info)
{
    char trim[ME7X_STRS][24];
    int tlen[ME7X_STRS];
    int i, best = -1;

    if (n > ME7X_STRS)
        n = ME7X_STRS;
    for (i = 0; i < n; i++) {
        int k = tab[i].len;
        while (k > 0 && tab[i].s[k - 1] == ' ')
            k--;
        memcpy(trim[i], tab[i].s, k);
        trim[i][k] = 0;
        tlen[i] = k;
    }
    for (i = 0; i < n; i++) {
        int j, pref = -1, bad = 0, c;
        if (tlen[i] < 8 || memcmp(trim[i], "0041", 4) != 0)
            continue;
        for (c = 0; c < tlen[i]; c++) {
            unsigned char ch = (unsigned char)trim[i][c];
            if (!isdigit(ch) && (ch < 'A' || ch > 'Z'))
                break;
        }
        if (c != tlen[i])
            continue;
        for (j = 0; j < n; j++) {
            if (j == i || tlen[j] >= tlen[i] || tlen[j] < 4)
                continue;
            if (memcmp(trim[j], "0041", 4) != 0)
                continue;
            if (memcmp(trim[i], trim[j], tlen[j]) != 0)
                continue;
            if (pref < 0 || tlen[j] > tlen[pref])
                pref = j;
        }
        if (pref >= 0) {
            const char *tail = trim[i] + tlen[pref];
            int tn = tlen[i] - tlen[pref];
            int k;
            for (k = 0; k < n; k++) {
                if (k == i || tlen[k] < tn)
                    continue;
                if (memcmp(trim[k] + tlen[k] - tn, tail, tn) == 0) {
                    bad = 1;
                    break;
                }
            }
        }
        if (bad)
            continue;
        if (best < 0 || tlen[i] > tlen[best])
            best = i;
    }
    if (best < 0)
        return;
    info->sw_version.off = tab[best].off + (uint32_t)(tlen[best] - 8);
    info->sw_version.len = 8;
}

int FindData(const struct ImageHandle *ih, const char *what,
    const uint8_t *n, const uint8_t *m, int len,
    int off_l, int off_h,
    uint32_t *offset, size_t offset_len,
    uint32_t *where);

int me72_layout(const struct ImageHandle *ih, const struct info_config *info);
void fill_me72_ident(const struct ImageHandle *ih, struct info_config *info);
int DoME72CRC(struct ImageHandle *ih);

int me74_layout(const struct ImageHandle *ih, const struct info_config *info);
void DoME74CRCs(struct ImageHandle *ih);

int me78_layout(const struct ImageHandle *ih);
void fill_me78_ident(const struct ImageHandle *ih, struct info_config *info);

#endif
