/* me7sum [firmware management tool for Bosch ME7.x firmware]
   By 360trev and nyet

   Inspired by work from Andy Whittaker's (tools and information)
   See http://www.andywhittaker.com/ECU/BoschMotronicME71.aspx

   Permission is hereby granted, free of charge, to any person obtaining
   a copy of this software and associated documentation files (the
   "Software"), to deal in the Software without restriction, including
   without limitation the rights to use, copy, modify, merge, publish,
   distribute, sublicense, and/or sell copies of the Software, and to
   permit persons to whom the Software is furnished to do so, subject to
   the following conditions:

   The above copyright notice and this permission notice shall be
   included in all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
   EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
   OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
   NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
   BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN
   AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF
   OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
   IN THE SOFTWARE.
*/

#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <assert.h>
#include <errno.h>
#include <ctype.h>  /* isprint() */
#include <time.h>

#include "os/os.h"  /* IWYU pragma: keep */

#include "csum/m38.h"
#include "endian.h"
#include "str.h"
#include "range.h"
#include "me7x.h"
#include "family/me72.h"
#include "family/me74.h"
#include "family/me78.h"
#include "family/vag-family.h"

//#define DEBUG_ROM_INFO
//#define DEBUG_ROMSYS_MATCHING
//#define DEBUG_CRC_MATCHING
//#define DEBUG_ROMSYS_PP_MATCHING
//#define DEBUG_RSA_MATCHING
//#define DEBUG_MAIN_MATCHING
//#define DEBUG_MULTIPOINT_MATCHING

#include "debug.h"

#ifndef __GIT_VERSION
#define __GIT_VERSION "unknown"
#endif


// globals
static FILE *ReportFile = NULL;
#ifdef DEBUG_YES
int Verbose = 2;
#else
int Verbose = 0;
#endif

struct ident_field {
    const char *label;
    const struct info_item *item;
};

static int FindRomInfo(const struct ImageHandle *ih, struct me7sum *st);
static int is_part_number(const struct ImageHandle *ih, const struct info_item *ii);
static void release(struct me7sum *st);

static char me7_error_text[512];
static int Quiet;

int me7_is_quiet(void)
{
    return Quiet;
}

void me7_clear_error(void)
{
    me7_error_text[0] = 0;
}

const char *me7_last_error(void)
{
    return me7_error_text;
}

void me7_set_error(const char *msg)
{
    snprintf(me7_error_text, sizeof me7_error_text, "%s", msg ? msg : "");
}

void error(const char *fmt, ...)
{
    va_list ap;

    if (!Quiet) {
        fputs("ERROR! ", stdout);
        va_start(ap, fmt);
        vprintf(fmt, ap);
        va_end(ap);
    }
    va_start(ap, fmt);
    vsnprintf(me7_error_text, sizeof me7_error_text, fmt, ap);
    va_end(ap);
}

void warn(const char *fmt, ...)
{
    va_list ap;

    if (!Quiet) {
        fputs("WARNING! ", stdout);
        va_start(ap, fmt);
        vprintf(fmt, ap);
        va_end(ap);
        return;
    }
    va_start(ap, fmt);
    vsnprintf(me7_error_text, sizeof me7_error_text, fmt, ap);
    va_end(ap);
}

void hexdump(const uint8_t *buf, int len, const char *end)
{
    int i=len;
    const char *pad = (Verbose >= 2 && len > 32) ? "    " : "";

    if (pad[0])
        fputs(pad, stdout);
    while (i--) {
        int nl = (i & 0xf) == 0 && len > 32;

        printf("%02x%s", *buf++, nl ? "\n" : i ? " " : "");
        if (nl && i)
            fputs(pad, stdout);
    }
    printf("%s", end);
}

static int DoRomInfo(const struct ImageHandle *ih, const struct me7sum *st);


/* MSVC, MinGW, and Cygwin put a full path in argv[0]. Usage shows the file name. */
static const char *prog_name(const char *argv0)
{
#if defined(_WIN32) || defined(__CYGWIN__)
    const char *base = argv0;

    if (!argv0 || !argv0[0])
        return "me7sum.exe";
    for (; *argv0; argv0++)
        if (*argv0 == '\\' || *argv0 == '/')
            base = argv0 + 1;
    return base[0] ? base : "me7sum.exe";
#else
    return argv0;
#endif
}

static void usage(const char *prog, int status)
{
    printf("Usage: %s [options] <inrom.bin> [outrom.bin]\n", prog);
    printf("       %s [options] [-r <report.txt>] [--step N] <inrom.bin>\n", prog);
    printf("Check Bosch ME7.x firmware checksums. If outrom.bin is given, write a\n");
    printf("corrected image. Without outrom.bin, the image is only checked.\n");
    printf("  -h, -?, --help\n");
    printf("       Show this help and exit\n");
    printf("  -V   Print version and exit\n");
    printf("  -v   Increase verbosity (repeatable)\n");
    printf("  -q   Decrease verbosity\n");
    printf("  -r <report.txt>\n");
    printf("       Write a checksum report (not allowed with outrom.bin)\n");
    printf("  --step N\n");
    printf("       Stop after processing step N (not allowed with outrom.bin)\n");
    printf("  --seed N\n");
    printf("       Resign with seed N, or rand. The default seed is fixed\n");
    printf("  -e, --epk\n");
    printf("       Print ROM identification and exit\n");
    printf("       (not allowed with outrom.bin)\n");
    exit(status);
}

/* getopt/pgetopt have no long options. Remove --help, --step, and --epk
 * before the short-option loop. Stop at "--". */
