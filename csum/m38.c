#include <stdio.h>
#include <string.h>

#include "m38.h"

#define M38_SUM  0xBF00u
#define M38_ID   0xBF06u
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

void m38_ident(const struct ImageHandle *ih)
{
    char text[M38_ID_END - M38_ID + 1];
    uint32_t i, n = 0;
    const char *kind = "M3.8";

    for (i = M38_ID; i < M38_ID_END && ih->d.u8[i] < 0x20; i++)
        ;
    for (; i < M38_ID_END && n + 1 < sizeof text; i++) {
        unsigned char c = ih->d.u8[i];
        if (c < 0x20 || c > 0x7e)
            break;
        text[n++] = (char)c;
    }
    while (n && text[n - 1] == ' ')
        n--;
    text[n] = 0;
    if (ih->len == 0x40000u)
        kind = "M5.9";
    if (Verbose >= 0 && !me7_is_quiet())
        printf("Ident %s %s\n", kind, text);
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
