#ifndef ME7X_H
#define ME7X_H

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "image.h"
#include "range.h"

/* Set by main. Checksum code reads it. */
extern int Verbose;

static inline int bytecmp(const void *buf, uint8_t byte, size_t len)
{
    int i;
    const uint8_t *p = (const uint8_t *)buf;
    for (i = 0; i < len; i++) {
        if (p[i] != byte)
            return p[i] - byte;
    }
    return 0;
}

struct info_item {
    uint32_t off;
    uint32_t len;
};

enum bin_kind {
    BIN_VAG = 0,   /* ME7.1 / ME7.5 and anything the layouts below reject */
    BIN_ME72,      /* 512K, no EPK, flash_top 0x00837FFF */
    BIN_ME78,      /* 1MB, flash_top 0x00837FFF */
    BIN_ME74,      /* 512K, flash_top 0x0080FFFF, program-page slot unused */
    BIN_M38,       /* 128KB M3.8 or 256KB M5.9 */
    BIN_KIND_COUNT /* st->expect: accept whichever family is detected */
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
    enum bin_kind   kind;
    uint32_t        expect_len;     /* 0: ROMSYS top follows the file size */
    uint32_t        expect_top;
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
    struct info_item calibration;   /* full 0041 id; sw_version is its last 8 */
    struct info_item engine_id;
    struct info_item dme_number;    /* 996/986.618.605.xx */
};

enum csum_status {
    CSUM_MATCH = 0,
    CSUM_CORRECTED,
    CSUM_MISMATCH,
    CSUM_UNCORRECTABLE
};

/* One result. detail is a heap string or NULL, freed with the list.
 * name is a literal. A stored-word compare leaves detail NULL. */
struct csum_outcome {
    const char *name;
    uint32_t off;
    enum csum_status status;
    int recheck;
    char *detail;
};

/* One id per stage. A family lists the ids it runs, in order. */
enum csum_id {
    CSUM_ROMSYS,
    CSUM_CRC_TABLE,
    CSUM_RSA,
    CSUM_MAIN_DATA,
    CSUM_PAGE_ENDS,
    CSUM_BACKGROUND,
    CSUM_MAIN_PROGRAM,
    CSUM_MULTIPOINT,
    CSUM_CAL_CRC32,       /* ME7.2 / ME7.8 calibration_crc32 */
    CSUM_BOOT_CRC32,
    CSUM_ME74_CAL_CRC32,
    CSUM_PROGRAM_CRC32,
    CSUM_RECHECK,
    CSUM_ID_COUNT
};

/* endmark, max_desc, and block0_required are read by multipoint only. */
struct csum_job {
    enum csum_id id;
    int endmark;
    int max_desc;
    int block0_required;
};

/* Owned by main. */
struct me7sum {
    struct ImageHandle ih;
    struct rom_config config;
    struct info_config info;
    int checksums_found;
    int errors_uncorrectable;
    int errors_found;
    int errors_corrected;
    struct list_head records;
    struct csum_outcome *result;
    int nresult;
    unsigned long rsa_seed;
    const struct csum_job *plan;
    int nplan;
    enum bin_kind expect; /* BIN_KIND_COUNT: accept the detected family */
    int quiet;            /* suppress stdout for this run */
};

/* me7sum_run stops one of these ways. The caller frees st. */
#define ME7_RUN_DONE  0
#define ME7_RUN_EPK   2
#define ME7_RUN_ABORT 3

typedef void (*csum_run_fn)(struct me7sum *st, const struct csum_job *job);

struct csum_reg {
    const char *verb;   /* NULL: the step line is the name alone */
    const char *name;
    csum_run_fn run;
};

void csum_register(enum csum_id id, const char *verb, const char *name,
    csum_run_fn run);
const struct csum_reg *csum_lookup(enum csum_id id);
int csum_registry_ok(void);

/* The array stays in the family file. n comes back as the length. */
#define CSUM_JOBS(fn, ...) \
const struct csum_job *fn(int *n) \
{ \
    static const struct csum_job plan[] = { __VA_ARGS__ }; \
    *n = (int)(sizeof plan / sizeof plan[0]); \
    return plan; \
}