static void take_long_opts(int *argc, char **argv, const char *prog,
    int *step, int *epk_only, unsigned long *rsa_seed, int *rsa_seed_rand)
{
    int i, w;

    for (i = 1; i < *argc; i++) {
        if (!strcmp(argv[i], "--"))
            break;
        if (!strcmp(argv[i], "--help"))
            usage(prog, 0);
    }

    w = 1;
    for (i = 1; i < *argc; i++) {
        const char *arg = argv[i];

        if (!strcmp(arg, "--")) {
            while (i < *argc)
                argv[w++] = argv[i++];
            break;
        }
        if (!strcmp(arg, "--epk")) {
            *epk_only = 1;
            *step = 1;
            continue;
        }
        if (!strncmp(arg, "--step", 6) && (arg[6] == '\0' || arg[6] == '=')) {
            const char *val;
            char *end = NULL;
            long n;

            if (arg[6] == '=')
                val = arg + 7;
            else if (i + 1 < *argc)
                val = argv[++i];
            else {
                fprintf(stderr, "Option --step requires an argument.\n");
                usage(prog, -1);
                return;
            }
            errno = 0;
            n = strtol(val, &end, 10);
            if (end == val || *end || errno || n < 1 || n > 999) {
                fprintf(stderr, "Option --step requires a step number.\n");
                usage(prog, -1);
                return;
            }
            *step = (int)n;
            continue;
        }
        if (!strncmp(arg, "--seed", 6) && (arg[6] == '\0' || arg[6] == '=')) {
            const char *val;
            char *end = NULL;
            unsigned long n;

            if (arg[6] == '=')
                val = arg + 7;
            else if (i + 1 < *argc)
                val = argv[++i];
            else {
                fprintf(stderr, "Option --seed requires an argument.\n");
                usage(prog, -1);
                return;
            }
            if (!strcmp(val, "rand")) {
                *rsa_seed_rand = 1;
                continue;
            }
            errno = 0;
            n = strtoul(val, &end, 0);
            if (end == val || *end || errno || n == 0) {
                fprintf(stderr, "Option --seed requires a number or rand.\n");
                usage(prog, -1);
                return;
            }
            *rsa_seed = n;
            *rsa_seed_rand = 0;
            continue;
        }
        argv[w++] = argv[i];
    }
    argv[w] = NULL;
    *argc = w;
}

static int print_version(void)
{
    printf("%s\n", __GIT_VERSION);
    return 0;
}



/* After EPK and part search. ME7.2 wins over ME7.4 on a shared 512KB size. */
static void detect_bin(struct me7sum *st)
{
    const struct ImageHandle *ih = &st->ih;
    struct info_config *info = &st->info;
    enum bin_kind kind = BIN_VAG;

    if (me72_layout(ih, info))
        kind = BIN_ME72;
    else if (me78_layout(ih))
        kind = BIN_ME78;
    else if (me74_layout(st))
        kind = BIN_ME74;
    st->config.kind = kind;
    switch (kind) {
    case BIN_ME72:
        st->config.expect_len = 512 * 1024;
        st->config.expect_top = ROMSYS_TOP_ME72;
        st->plan = me72_jobs(&st->nplan);
        if (!Quiet)
            printf(" ME7.2 layout detected\n");
        fill_me72_ident(st);
        break;
    case BIN_ME78:
        st->config.expect_len = 1024 * 1024;
        st->config.expect_top = ROMSYS_TOP_ME72;
        st->plan = me78_jobs(&st->nplan);
        if (!Quiet)
            printf(" ME7.8 layout detected\n");
        fill_me78_ident(st);
        break;
    case BIN_ME74:
        st->config.expect_len = 512 * 1024;
        st->config.expect_top = ROMSYS_TOP_ME74;
        st->plan = me74_jobs(&st->nplan);
        if (!Quiet)
            printf(" ME7.4 layout detected\n");
        if (!is_part_number(ih, &info->part_number) && info->hw_number.off)
            info->part_number = info->hw_number;
        break;
    case BIN_VAG:
        st->plan = vag_jobs(&st->nplan);
        break;
    case BIN_M38:
    case BIN_KIND_COUNT:
        break;
    }
}

static void release(struct me7sum *st)
{
    ifree_file(&st->ih);
    if (ReportFile) {
        PrintAllRecords(st, ReportFile);
        fclose(ReportFile);
        ReportFile = NULL;
    }
    FreeAllRecords(st);
    csum_results_free(st);
}

void me7sum_done(struct me7sum *st)
{
    release(st);
}

void csum_result(struct me7sum *st, const char *name, uint32_t off,
    enum csum_status status, char *detail)
{
    struct csum_outcome *grown;

    grown = realloc(st->result, (st->nresult + 1) * sizeof(*grown));
    if (!grown) {
        free(detail);
        return;
    }
    st->result = grown;
    grown[st->nresult].name = name;
    grown[st->nresult].off = off;
    grown[st->nresult].status = status;
    grown[st->nresult].recheck = 0;
    grown[st->nresult].detail = detail;
    st->nresult++;
}

void csum_results_free(struct me7sum *st)
{
    int i;

    for (i = 0; i < st->nresult; i++)
        free(st->result[i].detail);
    free(st->result);
    st->result = NULL;
    st->nresult = 0;
}

static int outcome_visible(const struct csum_outcome *o)
{
    int bad = o->status == CSUM_MISMATCH || o->status == CSUM_UNCORRECTABLE;

    if (Verbose < 0 && !bad && !o->detail)
        return 0;
    if (Verbose < 1 && o->status == CSUM_MATCH && !o->detail)
        return 0;
    return 1;
}

static const char *outcome_how(const struct csum_outcome *o)
{
    if (o->status == CSUM_CORRECTED)
        return "FIXED";
    if (o->status == CSUM_MISMATCH)
        return "ERROR mismatch";
    if (o->status == CSUM_UNCORRECTABLE)
        return "ERROR uncorrectable";
    return "OK";
}

