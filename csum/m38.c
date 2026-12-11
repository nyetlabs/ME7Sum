#include <stdio.h>
#include <string.h>

#include "m38.h"

#define M38_SUM  0xBF00u
#define M38_ID   0xBF06u
#define M38_PART 0xBF0Au
#define M38_ID_END 0xBF7Au

/* ADD RWF4,#imm16 just after the compare with #0x1F00.
 * 0x0120 skips the vectors through 0x201F. 0x0100 stops at 0x2000. */
static uint32_t hole_1f_end(const uint8_t *d, size_t len)
{
    size_t i, j;

    for (i = 0; i + 8 < len; i++) {
        if (d[i] != 0x00 || d[i + 1] != 0x1F)
            continue;
        for (j = i + 2; j < i + 12 && j + 3 < len; j++) {
            uint32_t imm;
            if (d[j] != 0x65 || d[j + 3] != 0xF4)
                continue;
            imm = (uint32_t)d[j + 1] | ((uint32_t)d[j + 2] << 8);
            if (imm == 0x100u || imm == 0x120u)
                return 0x1F00u + imm;
        }
    }
    return 0x2020u;
}

static int skipped(uint32_t addr, uint32_t end_1f)
{
    return (addr >= 0x0400u && addr < 0x0500u)
        || (addr >= 0x1B00u && addr < 0x1C00u)
        || (addr >= 0x1F00u && addr < end_1f);
}

/* Base bank through 0xBEFF, then 16KB windows from file 0xC000.
 * 256KB uses 12 windows and leaves 0x3C000-0x3FFFF out. 128KB uses 5. */
static uint32_t m38_sum(const uint8_t *d, size_t len)
{
    uint32_t sum = 0;
    uint32_t addr;
    uint32_t end_1f = hole_1f_end(d, len);
    uint32_t upper = 0xC000u + ((len == 0x40000u) ? 12u : 5u) * 0x4000u;

    for (addr = 0x200u; addr < M38_SUM; addr++) {
        if (!skipped(addr, end_1f))
            sum += d[addr];
    }
    for (addr = 0xC000u; addr < upper; addr++)
        sum += d[addr];
    return sum & 0xFFFFu;
}

int m38_detect(const struct ImageHandle *ih)
{
    uint32_t i;

    if (ih->len != 0x20000u && ih->len != 0x40000u)
        return 0;
    if (ih->len < M38_ID_END)
        return 0;
    for (i = M38_ID; i + 6 <= M38_ID_END; i++) {
        if (memcmp(ih->d.u8 + i, "/1/M3.8", 6) == 0
            || memcmp(ih->d.u8 + i, "/1/M5.9", 6) == 0)
            return 1;
    }
    return 0;
}

/* LoadIdent copies 12 bytes at 0xBF0A. The following columns are fixed
 * across the images: engine text, 3-byte version, 0261 hardware number,
 * 12-digit software number, then the /1/ identification string. */
#define M38_VER_OFF 32u
#define M38_VER_LEN 3u
#define M38_EPK_OFF 57u

static const struct {
    const char *label;
    uint16_t off, n;
} m38_cols[] = {
    { "Part Number", 0, 12 },
    { "Engine ID", 12, 20 },
    { "SW Version", M38_VER_OFF, M38_VER_LEN },
    { "HW Number", 35, 10 },
    { "SW Number", 45, 12 },
};

static size_t text_span(const uint8_t *p, size_t n)
{
    size_t i;

    for (i = 0; i < n && p[i] >= 0x20 && p[i] <= 0x7e; i++)
        ;
    return i;
}

static size_t text_len(const uint8_t *p, size_t n)
{
    size_t i = text_span(p, n);

    while (i && p[i - 1] == ' ')
        i--;
    return i;
}

void m38_ident(const struct ImageHandle *ih)
{
    const uint8_t *base;
    const uint8_t *epk;
    const char *kind;
    size_t epk_n, kind_n, part_n, i;
    int nrow = 0;
    struct text_field row[7];

    if (ih->len < M38_ID_END || Verbose < 0 || me7_is_quiet())
        return;
    base = ih->d.u8 + M38_PART;
    if (text_span(ih->d.u8 + M38_ID, 4) == 4) {
        row[nrow].label = "Prefix";
        row[nrow].p = ih->d.u8 + M38_ID;
        row[nrow].n = 4;
        nrow++;
    }
    for (i = 0; i < sizeof m38_cols / sizeof m38_cols[0]; i++) {
        if (text_span(base + m38_cols[i].off, m38_cols[i].n) != m38_cols[i].n)
            return;
        row[nrow].label = m38_cols[i].label;
        row[nrow].p = base + m38_cols[i].off;
        row[nrow].n = m38_cols[i].n;
        nrow++;
    }
    epk = base + M38_EPK_OFF;
    {
        size_t room = M38_ID_END - (M38_PART + M38_EPK_OFF);
        uint8_t next = ih->len > M38_ID_END + 1 ? ih->d.u8[M38_ID_END + 1] : 0;

        /* A slash on the window end is still the string when the next
         * byte is padding. */
        epk_n = text_len(epk, room);
        if (epk_n == room && ih->len > M38_ID_END &&
            ih->d.u8[M38_ID_END] == '/' && (next < 0x20 || next > 0x7e))
            epk_n++;
    }
    kind = ih->len == 0x40000u ? "M5.9" : "M3.8";
    kind_n = strlen(kind);
    if (epk_n >= 7 && epk[0] == '/' && epk[1] == '1' && epk[2] == '/'
        && (memcmp(epk + 3, "M3.8", 4) == 0 || memcmp(epk + 3, "M5.9", 4) == 0)) {
        kind = (const char *)(epk + 3);
        for (kind_n = 0; kind_n + 3 < epk_n && epk[3 + kind_n] != '/'; kind_n++)
            ;
    }
    part_n = text_len(base, m38_cols[0].n);
    printf("%sIdent %.*s %.*s %.*s\n", vv_pad(1),
        (int)kind_n, kind, (int)part_n, base, M38_VER_LEN, base + M38_VER_OFF);
    if (epk_n) {
        row[nrow].label = "EPK";
        row[nrow].p = epk;
        row[nrow].n = epk_n;
        nrow++;
    }
    print_text_fields(row, nrow);
}

void m38_checksum(struct me7sum *st)
{
    const uint8_t *d = st->ih.d.u8;
    uint32_t calc = m38_sum(d, st->ih.len);
    uint32_t stored = ((uint32_t)d[M38_SUM] << 8) | d[M38_SUM + 1];

    st->checksums_found++;
    if (stored == calc) {
        csum_result(st, "byte sum", M38_SUM, CSUM_MATCH, NULL);
        return;
    }
    st->errors_found++;
    if (st->config.readonly) {
        csum_result(st, "byte sum", M38_SUM, CSUM_MISMATCH, NULL);
        return;
    }
    st->ih.d.u8[M38_SUM] = (uint8_t)(calc >> 8);
    st->ih.d.u8[M38_SUM + 1] = (uint8_t)calc;
    st->errors_corrected++;
    csum_result(st, "byte sum", M38_SUM, CSUM_CORRECTED, NULL);
}
