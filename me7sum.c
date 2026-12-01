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
#include <string.h>
#include <assert.h>
#include <errno.h>
#include <ctype.h>  /* isprint() */
#include <time.h>

#include "os/os.h"  /* IWYU pragma: keep */

#include "str.h"
#include "utils.h"
#include "range.h"
#include "me7x.h"
#include "me72.h"
#include "me74.h"
#include "me78.h"
#include "csum-common.h"
#include "csum-vag-me74.h"
#include "csum-page-ends.h"
#include "csum-vag.h"
#include "csum-me72-me78.h"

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
static int DoRomInfo(const struct ImageHandle *ih, const struct me7sum *st);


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
static enum bin_kind detect_bin(struct me7sum *st)
{
    enum bin_kind kind = BIN_VAG;
    struct ImageHandle *ih = &st->ih;
    struct info_config *info = &st->info;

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
        printf(" ME7.2 layout detected\n");
        fill_me72_ident(st);
        break;
    case BIN_ME78:
        st->config.expect_len = 1024 * 1024;
        st->config.expect_top = ROMSYS_TOP_ME72;
        /* The C3 3C marker at 0xFFFE is the Bosch ident, not an EPK. */
        info->EPK.off = 0;
        info->EPK.len = 0;
        printf(" ME7.8 layout detected\n");
        fill_me78_ident(st);
        break;
    case BIN_ME74:
        st->config.expect_len = 512 * 1024;
        st->config.expect_top = ROMSYS_TOP_ME74;
        printf(" ME7.4 layout detected\n");
        if (!is_part_number(ih, &info->part_number) && info->hw_number.off)
            info->part_number = info->hw_number;
        break;
    case BIN_VAG:
        break;
    }
    return kind;
}