/* Adjacent multipoint descriptors are one checksum. The summary is the run. */
static int multipoint_run(const struct me7sum *st, const struct csum_outcome *a,
    const struct csum_outcome *b)
{
    if (a->detail || b->detail || a->status != b->status)
        return 0;
    if (!a->name || strcmp(a->name, "multipoint word sum") != 0)
        return 0;
    if (!b->name || strcmp(b->name, a->name) != 0)
        return 0;
    return b->off == a->off + st->config.multipoint_desc_len;
}

/* A line that starts at column 0 begins with a capital. */
static char cap0(char c)
{
    if (c >= 'a' && c <= 'z')
        return (char)(c - 'a' + 'A');
    return c;
}

static void print_outcome(const struct csum_outcome *o, uint32_t end)
{
    const char *name = (o->name && o->name[0]) ? o->name : "checksum";
    const char *pad = vv_pad(1);

    if (o->detail) {
        const char *d = o->detail;

        printf("%s%c%s%s", pad, cap0(d[0]), d + 1,
            d[strlen(d) - 1] == '\n' ? "" : "\n");
        return;
    }
    if (end != o->off)
        printf("%s%c%s @%05x-%05x %s\n", pad, cap0(name[0]), name + 1, o->off, end, outcome_how(o));
    else
        printf("%s%c%s @%05x %s\n", pad, cap0(name[0]), name + 1, o->off, outcome_how(o));
}

static int outcome_failure(const struct csum_outcome *o)
{
    return o->status == CSUM_MISMATCH || o->status == CSUM_UNCORRECTABLE
        || o->detail != NULL;
}

/* Same words as print_outcome. The caller buffer is the whole message. */
static void outcome_line(const struct csum_outcome *o, uint32_t end,
    char *dst, size_t n)
{
    const char *name = (o->name && o->name[0]) ? o->name : "checksum";
    const char *pad = vv_pad(1);

    if (!n)
        return;
    if (o->detail) {
        const char *d = o->detail;

        snprintf(dst, n, "%s%c%s%s", pad, cap0(d[0]), d + 1,
            d[strlen(d) - 1] == '\n' ? "" : "\n");
        return;
    }
    if (end != o->off)
        snprintf(dst, n, "%s%c%s @%05x-%05x %s\n", pad, cap0(name[0]), name + 1,
            o->off, end, outcome_how(o));
    else
        snprintf(dst, n, "%s%c%s @%05x %s\n", pad, cap0(name[0]), name + 1,
            o->off, outcome_how(o));
}

static void append_clip(char *dst, size_t n, const char *src)
{
    size_t used = strlen(dst);
    size_t i;

    if (used >= n)
        return;
    for (i = 0; used + 1 < n && src[i]; i++)
        dst[used++] = src[i];
    dst[used] = 0;
}

void me7_note_failures(const struct me7sum *st)
{
    char buf[512];
    int i, any = 0;

    buf[0] = 0;
    for (i = 0; i < st->nresult; ) {
        const struct csum_outcome *o = &st->result[i];
        uint32_t end = o->off;
        int j = i;
        char line[512];

        while (j + 1 < st->nresult &&
            multipoint_run(st, &st->result[j], &st->result[j + 1])) {
            j++;
            end = st->result[j].off;
        }
        if (outcome_failure(o)) {
            outcome_line(o, end, line, sizeof line);
            append_clip(buf, sizeof buf, line);
            any = 1;
        }
        i = j + 1;
    }
    if (any)
        snprintf(me7_error_text, sizeof me7_error_text, "%s", buf);
}

static void print_outcomes(const struct me7sum *st)
{
    int i;

    for (i = 0; i < st->nresult; ) {
        const struct csum_outcome *o = &st->result[i];
        uint32_t end = o->off;
        int j = i;

        if (!outcome_visible(o)) {
            i++;
            continue;
        }
        while (j + 1 < st->nresult &&
            multipoint_run(st, &st->result[j], &st->result[j + 1])) {
            j++;
            end = st->result[j].off;
        }
        print_outcome(o, end);
        i = j + 1;
    }
}

static void csum_run_all(struct me7sum *st, int *step_no, int stage_limit)
{
    int i;

    if (!csum_registry_ok()) {
        error("checksum registry failed\n");
        st->errors_uncorrectable++;
        return;
    }
    for (i = 0; i < st->nplan; i++) {
        const struct csum_job *job = &st->plan[i];
        const struct csum_reg *reg = csum_lookup(job->id);

        if (!reg) {
            error("checksum id %d is not registered\n", (int)job->id);
            st->errors_uncorrectable++;
            continue;
        }
        if (reg->verb)
            printfv(2, "\nStep #%d: %s %s ..\n", ++*step_no, reg->verb, reg->name);
        else
            printfv(2, "\nStep #%d: %s\n", ++*step_no, reg->name);
        reg->run(st, job);
        if (stage_limit && stage_limit <= *step_no)
            return;
    }
}


static int slot_rejected(struct me7sum *st)
{
    if (st->expect == BIN_KIND_COUNT || st->config.kind == st->expect)
        return 0;
    error("checksum slot does not match this image\n");
    st->errors_uncorrectable++;
    return 1;
}