/* The checksum file registers itself before main.
 * cl /OPT:REF drops an unreferenced .CRT$XCU pointer, so name it for the linker.
 * x86 decorates C symbols with a leading underscore. x64 does not. */
#if defined(_MSC_VER)
#if defined(_M_IX86)
#define CSUM_LINK_INCLUDE(sym) __pragma(comment(linker, "/include:_" #sym))
#else
#define CSUM_LINK_INCLUDE(sym) __pragma(comment(linker, "/include:" #sym))
#endif
#define CSUM_REGISTER(id, verb, name, fn) \
    static void csum_reg_##id(void) { csum_register((id), (verb), (name), (fn)); } \
    __pragma(section(".CRT$XCU", read)) \
    __declspec(allocate(".CRT$XCU")) \
    void (*csum_ctor_##id)(void) = csum_reg_##id; \
    CSUM_LINK_INCLUDE(csum_ctor_##id)
#else
#define CSUM_REGISTER(id, verb, name, fn) \
    static void csum_reg_##id(void) __attribute__((constructor)); \
    static void csum_reg_##id(void) { csum_register((id), (verb), (name), (fn)); }
#endif

/* User feedback only. A concrete error is csum_result, not this. */
#define printfv(level, ...) \
    do { if (Verbose >= (level)) printf(__VA_ARGS__); } while (0)

/* Always printed. The prefix is added here. */
void error(const char *fmt, ...);
void warn(const char *fmt, ...);
void hexdump(const uint8_t *buf, int len, const char *end);

/* Two spaces per level, and only while -vv is on.
 * n=1 sits under a step. n=2 sits under a search. */
static inline const char *vv_pad(int n)
{
    static const char sp[] = "        ";

    if (Verbose < 2 || n <= 0)
        return "";
    if (n > 4)
        n = 4;
    return sp + (int)sizeof(sp) - 1 - n * 2;
}

/* One space below -vv, so those lines stay put. At -vv, vv_pad(n). */
static inline const char *vv_lead(int n)
{
    if (Verbose >= 2)
        return vv_pad(n);
    return " ";
}

/* A labeled ident field. p points at n bytes already in the image. */
struct text_field {
    const char *label;
    const void *p;
    size_t n;
};

static inline void print_text_fields(const struct text_field *f, int n)
{
    int width = 0;
    int i;

    for (i = 0; i < n; i++) {
        int w = (int)strlen(f[i].label);
        if (w > width)
            width = w;
    }
    for (i = 0; i < n; i++)
        printf("%s%-*s : '%.*s'\n", vv_lead(1), width, f[i].label,
            (int)f[i].n, (const char *)f[i].p);
}

void csum_result(struct me7sum *st, const char *name, uint32_t off,
    enum csum_status status, char *detail);
void csum_results_free(struct me7sum *st);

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
    info->calibration.off = tab[best].off;
    info->calibration.len = tlen[best];
    info->sw_version.off = tab[best].off + tlen[best] - 8;
    info->sw_version.len = 8;
}

int me7sum_run(struct me7sum *st, int step, int epk_only);
void me7sum_done(struct me7sum *st);
void me7_clear_error(void);
const char *me7_last_error(void);
void me7_set_error(const char *msg);
int me7_is_quiet(void);
void me7_note_failures(const struct me7sum *st);

int FindData(struct me7sum *st, const struct ImageHandle *ih, const char *what,
    const uint8_t *n, const uint8_t *m, int len,
    int off_l, int off_h,
    uint32_t *offset, size_t offset_len,
    uint32_t *where);
/* keep NULL accepts every match. Otherwise it returns nonzero to keep p[0..len). */
int FindDataIf(struct me7sum *st, const struct ImageHandle *ih, const char *what,
    const uint8_t *n, const uint8_t *m, int len,
    int off_l, int off_h,
    uint32_t *offset, size_t offset_len,
    uint32_t *where, int (*keep)(const uint8_t *p));

#endif