static void release(struct me7sum *st)
{
    if (st->ih.d.p != 0)
        ifree_file(&st->ih);
    if (ReportFile) {
        PrintAllRecords(st, ReportFile);
        fclose(ReportFile);
        ReportFile = NULL;
    }
    FreeAllRecords(st);
    csum_results_free(st);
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

struct csum_stage {
    const char *name;
    void (*run)(struct me7sum *st, int *step);
};

static void stage_romsys(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    //
    // ROMSYS
    //
    printfv(2, "\nStep #%d: Reading ROMSYS ..\n", ++Step);

    if (st->config.romsys==0) {
        FindROMSYS(st, &st->ih);
    }

    if (st->config.romsys) {
        DoROMSYS(st, &st->ih);
    } else {
        printf("Step #%d: ERROR! Skipping ROMSYS.. UNDEFINED\n", Step);
        st->errors_uncorrectable++;
    }


    DEBUG_EXIT_ROMSYS;

    *step_no = Step;
}

static void stage_crc_table(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    //
    // CRC table(s)
    //
    printfv(2, "\nStep #%d: Finding CRC table(s) ..\n", ++Step);
    if (st->config.kind == BIN_ME72 || st->config.kind == BIN_ME78) {
        printfv(2, "Step #%d: Skipping CRC table (not applicable)\n", Step);
    } else {
        FindCRCTab(st, &st->ih);
        if (st->config.crctab[0]) {
            DoCRCTab(st, &st->ih);
        } else if (!st->config.crc_runtime) {
            printf("Step #%d: ERROR! Couldn't find CRC table(s)\n", Step);
            st->errors_uncorrectable++;
        }
    }

    *step_no = Step;
}

static void stage_rsa(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    //
    // RSA
    //
    printfv(2, "\nStep #%d: Reading RSA signatures ..\n", ++Step);

    if (st->config.kind == BIN_ME72 || st->config.kind == BIN_ME78) {
        printfv(2, "Step #%d: Skipping RSA (not applicable)\n", Step);
    } else {
        FindRSAOffsets(st, &st->ih);
        if (st->config.rsa.n && st->config.rsa.s && st->config.rsa.e) {
            FindMD5Ranges(st, &st->ih);
            if (st->config.rsa.md5[0].start && st->config.rsa.md5[0].end) {
                DoRSA(st, &st->ih);
            } else {
                printf("Step #%d: ERROR! Detected RSA signature, but no MD5 regions\n", Step);
                st->errors_uncorrectable++;
            }
        }
    }


    DEBUG_EXIT_RSA;

    *step_no = Step;
}

static void stage_main_data(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    //
    // Main data CRC/checksums if specified
    //
    printfv(2, "\nStep #%d: Reading Main Data CRC/Checksums ..\n", ++Step);

    if (st->config.kind == BIN_ME72 || st->config.kind == BIN_ME78) {
        /* Multipoint checksums sit inside 0x10000..0x1FC03. */
        printfv(2, "Step #%d: calibration CRC32 follows multipoint\n", Step);
    } else if (st->config.kind == BIN_ME74) {
        printfv(2, "Step #%d: boot, calibration, and program CRC32 follow multipoint\n", Step);
    } else {
        FindMainCRCPreBlk(st, &st->ih);
        FindMainCRCBlks(st, &st->ih);
        /* crc0 and crc4 have no stored offset of their own. */
        FindMainCRCOffsets(st, &st->ih);
        FindMainCSMOffsets(st, &st->ih);

        if (st->config.csm_offset && !st->config.csm_bytesum) {
            FindByteSum(st, &st->ih);               /* 8-bit accumulator loop */
        }

        if (st->config.crc[1].r.start && st->config.crc[1].r.end &&
            (st->config.crc[1].offset || st->config.csm_offset)) {
            if (Verbose && st->config.csm_offset) {
                if (st->config.crc[1].offset) {
                    printf(" %s has both main CRC and checksum offsets!\n",
                        st->ih.filename);
                } else {
                    printf("WARNING: %s has no main CRC offset(s) but does have a main checksum offset!\n",
                        st->ih.filename);
                    DoMainCRCs(st, &st->ih);
                }
            }

            /* Note: both CRC and checksum are possible! */
            if (st->config.crc[1].offset) {
                DoMainCRCs(st, &st->ih);
            }

            if (st->config.csm_offset) {
                DoMainCSMs(st, &st->ih);
            }
        } else {
            printf("Step #%d: ERROR! Skipping Main Data checksums ... UNDEFINED\n",
                Step);
#ifdef DEBUG_CRC_MATCHING
            DoMainCRCs(st, &st->ih);
            DoMainCSMs(st, &st->ih);
#endif
            st->errors_uncorrectable++;
        }
    }


    DEBUG_EXIT_CRC;

    *step_no = Step;
}

static void stage_program_pages(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    //
    // ROMSYS Program Pages
    //
    if (st->config.romsys) {
        printfv(2, "\nStep #%d: ROMSYS Program Pages\n", ++Step);
        if (st->config.kind != BIN_ME74 && st->config.romsys_header_ok)
            DoROMSYS_ProgramPages(st, &st->ih);
        else if (st->config.kind == BIN_ME74 || romsys_erased(st, &st->ih))
            printfv(2, "Step #%d: No ROMSYS program pages\n", Step);
        else
            printfv(2, "Step #%d: Skipping ROMSYS Program Pages (header check failed)\n", Step);
    }
    else {
        printf("Step #%d: ERROR! Skipping ROMSYS Program Pages.. UNDEFINED\n", Step);
        st->errors_uncorrectable++;
    }


    DEBUG_EXIT_ROMSYS_PP;

    *step_no = Step;
}

static void stage_background(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    //
    // Background checksums: word-sum descriptors outside the MP table
    //
    printfv(2, "\nStep #%d: Reading Background Checksums ..\n", ++Step);
    if (st->config.kind == BIN_ME72 || st->config.kind == BIN_ME78)
        printfv(2, "Step #%d: Skipping Background Checksums (not applicable)\n", Step);
    else
        DoBgChecksums(st, &st->ih);

    *step_no = Step;
}

static void stage_main_program(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    //
    // Main program checksums
    //
    printfv(2, "\nStep #%d: Reading Main Program Checksums ..\n", ++Step);
    if (st->config.kind != BIN_VAG) {
        printfv(2, "Step #%d: Skipping Main Program Checksums (not applicable)\n", Step);
    } else {
        FindMainProgramOffset(st, &st->ih);
        FindMainProgramFinal(st, &st->ih);

        if (st->config.main_checksum_offset && st->config.main_checksum_final) {
            //DoMainProgramCSM(st, &st->ih, st->config.main_checksum_offset, st->config.main_checksum_final);
            DoMainProgramCSM(st, &st->ih);
        } else if (main_program_absent(&st->ih)) {
            printfv(2, "%sabsent\n", vv_pad(2));
        }
        else {
            printf("Step #%d: ERROR! Skipping Main Program Checksums.. UNDEFINED\n", Step);
            st->errors_uncorrectable++;
        }
    }


    DEBUG_EXIT_MAIN;

    *step_no = Step;
}

static void stage_multipoint(struct me7sum *st, int *step_no)
{
    int Step = *step_no;
    int i, iTemp;

    //
    // Multi point checksums
    //
    printfv(2, "\nStep #%d: Reading Multipoint Checksum Blocks ..\n", ++Step);

    for (i=0;i<2;i++) {
        FindChecksumBlks(st, &st->ih, i, st->config.kind == BIN_ME72);

        if (st->config.multipoint_block_start[i]) {
            int bootrom=0;
            int printed_dots=0;

#ifdef CHECK_BOOTROM_MP
            /* Only check for whitelist in main multipoint block */
            if (i==1)
                bootrom = check_whitelist(st, &st->ih, st->config.multipoint_block_start[i]);
#endif

            /* Images with 2+64 main MP descriptors do not have an end marker */
            for (iTemp=0; iTemp<MAX_MP_BLOCK_LEN; iTemp++) {
                int result=0;
                struct strbuf buf;

                if (iTemp>1) bootrom=0;

                /* mp_checksum stops after index 0x22. The following bytes are fill. */
                if (st->config.kind == BIN_ME74 && iTemp >= ME74_MP_DESCS)
                    break;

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

                if (result == 1) { break; } // end of blocks;
            }
            printfv(1, "%sMultipoint #%d: [%d blocks x <16> = %d bytes]\n",
                vv_lead(1), i+1, iTemp, iTemp*16);
        } else {
            /* VAG: block 0 may legitimately be absent (optional extra CRC table).
             * ME7.2: both blocks are required. */
            if (i!=0 || st->config.kind == BIN_ME72) {
                printf("Step #%d: ERROR! Skipping Multipoint Checksum Block... UNDEFINED\n", Step);
                st->errors_uncorrectable++;
            }
        }
    }

    DEBUG_EXIT_MULTIPOINT;

    /* These ranges cover checksums recorded above, so they run after them. */
    if (st->config.kind == BIN_ME72 || st->config.kind == BIN_ME78)
        calibration_crc32(st);
    if (st->config.kind == BIN_ME74) {
        boot_crc32(st);
        cal_crc32(st);
        program_crc32(st);
    }

    *step_no = Step;
}

static void stage_recheck(struct me7sum *st, int *step_no)
{
    int Step = *step_no;

    /* if (!st->config.readonly) */ {
        int errs;
        printfv(2, "\nStep #%d: Looking for rechecks ..\n", ++Step);
        if ((errs=ProcessRecordDeps(st))) {
            printf("\n*** WARNING! Unsatisfied rechecks. You may have to rerun ME7Sum on this file!\n");
            st->errors_found+=errs;
        }
    }

    *step_no = Step;
}

static int plan_checksums(const struct me7sum *st,
    const struct csum_stage **stage, int *nstage)
{
    static const struct csum_stage plan[] = {
        { "ROMSYS", stage_romsys },
        { "CRC table", stage_crc_table },
        { "RSA", stage_rsa },
        { "Main data", stage_main_data },
        { "Program pages", stage_program_pages },
        { "Background", stage_background },
        { "Main program", stage_main_program },
        { "Multipoint", stage_multipoint },
        { "Rechecks", stage_recheck },
    };
    (void)st;
    *stage = plan;
    *nstage = (int)(sizeof plan / sizeof plan[0]);
    return 0;
}

static void csum_run_all(struct me7sum *st, int *step_no, int stage_limit,
    const struct csum_stage *stage, int nstage)
{
    int i;

    for (i = 0; i < nstage; i++) {
        stage[i].run(st, step_no);
        if (stage_limit && stage_limit <= *step_no)
            return;
    }
}

/*
 * main()
 *
 */
int main(int argc, char **argv)
{
    int Step=0;
    int step=0;
    int epk_only=0;
    char *prog=argv[0];
    char *reportfile=NULL;
    char *input=NULL;
    char *output=NULL;
    int i, c;
    int rsa_seed_rand = 0;
    struct me7sum st_mem;
    struct me7sum *st = &st_mem;
    struct strbuf buf;

    memset(st, 0, sizeof(*st));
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
    printfv(0, "ME7Sum (%s) [Management tool for Bosch ME7.x firmwares]\n",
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
    i=iload_file(&st->ih, input, 0, &buf);
    if (buf.pbuf) {
        if (i || Verbose>1) printf("%s", buf.pbuf);
        free(buf.pbuf);
    }
    if (i) {
        printf("Failed to open firmware file '%s'\n",input);
        st->errors_found++;
        return -1;
    }

    // sanity check: validate firmware file is at least 512kbytes length before proceeding.
    if (st->ih.len != 512*1024 && st->ih.len != 1024*1024) {
        printf("File is an odd size (%d bytes). Are you sure this is a firmware dump?\n",
            (int)st->ih.len);
        st->errors_found++;
        goto out;
    }

    if (st->ih.len == (1024*1024)) {
        /* Check to make sure it isn't a doubled up file or padded
                   with ff or 00 */
        if (memcmp(st->ih.d.u8, st->ih.d.u8+512*1024, 512*1024)==0) {
            printf("File is doubled up 512k dump. Treating as 512k\n");
                st->ih.len=512*1024;
            st->ih.pad = PADDING_DOUBLED;
        } else if (bytecmp(st->ih.d.u8+512*1024, 0xff, 512*1024)==0) {
            printf("File is padded from 512k to 1024k with 0xFF. Treating as 512k\n");
                st->ih.len=512*1024;
            st->ih.pad = PADDING_FF;
        } else if (bytecmp(st->ih.d.u8+512*1024, 0xff, 512*1024-32)==0) {
            printf("File is padded from 512k to 1024k with 0xFF except the last 32 bytes. Treating as 1024k\n");
            st->ih.pad = PADDING_TRY_512K_CRC;
/*
        } else if (bytecmp(st->ih.d.u8+512*1024, 0, 512*1024)==0) {
            printf("File is padded from 512k to 1024k with zeros. Treating as 512k\n");
                st->ih.len=512*1024;
            st->ih.pad = PADDING_00;
*/
        }
    }


    //
    // ROM info
    //

    printfv(2, "\nStep #%d: Reading ROM info ..\n", ++Step);
    FindRomInfo(&st->ih, st);
    detect_bin(st);

    if (st->info.part_number.off) {
        DoRomInfo(&st->ih, st);
    } else {
        printf("Step #%d: ERROR! Skipping ROM info.. UNDEFINED\n", Step);
        st->errors_uncorrectable++;
    }

    if (epk_only) {
        release(st);
        return 0;
    }

    if (step && step<=Step) goto out;

    DEBUG_EXIT_ROM;


    {
        const struct csum_stage *stage;
        int nstage;

        plan_checksums(st, &stage, &nstage);
        csum_run_all(st, &Step, step, stage, nstage);
    }


    //
    // All done!
    //
    print_outcomes(st);
    printfv(1, "\n*** Found %d checksums in %s\n", st->nresult, input);

    if (st->errors_uncorrectable) {
        printf("\n*** ABORTING! %d uncorrectable error(s) in %s! ***\n", st->errors_uncorrectable, input);
        release(st);
        return 1;
    }

    if (output && st->errors_corrected > 0) {
        struct strbuf buf;

        memset(&buf, 0, sizeof(buf));
        printf("\nAttempting to output corrected firmware file '%s'\n",output);
        // write crc corrected file out
        if (st->ih.pad == PADDING_DOUBLED) {
            memcpy(st->ih.d.u8, st->ih.d.u8+512*1024, 512*1024);
        }
        save_file(output,st->ih.d.p,st->ih.pad==PADDING_NONE?st->ih.len:st->ih.len*2, &buf);
        if (buf.pbuf) {
            printf("%s", buf.pbuf);
            free(buf.pbuf);
        }
    }

out:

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
        { "HW Number",    &st->info.hw_number },
        { "SW Number",    &st->info.sw_number },
        { "DME Number",   &st->info.dme_number },
        { NULL, NULL }
    };
    struct ident_field *info;
    int max_len=0;

    if (ih == NULL) return(-1);

    for (info=fields; info->label; info++) {
        if (info->item->off && info->item->len && (int)strlen(info->label) > max_len)
            max_len=(int)strlen(info->label);
    }

    if (!max_len) { return -1; }

    for (info=fields; info->label; info++) {
        char *str_data;
        const struct info_item *item=info->item;
        if (item->off == 0 || item->len == 0)
            continue;

        if (item->off+item->len > ih->len) {
            printf("%s = INVALID OFFSET/LEN 0x%x/%d\n",info->label, item->off, item->len);
            continue;
        }
        str_data=malloc(item->len+1);
        if (!str_data) continue;
        snprintf(str_data, item->len+1, "%.*s", (int)item->len, ih->d.s+item->off);
        printf("%s%-*s : '%s'\n", vv_lead(1), max_len, info->label, str_data);
        free(str_data);
    }
    return 0;
}

static void copy_item(const struct ImageHandle *ih, const struct info_item *it,
    char *dst, size_t n)
{
    size_t len, i;

    dst[0] = 0;
    if (!n || !it->off || !it->len || it->off + it->len > ih->len)
        return;
    len = it->len;
    if (len >= n)
        len = n - 1;
    memcpy(dst, ih->d.s + it->off, len);
    dst[len] = 0;
    while (len && (dst[len - 1] == ' ' || dst[len - 1] == '\0'))
        dst[--len] = 0;
    for (i = 0; dst[i] == ' '; i++)
        ;
    if (i)
        memmove(dst, dst + i, strlen(dst + i) + 1);
}

static void print_ident(const struct ImageHandle *ih, const struct me7sum *st)
{
    char part[64], ver[64], dme[64];
    const char *kind = "VAG";

    copy_item(ih, &st->info.part_number, part, sizeof(part));
    copy_item(ih, &st->info.sw_version, ver, sizeof(ver));
    copy_item(ih, &st->info.dme_number, dme, sizeof(dme));
    switch (st->config.kind) {
    case BIN_ME72: kind = "ME7.2"; break;
    case BIN_ME78: kind = "ME7.8"; break;
    case BIN_ME74: kind = "ME7.4"; break;
    case BIN_VAG: break;
    }
    if (Verbose >= 0)
        printf("%sIdent %s %s %s%s%s\n", vv_pad(1), kind, part, ver,
            dme[0] ? " " : "", dme);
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
int FindData(struct me7sum *st, const struct ImageHandle *ih, const char *what,
    const uint8_t *n, const uint8_t *m, int len,    // needle, mask, len of needle/mask
    int off_l, int off_h,                           // where to find hi/lo (short word offset into find array)
    uint32_t *offset, size_t offset_len,            // array to store discovered offsets, len of array
    uint32_t *where)                                // address of match (ONLY if single match), NULL if not needed
{
    /* Note that off_l and off_h are SHORT WORD offsets, i.e. 1 == 2 bytes */

    int i, found=0;
    uint32_t last_where=0;

    assert((len&1)==0); // make sure its even

    for (i=0;i+len<ih->len;i+=2) {
        i=search_image(ih, i, n, m, len, 2);
        if (i<0) break;
        else {
            int high_shift=16;
            uint16_t low=le16toh(ih->d.u16[i/2+off_l]);
            uint16_t high=le16toh(ih->d.u16[i/2+off_h]);
            uint32_t addr;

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
    }
    if (found==1 && where) *where=last_where;
    return found;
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
    } else {
        static const char sig[]={0xc3, 0x3c, 0x5a, 0x5a, 0xff, 0xff};
        i=0x10000-2;
        if (memcmp(ih->d.u8+i, sig, sizeof(sig))==0) {
            off=i+6;
            printfv(1, "%s%s: found EPK @0x%x, sig 0x%x\n",
                vv_lead(2), ih->filename, off, i);
            if (Verbose>1) {
                fputs(vv_pad(2), stdout);
                hexdump(ih->d.u8+i, 6, "\n\n");
                hexdump(ih->d.u8+i+6, 0x40, "\n");
            }
            ret=0;
        } else {
            off=0;
        }
    }

    if (ret) {
        printfv(2, "%smissing\n", vv_pad(2));
        return ret;
    }

    start = ih->d.s+off+1;

    if (start[1]==0x0a) start+=2;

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