static int me7sum_run_body(struct me7sum *st, int step, int epk_only)
{
    int Step = 0;
    const char *input = st->ih.filename[0] ? st->ih.filename : "image";

    if (m38_detect(&st->ih)) {
        st->config.kind = BIN_M38;
        m38_ident(&st->ih);
        if (slot_rejected(st))
            return ME7_RUN_DONE;
        if (epk_only)
            return ME7_RUN_EPK;
        printfv(2, "\nStep #%d: byte sum ..\n", ++Step);
        m38_checksum(st);
        goto summarized;
    }

    if (st->expect == BIN_M38) {
        error("checksum slot does not match this image\n");
        st->errors_uncorrectable++;
        return ME7_RUN_DONE;
    }

    // sanity check: validate firmware file is at least 512kbytes length before proceeding.
    if (st->ih.len != 512*1024 && st->ih.len != 1024*1024) {
        error("File is an odd size (%d bytes). Are you sure this is a firmware dump?\n",
            (int)st->ih.len);
        st->errors_found++;
        return ME7_RUN_DONE;
    }

    if (st->ih.len == (1024*1024)) {
        /* Check to make sure it isn't a doubled up file or padded
                   with ff or 00 */
        if (memcmp(st->ih.d.u8, st->ih.d.u8+512*1024, 512*1024)==0) {
            if (!Quiet)
                printf("File is doubled up 512k dump. Treating as 512k\n");
            st->ih.len=512*1024;
            st->ih.pad = PADDING_DOUBLED;
        } else if (bytecmp(st->ih.d.u8+512*1024, 0xff, 512*1024)==0) {
            if (!Quiet)
                printf("File is padded from 512k to 1024k with 0xFF. Treating as 512k\n");
            st->ih.len=512*1024;
            st->ih.pad = PADDING_FF;
        } else if (bytecmp(st->ih.d.u8+512*1024, 0xff, 512*1024-32)==0) {
            if (!Quiet)
                printf("File is padded from 512k to 1024k with 0xFF except the last 32 bytes. Treating as 1024k\n");
            st->ih.pad = PADDING_TRY_512K_CRC;
        }
    }

    //
    // ROM info
    //

    printfv(2, "\nStep #%d: Reading ROM info ..\n", ++Step);
    FindRomInfo(&st->ih, st);
    detect_bin(st);
    if (slot_rejected(st))
        return ME7_RUN_DONE;

    if (st->info.part_number.off) {
        DoRomInfo(&st->ih, st);
    } else {
        error("Step #%d: Skipping ROM info.. UNDEFINED\n", Step);
        st->errors_uncorrectable++;
    }

    if (epk_only)
        return ME7_RUN_EPK;

    if (step && step<=Step)
        return ME7_RUN_DONE;

    DEBUG_EXIT_ROM;

    csum_run_all(st, &Step, step);

summarized:
    //
    // All done!
    //
    if (!Quiet)
        print_outcomes(st);
    printfv(1, "\n*** Found %d checksums in %s\n", st->nresult, input);

    if (st->errors_uncorrectable) {
        if (!Quiet)
            printf("\n*** ABORTING! %d uncorrectable error(s) in %s! ***\n", st->errors_uncorrectable, input);
        return ME7_RUN_ABORT;
    }

    if (!st->config.readonly && st->errors_corrected > 0
        && st->ih.pad == PADDING_DOUBLED)
        memcpy(st->ih.d.u8, st->ih.d.u8 + 512 * 1024, 512 * 1024);

    return ME7_RUN_DONE;
}

int me7sum_run(struct me7sum *st, int step, int epk_only)
{
    int prev = Quiet;
    int rc;

    Quiet = st->quiet;
    rc = me7sum_run_body(st, step, epk_only);
    Quiet = prev;
    return rc;
}

/*
 * main()
 *
 */
int main(int argc, char **argv)
{
    int step=0;
    int epk_only=0;
    const char *prog = prog_name(argv[0]);
    char *reportfile=NULL;
    char *input=NULL;
    char *output=NULL;
    int c;
    int rsa_seed_rand = 0;
    struct me7sum st_mem;
    struct me7sum *st = &st_mem;
    struct strbuf buf;

    memset(st, 0, sizeof(*st));
    st->expect = BIN_KIND_COUNT;
    INIT_LIST_HEAD(&st->records);
    memset(&buf, 0, sizeof(buf));

    opterr=0;
    take_long_opts(&argc, argv, prog, &step, &epk_only, &st->rsa_seed, &rsa_seed_rand);

    while ((c = getopt(argc, argv, "Vqvehr:")) != -1) {
        switch (c) {
            case 'V':
                return print_version();
            case 'q':
                Verbose--;
                break;
            case 'v':
                Verbose++;
                break;
            case 'e':
                epk_only=1;
                step=1;
                break;
            case 'h':
                usage(prog, 0);
                return 0;
            case 'r':
                reportfile=optarg;
                break;
            case '?':
                if (optopt == '?') {
                    usage(prog, 0);
                    return 0;
                }
                if (optopt == 'r')
                    fprintf(stderr, "Option -%c requires an argument.\n", optopt);
                else if (isprint(optopt))
                    fprintf(stderr, "Unknown option '-%c'.\n", optopt);
                usage(prog, -1);
                return -1;
            default:
                usage(prog, -1);
                return -1;
        }
    }

    /* rand only chooses the number. The primes use that number as a GMP seed,
     * so --seed <printed> repeats the run. */
    if (rsa_seed_rand) {
        unsigned long drawn;

        srand((unsigned)time(NULL));
        drawn = ((unsigned long)rand() << 15) ^ (unsigned long)rand();
        if (!drawn)
            drawn = 1;
        printf("Seed %lu\n", drawn);
        st->rsa_seed = drawn;
    }

    // information about the tool
    printfv(0, "ME7Sum (%s) [Management tool for Bosch M3.x/M5.x/M7.x]\n",
        __GIT_VERSION);
    printfv(2, "Inspiration from Andy Whittaker's tools and information.\n");
    printfv(2, "Written by 360trev and nyet [BSD License Open Source].\n");

    argc-=optind;
    argv+=optind;

    if (argc==0 || argc>2)
        usage(prog, -1);

    input = argv[0];

    if (argc>1)
        output = argv[1];
    else
        st->config.readonly=1;

    if (output && output[0] == '-') {
        fprintf(stderr, "Put all flags before filenames ('%s' looks like a flag)\n", output);
        usage(prog, -1);
    }

    if (epk_only && output) {
        fprintf(stderr, "-e cannot be used with output file\n");
        usage(prog, -1);
        return -1;
    }

    if (step && output) {
        fprintf(stderr, "--step cannot be used with output file\n");
        usage(prog, -1);
        return -1;
    }

    if (reportfile && output) {
        fprintf(stderr, "-r cannot be used with output file\n");
        usage(prog, -1);
        return -1;
    }

    if (reportfile) {
        ReportFile = fopen(reportfile, "w");
        if (!ReportFile) {
            fprintf(stderr, "Failed to open report file %s: %s\n", reportfile, strerror(errno));
            return -1;
        }
    }

    st->config.base_address = 0x800000;
    st->config.multipoint_desc_len = 0x10;

    // open the firmware file
    printfv(2, "\nAttempting to open firmware file '%s'\n",input);
    if (iload_file(&st->ih, input, &buf)) {
        if (buf.pbuf)
            printf("%s", buf.pbuf);
        sbfree(&buf);
        error("Failed to open firmware file '%s'\n", input);
        st->errors_found++;
        return -1;
    }

    switch (me7sum_run(st, step, epk_only)) {
    case ME7_RUN_EPK:
        release(st);
        return 0;
    case ME7_RUN_ABORT:
        release(st);
        return 1;
    default:
        break;
    }

    if (output && st->errors_corrected > 0) {
        struct strbuf obuf;

        memset(&obuf, 0, sizeof(obuf));
        printf("\nAttempting to output corrected firmware file '%s'\n",output);
        if (save_file(output, st->ih.d.p,
                st->ih.pad == PADDING_NONE ? st->ih.len : st->ih.len * 2, &obuf)) {
            if (obuf.pbuf)
                printf("%s", obuf.pbuf);
            error("Failed to write '%s'\n", output);
            st->errors_found++;
        }
        sbfree(&obuf);
    }

    release(st);

    // Made minor alterations in output to circumvent issue #9 @nyetwurk
    if (st->errors_corrected!=st->errors_found) {
        printf("\n*** WARNING! %d/%d uncorrected error(s) in %s! ***\n",
            st->errors_found-st->errors_corrected, st->errors_found, input);
    } else if (st->errors_found == 0 && output){
        printf("\n*** No errors were found and so no \"%s\" was generated.\n", output);
    } else if (output) {
        printf("\n*** DONE! %d/%d error(s) in %s corrected in %s! ***\n", st->errors_corrected,
            st->errors_found, input, output);
    } else {
        printf("\n*** DONE! %d error(s) in %s! ***\n", st->errors_found, input);
    }

    return (st->errors_uncorrectable || st->errors_found != st->errors_corrected) ? 1 : 0;
}

static int GetRomInfo(const struct ImageHandle *ih, const struct me7sum *st)
{
    struct ident_field fields[] = {
        { "EPK",          &st->info.EPK },
        { "Part Number",  &st->info.part_number },
        { "Engine ID",    &st->info.engine_id },
        { "SW Version",   &st->info.sw_version },
        { "Calibration",  &st->info.calibration },
        { "HW Number",    &st->info.hw_number },
        { "SW Number",    &st->info.sw_number },
        { "DME Number",   &st->info.dme_number },
        { NULL, NULL }
    };
    struct ident_field *info;

    if (ih == NULL) return(-1);

    /* Print in file order. An empty item stays after the ones that were found. */
    for (info=fields; info->label; info++) {
        struct ident_field *later;
        for (later = info + 1; later->label; later++) {
            uint32_t here = info->item->off;
            uint32_t next = later->item->off;
            struct ident_field tmp;
            if (here && (!next || here <= next))
                continue;
            tmp = *info;
            *info = *later;
            *later = tmp;
        }
    }

    struct text_field row[8];
    int n = 0;

    for (info=fields; info->label; info++) {
        const struct info_item *item=info->item;
        if (item->off == 0 || item->len == 0)
            continue;
        if (item->off+item->len > ih->len) {
            printf("%s = INVALID OFFSET/LEN 0x%x/%d\n",info->label, item->off, item->len);
            continue;
        }
        row[n].label = info->label;
        row[n].p = ih->d.u8 + item->off;
        row[n].n = item->len;
        n++;
    }
    if (!n)
        return -1;
    print_text_fields(row, n);
    return 0;
}

/* Third slash field of the EPK: 40/1/ME7.1/... is ME7.1. Empty if absent. */
static void epk_family(const struct ImageHandle *ih, const struct info_item *epk,
    const uint8_t **p, size_t *n)
{
    const uint8_t *s;
    size_t i, slashes;

    *p = NULL;
    *n = 0;
    if (!epk->off || !epk->len || epk->off + epk->len > ih->len)
        return;
    s = ih->d.u8 + epk->off;
    slashes = 0;
    for (i = 0; i < epk->len; i++) {
        if (s[i] != '/')
            continue;
        slashes++;
        if (slashes == 2) {
            i++;
            *p = s + i;
            while (i < epk->len && s[i] != '/')
                i++;
            *n = (size_t)((s + i) - *p);
            return;
        }
    }
}

/* The field, with trailing spaces and NULs dropped, then leading spaces. */
static void item_span(const struct ImageHandle *ih, const struct info_item *it,
    const uint8_t **p, size_t *n)
{
    *p = NULL;
    *n = 0;
    if (!it->off || !it->len || it->off + it->len > ih->len)
        return;
    *p = ih->d.u8 + it->off;
    *n = it->len;
    while (*n && ((*p)[*n - 1] == ' ' || (*p)[*n - 1] == '\0'))
        (*n)--;
    while (*n && **p == ' ') {
        (*p)++;
        (*n)--;
    }
}

static void print_ident(const struct ImageHandle *ih, const struct me7sum *st)
{
    const uint8_t *part, *ver, *dme, *fam = NULL;
    size_t part_n, ver_n, dme_n, fam_n = 0;
    const char *kind = "VAG";
    size_t kind_n;

    if (Verbose < 0)
        return;
    item_span(ih, &st->info.part_number, &part, &part_n);
    item_span(ih, &st->info.sw_version, &ver, &ver_n);
    item_span(ih, &st->info.dme_number, &dme, &dme_n);
    switch (st->config.kind) {
    case BIN_ME72: kind = "ME7.2"; break;
    case BIN_ME78: kind = "ME7.8"; break;
    case BIN_ME74: kind = "ME7.4"; break;
    case BIN_VAG:
        epk_family(ih, &st->info.EPK, &fam, &fam_n);
        break;
    case BIN_M38:
    case BIN_KIND_COUNT:
        break;
    }
    if (fam_n) {
        kind = (const char *)fam;
        kind_n = fam_n;
    } else if (!strcmp(kind, "VAG"))
        return;
    else
        kind_n = strlen(kind);
    printf("%sIdent %.*s %.*s %.*s%s%.*s\n", vv_pad(1),
        (int)kind_n, kind,
        (int)part_n, part ? (const char *)part : "",
        (int)ver_n, ver ? (const char *)ver : "",
        dme_n ? " " : "", (int)dme_n, dme ? (const char *)dme : "");
}

static int DoRomInfo(const struct ImageHandle *ih, const struct me7sum *st)
{
    if (ih == NULL) return(-1);
    print_ident(ih, st);
    if (Verbose >= 0)
        return GetRomInfo(ih, st);
    return 0;
}

/* NEEDLE/HAYSTACK util */
int FindDataIf(struct me7sum *st, const struct ImageHandle *ih, const char *what,
    const uint8_t *n, const uint8_t *m, int len,    // needle, mask, len of needle/mask
    int off_l, int off_h,                           // where to find hi/lo (short word offset into find array)
    uint32_t *offset, size_t offset_len,            // array to store discovered offsets, len of array
    uint32_t *where,                                // address of match (ONLY if single match), NULL if not needed
    int (*keep)(const uint8_t *p))                  // NULL, or nonzero to accept p[0..len)
{
    /* Note that off_l and off_h are SHORT WORD offsets, i.e. 1 == 2 bytes */

    int i, found=0, high_shift;
    uint16_t low, high;
    uint32_t addr, last_where=0;

    assert((len&1)==0); // make sure its even

    for (i=0;i+len<ih->len;i+=2) {
        i=search_image(ih, i, n, m, len, 2);
        if (i<0) break;
        if (keep && !keep(ih->d.u8+i))
            continue;

        high_shift=16;
        low=le16toh(ih->d.u16[i/2+off_l]);
        high=le16toh(ih->d.u16[i/2+off_h]);
        /* maybe segment address */
        if (high&0xfe00) high_shift=14;
        addr=(high<<high_shift) | low;

        printfv(2, "%sFound possible %s #%d at 0x%x (from 0x%x)\n",
            vv_pad(2), what, found+1, addr, i);

        if (addr>st->config.base_address && addr-st->config.base_address<ih->len) {
            if (Verbose>2) {
                fputs(vv_pad(2), stdout);
                hexdump(ih->d.u8+i-4, 4, " [");
                hexdump(ih->d.u8+i, len, "] ");
                hexdump(ih->d.u8+i+1, 4, "\n");
            }

            if (found<offset_len) {
                offset[found]=addr-st->config.base_address;
                last_where = i;
            }
            found++;
        } else
            printfv(2, "%s%s #%d at 0x%x (from 0x%x) out of range\n",
                vv_pad(2), what, found+1, addr, i);
    }
    if (found==1 && where) *where=last_where;
    return found;
}

int FindData(struct me7sum *st, const struct ImageHandle *ih, const char *what,
    const uint8_t *n, const uint8_t *m, int len,
    int off_l, int off_h,
    uint32_t *offset, size_t offset_len,
    uint32_t *where)
{
    return FindDataIf(st, ih, what, n, m, len, off_l, off_h, offset, offset_len, where, NULL);
}


/* Actual work */
static int FindEPK(const struct ImageHandle *ih, struct me7sum *st)
{
    //                                      LL    LL                      HH?
    static const uint8_t n[]={0x43, 0xF8, 0x00, 0x00, 0x9d, 0x07, 0x09, 0x80};
    static const uint8_t m[]={0xf3, 0xff, 0x00, 0x00, 0xff, 0xff, 0xff, 0xf0};
    int i, off=0, high, low, found=0;
    int max = 0x30000;
    const char *start;
    int len=0;
    int ret=-1;

    printfv(2, "%sSearching for EPK signature...\n", vv_pad(1));

    for (i=0;i<max;i+=2) {
        i=search_image(ih, i, n, m, sizeof(n), 2);
        if (i<0 || i>max) break;
        low = le16toh(ih->d.u16[i/2+1]);
        high = le16toh(ih->d.u16[i/2+3])>>8;    /* page byte; low byte is opcode 0x09 */
        off = (high<<16) | low;
        if (off<st->config.base_address || off+sizeof(n) > st->config.base_address+ih->len) {
            {
                struct strbuf det;
                memset(&det, 0, sizeof(det));
                sbprintf(&det, "ERROR EPK address 0x%x", off);
                csum_result(st, "EPK", (uint32_t)off, CSUM_UNCORRECTABLE, sbdetach(&det));
            }
            break;
        }
        off -= st->config.base_address;
        printfv(1, "%s%s: possible EPK @0x%x, ASM @0x%x\n",
            vv_pad(2), ih->filename, off, i);
        if (Verbose>1) {
            fputs(vv_pad(2), stdout);
            hexdump(ih->d.u8+i-4, 4, "[");
            hexdump(ih->d.u8+i, sizeof(n), "]");
            hexdump(ih->d.u8+i+sizeof(n), 4,  "\n\n");
            hexdump(ih->d.u8+off, 0x40, "\n");
        }
        found++;
    }

    if (found==1) {
        ret=0;
    } else if (ih->len >= 0x10008) {
        static const uint8_t zz[]={0xc3, 0x3c, 0x5a, 0x5a};
        const uint8_t *p = ih->d.u8 + 0xfffe;
        const uint8_t *s, *end = ih->d.u8 + ih->len;
        int has=0;

        /* C3 3C ZZ, then optional FF FF, then a printable /ME7 string.
         * off is the byte before that string, matching the VAG pointer. */
        if (memcmp(p, zz, sizeof(zz))==0) {
            s = p + 4;
            if (s[0]==0xff && s[1]==0xff)
                s += 2;
            off = (int)(s - ih->d.u8) - 1;
            for (; s < end && *s >= 0x20 && *s <= 0x7e; s++)
                if (s + 4 <= end && memcmp(s, "/ME7", 4)==0)
                    has=1;
            if (has) {
                printfv(1, "%s%s: found EPK @0x%x, sig 0xfffe\n",
                    vv_lead(2), ih->filename, off + 1);
                if (Verbose>1) {
                    fputs(vv_pad(2), stdout);
                    hexdump(ih->d.u8+0xfffe, off + 1 - 0xfffe, "\n\n");
                    hexdump(ih->d.u8+off+1, 0x40, "\n");
                }
                ret=0;
            } else {
                off=0;
            }
        } else {
            off=0;
        }
    }

    if (ret) {
        printfv(2, "%smissing\n", vv_pad(2));
        return ret;
    }

    /* off is the byte before the string. Skip any unprintable bytes
     * after it; there is no per-family adjustment. */
    start = ih->d.s+off+1;
    while (start < ih->d.s + ih->len &&
        ((unsigned char)*start < 0x20 || (unsigned char)*start > 0x7e))
        start++;
    if (start >= ih->d.s + ih->len) {
        printfv(2, "%smissing\n", vv_pad(2));
        return -1;
    }

    for (len=1;len<0x40;len++) {
        if (start[len-1]=='/' && start[len]==(char)0xff) break;
    }

    if (len>=0x40) {
        printfv(2, "%smissing\n", vv_pad(2));
        return -1;
    }

    st->info.EPK.off=start-ih->d.s;
    st->info.EPK.len=len;

    printfv(2, "%sOK\n", vv_pad(2));
    return 0;
}


static int getInfoItem(struct me7sum *st, const struct ImageHandle *ih, struct info_item *ii, const struct string_desc *d)
{
    int ptr = le16toh(d->ptr);
    int seg = le16toh(d->seg);
    int addr = (seg<<14) | ptr;
    if (d->tag==6) {
        if (addr>st->config.base_address && addr+d->len<st->config.base_address+ih->len) {
            ii->off=addr-st->config.base_address;
            ii->len=d->len;
            return d->len;
        }
    }
    return -1;
}

static int dump_string_desc(struct me7sum *st, const struct ImageHandle *ih, const struct string_desc *d)
{
    struct info_item ii={0,0};
    char buf[257];
    int ret = getInfoItem(st, ih, &ii, d);

    if (ret<0) return -1;

    if (ii.len) {
        /* Bounded copy: source may not be null-terminated within ii.len */
        snprintf(buf, ii.len+1, "%.*s", (int)ii.len, ih->d.s+ii.off);
        printfv(3, "%d: '%s'\n", ret, buf);
    }

    return 0;
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

/* Index 10 is tag 6 len 12, then tag 6 len 4 at ptr+0x20. A second pair is not a table. */
static int findDescPair(const struct ImageHandle *ih, uint32_t base_address)
{
    const uint8_t *p = ih->d.u8;
    const int desc = (int)sizeof(struct string_desc);
    int i, base = -1;

    for (i = 0; i + 12 <= (int)ih->len; i++) {
        uint16_t ptr, page;
        uint32_t addr;
        if (p[i] != 0x06 || p[i+1] != 0x0c || p[i+6] != 0x06 || p[i+7] != 0x04)
            continue;
        ptr = rd16(p + i + 2);
        page = rd16(p + i + 4);
        if (rd16(p + i + 8) != (uint16_t)(ptr + 0x20) || rd16(p + i + 10) != page)
            continue;
        addr = ((uint32_t)page << 14) | ptr;
        if (addr < base_address || addr - base_address + 36 > ih->len)
            continue;
        if (i < 10 * desc)
            continue;
        if (base >= 0)
            return -1;
        base = i - 10 * desc;
    }
    return base;
}

static int FindECUID(const struct ImageHandle *ih, struct me7sum *st)
{
    int found;
    uint32_t offset[2]={0,0};
    uint32_t where=0;
    /* Stash the ECUID string-descriptor table as a far pointer.
     *   mov r4, #lo
     *   mov r5, #0x02xx          segment 0x200-0x20F
     *   mov 0xE24x, r4           RAM slot; low nibble varies
     *   mov 0xE24x, r5           0xE242/0xE244 or 0xE240/0xE242
     * Some images use r14/r15 into 0xE240/0xE242 instead.
     * Try that only when r4/r5 is absent; an earlier store can point at another table.
     * A third form reads the table in place. Its page is outside 0x0200-0x020F:
     *   extp #0x0239, #1
     *   movb RL8, [r14+#lo]
     *   movbz r4, RL8
     * When none of those hit, the table is the one tag-6 pair at index 10:
     * length 12, then length 4 at ptr+0x20 on the same page. A second pair misses.
     */
    // E6 F4 .. .. E6 F5 06 02 F6 F4 42 E2 F6 F5 44 E2
    // E6 F4 .. .. E6 F5 06 02 F6 F4 40 E2 F6 F5 42 E2
    // E6 FE .. .. E6 FF 06 02 F6 FE 40 E2 F6 FF 42 E2
    // D7 40 39 02 F4 8E .. .. C0 84
    // \e6f4..e6f50602f6f4.e2f6f5.e2
    //                                LL    LL                HH    HH
    uint8_t needle0[] = {0xE6, 0xF4, 0x00, 0x00, 0xE6, 0xF5, 0x06, 0x02, 0xF6, 0xF4, 0x42, 0xE2, 0xF6, 0xF5, 0x44, 0xE2};
    uint8_t needle1[] = {0xE6, 0xFE, 0x00, 0x00, 0xE6, 0xFF, 0x06, 0x02, 0xF6, 0xFE, 0x40, 0xE2, 0xF6, 0xFF, 0x42, 0xE2};
    uint8_t    mask[] = {0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff, 0xf0, 0xff, 0xff, 0xff, 0xf0, 0xff};
    //                                              HH    HH          LL    LL
    uint8_t needle2[] = {0xD7, 0x40, 0x39, 0x02, 0xF4, 0x8E, 0x00, 0x00, 0xC0, 0x84};
    uint8_t   mask2[] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff};

    printfv(2, "%sSearching for ECUID table...\n", vv_pad(1));

    found=FindData(st, ih, "ECUID table", needle0, mask, sizeof(needle0), 1, 3, offset, 2, &where);
    if (found<1)
        found=FindData(st, ih, "ECUID table", needle1, mask, sizeof(needle1), 1, 3, offset, 2, &where);
    if (found<1)
        found=FindData(st, ih, "ECUID table", needle2, mask2, sizeof(needle2), 3, 1, offset, 2, &where);
    if (found<1) {
        int base = findDescPair(ih, st->config.base_address);
        if (base >= 0) {
            offset[0] = (uint32_t)base;
            found = 1;
            printfv(2, "%sECUID table from descriptor pair\n", vv_pad(2));
        }
    }

    if (found>0) {
        int i;
        const struct string_desc *d0=(struct string_desc *)(ih->d.u8+offset[0]);
        const struct string_desc *d1=(struct string_desc *)(ih->d.u8+offset[1]);
        if (Verbose>2) {
            for (i=0; i<30; i++) {
                if (d0[i].tag==6) {
                    printfv(3, "0 %d:", i);
                    dump_string_desc(st, ih, d0+i);
                    printfv(3, "\n");
                }
            }
            if (found>1) {
                for (i=0; i<30; i++) {
                    if (d1[i].tag==6) {
                        printfv(3, "1 %d:", i);
                        dump_string_desc(st, ih, d1+i);
                        printfv(3, "\n");
                    }
                }
            }
        }
        if (getInfoItem(st, ih, &st->info.hw_number, d0+2)<=0 && found>1) {
            d0=(const struct string_desc *)(ih->d.u8+offset[1]);
            d1=(const struct string_desc *)(ih->d.u8+offset[0]);
            getInfoItem(st, ih, &st->info.hw_number, d0+2);
        }
        /*
        dump_string_desc(st, ih, d0+4);
        dump_string_desc(st, ih, d0+10);
        dump_string_desc(st, ih, d0+11);
        dump_string_desc(st, ih, d0+19);
        */
        getInfoItem(st, ih, &st->info.sw_number, d0+4);
        getInfoItem(st, ih, &st->info.part_number, d0+10);
        getInfoItem(st, ih, &st->info.sw_version, d0+11);
        getInfoItem(st, ih, &st->info.engine_id, d0+19);
        //if (found>1)
        //      getInfoItem(st, ih, &st->info.HW_MAN, d1+1);
        /* ME7.2 string tables use tag 0x60 and fail the tag-6 check above.
         * A pointer hit with no resolved string is not an ECUID table. */
        if (!st->info.hw_number.off && !st->info.sw_number.off &&
            !st->info.part_number.off && !st->info.sw_version.off &&
            !st->info.engine_id.off) {
            printfv(2, "%smissing\n", vv_pad(2));
            return 0;
        }
        printfv(2, "%sOK\n", vv_pad(2));
        return 0;
    }

    if (found>1) {
        printfv(2, "%sToo many matches (%d). ECUID table find failed\n",
            vv_pad(2), found);
    }

    printfv(2, "%s%d matches, missing\n", vv_pad(2), found);
    return 0;
}

/* VAG part or Bosch hardware number: digit, two alnum, six digits, up to three alnum. */
static int is_part_number(const struct ImageHandle *ih, const struct info_item *ii)
{
    const unsigned char *s;
    uint32_t i;

    if (!ii->off || ii->len < 9 || ii->len > 12 || ii->off + ii->len > ih->len)
        return 0;
    s = (const unsigned char *)ih->d.s + ii->off;
    for (i = 0; i < ii->len; i++) {
        int digit = i == 0 || (i >= 3 && i < 9);
        if (!(digit ? isdigit(s[i]) : isalnum(s[i])))
            return 0;
    }
    return 1;
}

static int FindRomInfo(const struct ImageHandle *ih, struct me7sum *st)
{
    int ret=0;
    ret+=FindEPK(ih, st);
    ret+=FindECUID(ih, st);
    return ret;
}

/* vim: set sw=4 ts=8 expandtab: */
