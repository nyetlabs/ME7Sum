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

#include "os/os.h"  /* IWYU pragma: keep */

#include "crc32.h"
#include "str.h"
#include "utils.h"
#include "range.h"
#include "md5.h"
#include "rsa.h"
#include "me7x.h"

//#define DEBUG_ROM_INFO
//#define DEBUG_ROMSYS_MATCHING
//#define DEBUG_CRC_MATCHING
//#define DEBUG_ROMSYS_PP_MATCHING
//#define DEBUG_RSA_MATCHING
//#define DEBUG_MAIN_MATCHING
//#define DEBUG_MULTIPOINT_MATCHING

#include "debug.h"

#define CHECK_BOOTROM_MP
#define RSA_MODULUS_SIZE        1024
#define RSA_BLOCK_SIZE          (RSA_MODULUS_SIZE/8)

/* Images with 2+64 main mp descriptors do not have an end marker */
#ifdef CHECK_BOOTROM_MP
#define MAX_MP_BLOCK_LEN 66
#else
#define MAX_MP_BLOCK_LEN 64
#endif
#define ME74_MP_DESCS 34 /* mp_checksum walks while index < 0x22 */

// structures
struct ChecksumPair {
    uint32_t        v;      // value
    uint32_t        iv;     // inverse value
};

struct MultipointDescriptor {
    struct Range            r;
    struct ChecksumPair     csum;
};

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

#ifndef __GIT_VERSION
#define __GIT_VERSION "unknown"
#endif


// globals
static FILE *ReportFile = NULL;
#ifdef DEBUG_YES
static int Verbose = 2;
#else
static int Verbose = 0;
#endif

struct ident_field {
    const char *label;
    const struct info_item *item;
};

static int FindRomInfo(const struct ImageHandle *ih, struct me7sum *st);
static int is_part_number(const struct ImageHandle *ih, const struct info_item *ii);
static void release(struct me7sum *st);
static int DoRomInfo(const struct ImageHandle *ih, const struct me7sum *st);

static int FindROMSYS(struct me7sum *st, const struct ImageHandle *ih);
static int romsys_erased(struct me7sum *st, const struct ImageHandle *ih);
static int DoROMSYS(struct me7sum *st, struct ImageHandle *ih); // Startup in RSA, MP; ParamPage in RSA, MP, Main CSM, Main CRC

static int FindMainCRCPreBlk(struct me7sum *st, const struct ImageHandle *ih);
static int FindMainCRCBlks(struct me7sum *st, const struct ImageHandle *ih);
static int FindMainCRCOffsets(struct me7sum *st, const struct ImageHandle *ih);
static int DoMainCRCs(struct me7sum *st, struct ImageHandle *ih); // In ROMSYS Program Pages (sometimes), Main CSM, MP

static int FindByteSum(struct me7sum *st, const struct ImageHandle *ih);
static int FindMainCSMOffsets(struct me7sum *st, const struct ImageHandle *ih);
static int DoMainCSMs(struct me7sum *st, struct ImageHandle *ih); // In Main Program CSM, MP

static int DoROMSYS_ProgramPages(struct me7sum *st, const struct ImageHandle *ih); // In RSA (sometimes, in tuned files), MP

static int FindRSAOffsets(struct me7sum *st, const struct ImageHandle *ih);
static int FindMD5Ranges(struct me7sum *st, const struct ImageHandle *ih);
static int DoRSA(struct me7sum *st, struct ImageHandle *ih); // In Main Program CSM, MP

static int FindCRCTab(struct me7sum *st, const struct ImageHandle *ih);
static int DoCRCTab(struct me7sum *st, struct ImageHandle *ih);

static int FindMainProgramOffset(struct me7sum *st, const struct ImageHandle *ih);
static int main_program_absent(const struct ImageHandle *ih);
static int FindMainProgramFinal(struct me7sum *st, const struct ImageHandle *ih);
static int DoMainProgramCSM(struct me7sum *st, struct ImageHandle *ih); // In MP

static int FindBgChecksums(struct me7sum *st, const struct ImageHandle *ih, uint32_t *offs, int max);
static int FindChecksumBlks(struct me7sum *st, const struct ImageHandle *ih, int which);
static int DoChecksumBlk(struct me7sum *st, struct ImageHandle *ih, uint32_t nStartBlk, struct strbuf *buf, int bootrom, const char *name);
static int DoBgChecksums(struct me7sum *st, struct ImageHandle *ih);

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
    printf("  -e, --epk\n");
    printf("       Print ROM identification and exit\n");
    printf("       (not allowed with outrom.bin)\n");
    exit(status);
}

/* getopt/pgetopt have no long options. Remove --help, --step, and --epk
 * before the short-option loop. Stop at "--". */
static void take_long_opts(int *argc, char **argv, const char *prog,
    int *step, int *epk_only)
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

static int bytecmp(const void *buf, uint8_t byte, size_t len)
{
    int i;
    const uint8_t *p=buf;
    for (i=0;i<len;i++) {
        if (p[i]!=byte)
            return p[i]-byte;
    }
    return 0;
}

#ifdef CHECK_BOOTROM_MP
/* returns 0 if desc[0] and [1] not in bootrom */
/* returns 1 if desc[0] and [1] are in bootrom, updates ih->bootrom_whitelist if whitelisted */
/* returns -1 if not in whitelist AND does not match next pair of non-bootrom descriptors */
static int check_whitelist(struct me7sum *st, struct ImageHandle *ih, uint32_t addr)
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
        printf("ERROR! Inconsistency in non-whitelisted bootrom multipoint descriptors!\n");
        st->errors_uncorrectable++;
        return -1;
    }

    return 1;
}
#endif

/* After EPK and part search. me74_layout rejects an image already marked me72. */
static enum bin_kind detect_bin(struct me7sum *st)
{
    enum bin_kind kind = BIN_VAG;
    struct ImageHandle *ih = &st->ih;
    struct info_config *info = &st->info;

    if (me72_layout(ih, info))
        kind = BIN_ME72;
    st->config.is_me72 = kind == BIN_ME72;
    if (me78_layout(ih))
        kind = BIN_ME78;
    if (me74_layout(st))
        kind = BIN_ME74;
    st->config.is_me72 = kind == BIN_ME72;
    st->config.is_me78 = kind == BIN_ME78;
    st->config.is_me74 = kind == BIN_ME74;

    switch (kind) {
    case BIN_ME72:
        printf(" ME7.2 layout detected\n");
        fill_me72_ident(st);
        break;
    case BIN_ME78:
        /* The C3 3C marker at 0xFFFE is the Bosch ident, not an EPK. */
        info->EPK.off = 0;
        info->EPK.len = 0;
        printf(" ME7.8 layout detected\n");
        fill_me78_ident(st);
        break;
    case BIN_ME74:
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
    printf("\nStep #%d: Reading ROMSYS ..\n", ++Step);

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
    printf("\nStep #%d: Finding CRC table(s) ..\n", ++Step);
    if (st->config.is_me72 || st->config.is_me78) {
        printf("Step #%d: Skipping CRC table (%s - not applicable)\n",
            Step, st->config.is_me78 ? "ME7.8" : "ME7.2");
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
    printf("\nStep #%d: Reading RSA signatures ..\n", ++Step);

    if (st->config.is_me72 || st->config.is_me78) {
        printf("Step #%d: Skipping RSA (%s - not applicable)\n",
            Step, st->config.is_me78 ? "ME7.8" : "ME7.2");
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
    printf("\nStep #%d: Reading Main Data CRC/Checksums ..\n", ++Step);

    if (st->config.is_me72 || st->config.is_me78) {
        /* Multipoint checksums sit inside 0x10000..0x1FC03. */
        printf("Step #%d: calibration CRC32 follows multipoint\n", Step);
    } else if (st->config.is_me74) {
        printf("Step #%d: boot, calibration, and program CRC32 follow multipoint\n", Step);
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
        printf("\nStep #%d: ROMSYS Program Pages\n", ++Step);
        if (!st->config.is_me74 && st->config.romsys_header_ok)
            DoROMSYS_ProgramPages(st, &st->ih);
        else if (st->config.is_me74 || romsys_erased(st, &st->ih))
            printf("Step #%d: No ROMSYS program pages\n", Step);
        else
            printf("Step #%d: Skipping ROMSYS Program Pages (header check failed)\n", Step);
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
    printf("\nStep #%d: Reading Background Checksums ..\n", ++Step);
    if (st->config.is_me72 || st->config.is_me78)
        printf("Step #%d: Skipping Background Checksums (%s - not applicable)\n",
            Step, st->config.is_me78 ? "ME7.8" : "ME7.2");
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
    printf("\nStep #%d: Reading Main Program Checksums ..\n", ++Step);
    if (st->config.is_me72 || st->config.is_me74 || st->config.is_me78) {
        printf("Step #%d: Skipping Main Program Checksums (%s - not applicable)\n",
            Step, st->config.is_me78 ? "ME7.8" : st->config.is_me72 ? "ME7.2" : "ME7.4");
    } else {
        FindMainProgramOffset(st, &st->ih);
        FindMainProgramFinal(st, &st->ih);

        if (st->config.main_checksum_offset && st->config.main_checksum_final) {
            //DoMainProgramCSM(st, &st->ih, st->config.main_checksum_offset, st->config.main_checksum_final);
            DoMainProgramCSM(st, &st->ih);
        } else if (main_program_absent(&st->ih)) {
            printf(" absent\n");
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
    printf("\nStep #%d: Reading Multipoint Checksum Blocks ..\n", ++Step);

    for (i=0;i<2;i++) {
        FindChecksumBlks(st, &st->ih, i);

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
                if (st->config.is_me74 && iTemp >= ME74_MP_DESCS)
                    break;

                memset(&buf, 0, sizeof(buf));
                sbprintf(&buf, "%2d) ",iTemp+1);
                result = DoChecksumBlk(st, &st->ih,
                    st->config.multipoint_block_start[i]+(st->config.multipoint_desc_len*iTemp),
                    &buf, bootrom, "multipoint word sum");
                if (buf.pbuf) {
                    if (iTemp<3 || result<0 || Verbose>0 || iTemp>MAX_MP_BLOCK_LEN-4) {
                        printf("%s", buf.pbuf);
                        printed_dots=0;
                    }
                    else if (!printed_dots) {
                        printed_dots=1;
                        printf(" ..........\n");
                    }
                    free (buf.pbuf);
                }

                if (result == 1) { break; } // end of blocks;
            }
            printf(" Multipoint #%d: [%d blocks x <16> = %d bytes]\n", i+1, iTemp, iTemp*16);
        } else {
            /* VAG: block 0 may legitimately be absent (optional extra CRC table).
             * ME7.2: both blocks are required. */
            if (i!=0 || st->config.is_me72) {
                printf("Step #%d: ERROR! Skipping Multipoint Checksum Block... UNDEFINED\n", Step);
                st->errors_uncorrectable++;
            }
        }
    }

    DEBUG_EXIT_MULTIPOINT;

    /* These ranges cover checksums recorded above, so they run after them. */
    if (st->config.is_me72 || st->config.is_me78)
        calibration_crc32(st);
    if (st->config.is_me74) {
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
        printf("\nStep #%d: Looking for rechecks ..\n", ++Step);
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
    struct me7sum st_mem;
    struct me7sum *st = &st_mem;
    struct strbuf buf;

    memset(st, 0, sizeof(*st));
    INIT_LIST_HEAD(&st->records);
    memset(&buf, 0, sizeof(buf));

    opterr=0;
    take_long_opts(&argc, argv, prog, &step, &epk_only);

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

    // information about the tool
    printf("ME7Sum (%s) [Management tool for Bosch ME7.x firmwares]\n",
        __GIT_VERSION);
    printf("Inspiration from Andy Whittaker's tools and information.\n");
    printf("Written by 360trev and nyet [BSD License Open Source].\n");

    if (Verbose<0) Verbose=0;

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
            fprintf(stderr, "failed to open report file %s: %s\n", reportfile, strerror(errno));
            return -1;
        }
    }

    st->config.base_address = 0x800000;
    st->config.multipoint_desc_len = 0x10;

    // open the firmware file
    printf("\nAttempting to open firmware file '%s'\n",input);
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

    printf("\nStep #%d: Reading ROM info ..\n", ++Step);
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
    printf("\n*** Found %d checksums in %s\n", st->checksums_found, input);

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
        printf(" %-*s : '%s'\n", max_len, info->label, str_data);
        free(str_data);
    }
    return 0;
}

static int DoRomInfo(const struct ImageHandle *ih, const struct me7sum *st)
{
    if (ih == NULL) return(-1);
    return GetRomInfo(ih, st);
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

            if (Verbose>1) {
                printf(" Found possible %s #%d at 0x%x (from 0x%x)\n",
                    what, found+1, addr, i);
            }

            if (addr>st->config.base_address && addr-st->config.base_address<ih->len) {
                if (Verbose>2) {
                    hexdump(ih->d.u8+i-4, 4, " [");
                    hexdump(ih->d.u8+i, len, "] ");
                    hexdump(ih->d.u8+i+1, 4, "\n");
                }

                if (found<offset_len) {
                    offset[found]=addr-st->config.base_address;
                    last_where = i;
                }
                found++;
            } else if (Verbose>1) {
                printf(" %s #%d at 0x%x (from 0x%x) out of range\n",
                    what, found+1, addr, i);
            }
        }
    }
    if (found==1 && where) *where=last_where;
    return found;
}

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

static uint32_t CalcChecksumBlk16(const struct ImageHandle *ih, const struct Range *r)
{
    uint32_t        nChecksum = 0, nIndex;

    for (nIndex = r->start/2; nIndex <= r->end/2; nIndex++) {
        nChecksum+=le16toh(ih->d.u16[nIndex]);
    }

    return nChecksum;
}

static int NormalizeRange(struct me7sum *st, const struct ImageHandle *ih, struct Range *r)
{
    // special case: leave end markers alone
    if (r->start==0xffffffff && r->end==0xffffffff) return 0;

    // We are only reading the ROM. Therefore the start address must be
    // after st->config.base_address. Ignore addresses lower than this and
    // remove the offset for addresses we're interested in.
    if (r->start < st->config.base_address || r->end < st->config.base_address) {
        // The checksum block is outside our range
        printf(" ERROR: INVALID STARTADDDR/ENDADDR 0x%x/0x%x is less than base address 0x%x\n",
            r->start, r->end, st->config.base_address);
        return -1;
    }

    r->start -= st->config.base_address;
    r->end   -= st->config.base_address;

    if (r->start>r->end) {
        // start is after end!
        printf(" ERROR: INVALID STARTADDDR/ENDADDR: 0x%x>0x%x\n", r->start, r->end);
        return -1;
    }

    if (r->start>=ih->len || r->end>=ih->len) {
        // The checksum block is outside our range
        printf(" ERROR: INVALID STARTADDDR/ENDADDR: 0x%x/0x%x is past 0x%x\n", r->start, r->end, (int)ih->len);
        return -1;
    }

    return 0;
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

    printf(" Searching for EPK signature...");

    for (i=0;i<max;i+=2) {
        i=search_image(ih, i, n, m, sizeof(n), 2);
        if (i<0 || i>max) break;
        low = le16toh(ih->d.u16[i/2+1]);
        high = le16toh(ih->d.u16[i/2+3])>>8;    /* page byte; low byte is opcode 0x09 */
        off = (high<<16) | low;
        if (off<st->config.base_address || off+sizeof(n) > st->config.base_address+ih->len) {
            printf(" ERROR: INVALID ADDR 0x%x\n", off);
            break;
        }
        off -= st->config.base_address;
        if (Verbose) {
            printf( "%s: possible EPK @0x%x, ASM @0x%x\n", ih->filename, off, i);
            if (Verbose>1) {
                hexdump(ih->d.u8+i-4, 4, "[");
                hexdump(ih->d.u8+i, sizeof(n), "]");
                hexdump(ih->d.u8+i+sizeof(n), 4,  "\n\n");
                hexdump(ih->d.u8+off, 0x40, "\n");
            }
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
            if (Verbose) {
                printf(" %s: found EPK @0x%x, sig 0x%x\n", ih->filename, off, i);
                if (Verbose>1) {
                    hexdump(ih->d.u8+i, 6, "\n\n");
                    hexdump(ih->d.u8+i+6, 0x40, "\n");
                }
            }
            ret=0;
        } else {
            off=0;
        }
    }

    if (ret) {
        printf("missing\n");
        return ret;
    }

    start = ih->d.s+off+1;

    if (start[1]==0x0a) start+=2;

    for (len=1;len<0x40;len++) {
        if (start[len-1]=='/' && start[len]==(char)0xff) break;
    }

    if (len>=0x40) {
        printf("missing\n");
        return -1;
    }

    st->info.EPK.off=start-ih->d.s;
    st->info.EPK.len=len;

    printf("OK\n");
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
        printf("%d: '%s'\n", ret, buf);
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

    printf(" Searching for ECUID table...");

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
                    printf("0 %d:", i);
                    dump_string_desc(st, ih, d0+i);
                    printf("\n");
                }
            }
            if (found>1) {
                for (i=0; i<30; i++) {
                    if (d1[i].tag==6) {
                        printf("1 %d:", i);
                        dump_string_desc(st, ih, d1+i);
                        printf("\n");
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
            printf("missing\n");
            return 0;
        }
        printf("OK\n");
        return 0;
    }

    if (found>1) {
        printf("Too many matches (%d). ECUID table find failed\n", found);
    }

    printf("%d matches, missing\n", found);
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


static int FindRSAOffsets(struct me7sum *st, const struct ImageHandle *ih)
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

        printf(" Searching for RSA offset #%d...", i);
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

            printf("OK\n");
            continue;
        }

        if (found>(i?1:2)) {
            DEBUG_RSA("%d: Too many matches (%d). RSA find failed\n", i, found);
            continue;
        }

        printf("missing\n");
        ret=-1;
    }

    if (ret) return ret;

    if (s+RSA_BLOCK_SIZE>=ih->len) return -1;
    if (n+RSA_BLOCK_SIZE>=ih->len) return -1;
    if (e+4+RSA_BLOCK_SIZE>=ih->len) return -1;

    exponent=ntohl(*(uint32_t*)(ih->d.u8+e));

    if (exponent!=3) return -1;

    st->config.rsa.s=s;
    st->config.rsa.n=n;
    st->config.rsa.e=e;
    st->config.rsa.ds=e+4;
    st->config.rsa.exponent=exponent;

    printf("         Signature: @%x-%x\n", s, s+RSA_BLOCK_SIZE);
    printf("           Modulus: @%x-%x\n", n, n+RSA_BLOCK_SIZE);
    printf("          Exponent: @%x = %d\n", e, exponent);
    if (Verbose) {
        printf(" Default Signature: @%x-%x\n", e+4, e+4+RSA_BLOCK_SIZE);
    }

    return 0;
}

static int FindMD5Ranges(struct me7sum *st, const struct ImageHandle *ih)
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

    printf(" Searching for MD5 ranges...");
    for (i=0;i+sizeof(needle)+2<ih->len;i+=2) {
        i=search_image(ih, i, needle, mask, sizeof(needle), 2);
        if (i<0) break;
        found++;
        DEBUG_RSA(" Found possible MD5 ASM #%d @0x%x\n", found, i);
        addr=i;
    }

    if (found!=1) {
        printf("missing\n");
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

    printf("OK\n");

    printf(" MD5 Block Offset Table @%05x [%d bytes]:\n",
        table, count * 2 * (int)sizeof(uint32_t));

    return 0;
}

static int mpz_export_buf(uint8_t *buf, int len, mpz_t x)
{
    size_t size = (mpz_sizeinbase(x, 256));
    int off = len-size;

    if (size>len) {
        printf("size %d>len %d\n", (int)size, len);
        return -1;
    }

    /* pad with zeros */
    if (off>0) memset(buf, 0, off);

    mpz_export(buf+off, &size, 1, 1, 0, 0, x);

    return size;
}

static int rsa_block_pad(uint8_t *blk, const uint8_t *data, int len)
{
    if (len+3>RSA_BLOCK_SIZE) {
        if (Verbose)
            printf("Data too long %d+3>%d\n", len, RSA_BLOCK_SIZE);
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
        if (Verbose>1)
            printf("bad prefix [%x %x]!\n", blk[0], blk[1]);
        return 0;
    }

    for (i=2;blk[i] && i<RSA_BLOCK_SIZE-len;i++);

    if (i+1<11) {
        printf(" ERROR: Only %d bytes of padding (expected at least 11)\n", i+1);
        hexdump(blk, RSA_BLOCK_SIZE, "\n");
        return -1;
    }

    if (len+i+1<RSA_BLOCK_SIZE) {
        if (Verbose) {
            printf(" Warning: Padded block is only %d (%d+%d+1) bytes of %d\n", len+i+1, len, i, RSA_BLOCK_SIZE);
            hexdump(blk, RSA_BLOCK_SIZE, "\n");
        }
    }

    if (blk[i]!=0) {
        if (Verbose)
            printf("no null term! %x [%x] %x\n",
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
    ret=generate_keys(&ku, &kp);
    if (ret) goto out;

    if (Verbose>1) {
        printf("\n");
        printf("---------------Private Key-----------------\n");
        printf("kp.n is [%s]\n", mpz_get_str(NULL, 16, kp.n));
        printf("kp.e is [%s]\n", mpz_get_str(NULL, 16, kp.e));
        printf("---------------Public Key------------------\n");
        printf("ku.n is [%s]\n", mpz_get_str(NULL, 16, ku.n));
        printf("ku.e is [%s]\n", mpz_get_str(NULL, 16, ku.e));
        printf("ku.d is [%s]\n", mpz_get_str(NULL, 16, ku.d));
        printf("ku.p is [%s]\n", mpz_get_str(NULL, 16, ku.p));
        printf("ku.q is [%s]\n", mpz_get_str(NULL, 16, ku.q));
    }

    /* put new modulus in place */
    memset(n, 0, sizeof(n));
    mpz_export_buf(n, sizeof(n), kp.n);
    if (Verbose>1) {
        printf("new n is:\n");
        hexdump(msg, RSA_BLOCK_SIZE, "\n");
    }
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

    if (Verbose>1) {
        printf("padded md5 is:\n");
        hexdump(msg, RSA_BLOCK_SIZE, "\n");
        printf("new sig is:\n");
        hexdump(sig, RSA_BLOCK_SIZE, "\n");
    }

    /* verify that the signature will generate the new MD5 with new pub key */
    block_encrypt(C, M, kp);
    memset(nmsg, 0, sizeof(nmsg));
    mpz_export_buf(nmsg, sizeof(nmsg), C);

    if (Verbose>1) {
        printf("new padded md5 is:\n");
        hexdump(nmsg, RSA_BLOCK_SIZE, "\n");
    }

    if (memcmp(msg, nmsg, sizeof(msg))==0) {
        memcpy(ih->d.u8+st->config.rsa.s, sig, RSA_BLOCK_SIZE);
    } else {
        printf("padded md5 is:\n");
        hexdump(msg, RSA_BLOCK_SIZE, "\n");
        printf("new padded md5 is:\n");
        hexdump(nmsg, RSA_BLOCK_SIZE, "\n");
        printf("FAILED\n");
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

static int DoRSA(struct me7sum *st, struct ImageHandle *ih)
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

    if (Verbose>1) {
        printf("modulus:\n");
        hexdump(ih->d.u8+st->config.rsa.n, RSA_BLOCK_SIZE, "\n");
        printf("signature:\n");
        hexdump(ih->d.u8+st->config.rsa.s, RSA_BLOCK_SIZE, "\n");
    }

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

    if (Verbose>1) {
        printf("sig->padded MD5:\n");
        hexdump(buf, RSA_BLOCK_SIZE, "\n");
        printf("defsig->padded MD5:\n");
        hexdump(dbuf, RSA_BLOCK_SIZE, "\n");
    }

    st->checksums_found ++;

    MD5_Init(&ctx);
    for (i=0;i<MD5_MAX_BLKS;i++) {
        int len=st->config.rsa.md5[i].end-st->config.rsa.md5[i].start+1;
        if (len>0) {
            AddRange(st, rrn, st->config.rsa.md5+i);
            AddRange(st, rrs, st->config.rsa.md5+i);
            printf(" %d) 0x%08X-0x%08X\n", i+1,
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

    if (rsa_block_unpad(md5, 16, buf))
        st->errors_uncorrectable++;
    else {
        printf(" EncrMD5: ");
        hexdump(md5, 16, "\n");
    }

    printf(" CalcMD5: ");
    hexdump(calc_md5, 16, "\n");

    if (memcmp(md5, calc_md5, 16)) {
        st->errors_found++;
        if (st->config.readonly) {
            printf(" @%x-%x sig ** NOT OK **\n", st->config.rsa.s, st->config.rsa.s+RSA_BLOCK_SIZE);
            printf(" @%x-%x mod ** NOT OK **\n", st->config.rsa.n, st->config.rsa.n+RSA_BLOCK_SIZE);
            return -1;
        } else {
            if (RSASign(st, ih)) {
                st->errors_uncorrectable++;
                printf(" ** UNFIXABLE **\n");
            } else {
                st->errors_corrected++;
                printf(" ** FIXED **\n");
            }
        }
    } else {
        printf("  OK\n");
    }

    return 0;
}

static int FindROMSYS(struct me7sum *st, const struct ImageHandle *ih)
{
    /* autodetect? */
    /* verify stuff is in range? */
    st->config.romsys=0x8000;
    return 0;
}

struct ROMSYSDescriptor {
    uint32_t                res00_07[2];            /* +0x00-0x07 */
    uint32_t                sections_off;           /* +0x08 flash_sections_table offset */
    uint32_t                checksums_off;          /* +0x0C flash_checksums_table offset */

    uint32_t                all_param_sum_p;        /* +0x10 */
    uint32_t                flash_top;              /* +0x14 absolute ROM end address */
    uint32_t                res18_1F[2];            /* +0x18-0x1F */

    uint32_t                res20_2F[4];            /* +0x20-0x2F */

    struct Range    all_param;                      /* +0x30-0x37 */
    uint32_t                startup_sum;            /* +0x38 */
    uint32_t                program_pages_csum;     /* +0x3C */
};

/*
 * Require the layout DoROMSYS_* hardcodes, and a flash top that matches the
 * file length. One uncorrectable error covers every disagreeing word.
 * Returns 0 and sets st->config.romsys_header_ok on success.
 */
static int CheckROMSYSHeader(struct me7sum *st, const struct ImageHandle *ih, const struct ROMSYSDescriptor *desc)
{
    int ok = 1;

    st->config.romsys_header_ok = 0;

    if (desc->sections_off != ROMSYS_SECTIONS_OFF) {
        printf(" ** ERROR! ROMSYS +0x08 sections offset 0x%08X, expected 0x%08X **\n",
            desc->sections_off, ROMSYS_SECTIONS_OFF);
        ok = 0;
    }
    if (desc->checksums_off != ROMSYS_CHECKSUMS_OFF) {
        printf(" ** ERROR! ROMSYS +0x0C checksums offset 0x%08X, expected 0x%08X **\n",
            desc->checksums_off, ROMSYS_CHECKSUMS_OFF);
        ok = 0;
    }

    if (st->config.is_me72 || st->config.is_me78) {
        uint32_t want_len = st->config.is_me78 ? 1024*1024 : 512*1024;
        if (ih->len != want_len || desc->flash_top != ROMSYS_TOP_ME72) {
            printf(" ** ERROR! ROMSYS +0x14 flash top 0x%08X (file %u bytes), expected 0x%08X on a %s image **\n",
                desc->flash_top, (unsigned)ih->len, ROMSYS_TOP_ME72,
                st->config.is_me78 ? "1MB ME7.8" : "512KB ME7.2");
            ok = 0;
        }
    } else if (ih->len == 512*1024) {
        uint32_t expect = st->config.is_me74 ? ROMSYS_TOP_ME74 : ROMSYS_TOP_512K;
        if (desc->flash_top != expect) {
            printf(" ** ERROR! ROMSYS +0x14 flash top 0x%08X, expected 0x%08X for a 512KB image **\n",
                desc->flash_top, expect);
            ok = 0;
        }
    } else if (ih->len == 1024*1024) {
        if (desc->flash_top != ROMSYS_TOP_1MB) {
            printf(" ** ERROR! ROMSYS +0x14 flash top 0x%08X, expected 0x%08X for a 1MB image **\n",
                desc->flash_top, ROMSYS_TOP_1MB);
            ok = 0;
        }
    } else {
        printf(" ** ERROR! ROMSYS header: file length %u is not 512KB or 1MB **\n",
            (unsigned)ih->len);
        ok = 0;
    }

    if (!ok) {
        st->errors_uncorrectable++;
        printf(" Skipping ROMSYS sums\n");
        return -1;
    }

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

    printf(" Startup section: word[0x008000]+word[0x00FFFE]\n");
    printf(" @%05x Add=0x%08X CalcAdd=0x%08X", off,
        nCalcStartupSum, desc->startup_sum);

    st->checksums_found ++;

    if (nCalcStartupSum != desc->startup_sum) {
        st->errors_found++;
        if (st->config.readonly) {
            printf(" ** NOT OK **\n");
            return -1;
        } else {
            uint32_t *p32 = (uint32_t *)(ih->d.u8 + off);
            *p32=le32toh(nCalcStartupSum);
            st->errors_corrected++;
            printf(" ** FIXED **\n");
        }
    } else {
        printf("  ADD OK\n");
    }

    return 0;
}

static uint32_t ProgramPageSum(struct me7sum *st, const struct ImageHandle *ih, const struct Range *r, struct ReportRecord *rr)
{
    uint32_t sum=0;
    int addr;
    for (addr=r->start;addr<r->end;addr+=8*1024) {
        uint16_t *p16[2];
        p16[0]=(uint16_t *)(ih->d.u8+addr);             /* first word of page */
        AddRangeStartLength(st, rr, addr, 2);
        p16[1]=(uint16_t *)(ih->d.u8+addr+8*1024-2);    /* last word of page */
        AddRangeStartLength(st, rr, addr+8*1024-2, 2);
        if (Verbose>4)
            printf("      word[0x%06X]+word[0x%06X]\n",
                addr, addr+8*1024-2);
        sum+=le16toh(*p16[0]) + le16toh(*p16[1]);
    }
    return sum;
}

static int DoROMSYS_ProgramPages(struct me7sum *st, const struct ImageHandle *ih)
{
    uint32_t nCalcProgramPagesSum;
    struct Range r;
    int off = st->config.romsys + offsetof(struct ROMSYSDescriptor, program_pages_csum);
    uint32_t *p32 = (uint32_t *)(ih->d.u8 + off);
    struct ReportRecord *rr;
    uint32_t prog_end;

    /*
     * Read upper program page boundary from ROMSYS+0x14 (flash_top).
     * This field stores the absolute ROM end address (e.g. 0x0083FFFF for
     * VAG 256k, 0x0087FFFF for VAG 512k, 0x00837FFF for ME7.2).
     * Subtracting base_address gives the ROM-file offset.  Fallback to
     * ih->len-1 if the stored value is out of range (e.g. zeroed header).
     */
    {
        const struct ROMSYSDescriptor *rs =
            (const struct ROMSYSDescriptor *)(ih->d.u8 + st->config.romsys);
        uint32_t prog_end_abs = le32toh(rs->flash_top);
        if (prog_end_abs > st->config.base_address &&
            prog_end_abs - st->config.base_address < ih->len) {
            prog_end = prog_end_abs - st->config.base_address;
        } else {
            prog_end = ih->len - 1;  /* safe fallback */
        }
    }

    printf(" Program pages: 8k page first+last in 0x0000-0xFFFF and 0x20000-0x%X\n",
        prog_end);

    rr = CreateRecord(st, "page ends", off, 4);

    r.start=0x00000; r.end=0x0FFFF;
    nCalcProgramPagesSum=ProgramPageSum(st, ih, &r, rr);

    r.start=0x20000; r.end=prog_end;
    nCalcProgramPagesSum+=ProgramPageSum(st, ih, &r, rr);

    printf(" @%06x Add=0x%06X CalcAdd=0x%06X", off, nCalcProgramPagesSum, *p32);

    st->checksums_found ++;

    if (nCalcProgramPagesSum != *p32) {
        st->errors_found++;
        if (st->config.readonly) {
            printf(" ** NOT OK **\n");
            return -1;
        } else {
            *p32=le32toh(nCalcProgramPagesSum);
            st->errors_corrected++;
            printf(" ** FIXED **\n");
        }
    } else {
        printf("  ADD OK\n");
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
        printf(" ERROR: INVALID ADDR 0x%x\n", desc->all_param_sum_p);
        return -1;
    }

    off = desc->all_param_sum_p-st->config.base_address;
    rr = CreateRecord(st, "param page word pair", off, 4);

    p32 = (uint32_t *)(ih->d.u8 + off);
    nAllParamSum=le32toh(*p32);

    NormalizeRange(st, ih, &desc->all_param);

    AddRangeStartLength(st, rr, desc->all_param.start, 2);
    AddRangeStartLength(st, rr, desc->all_param.end, 2);

    r16[0]=(uint16_t *)(ih->d.u8 + desc->all_param.start);
    r16[1]=(uint16_t *)(ih->d.u8 + desc->all_param.end);
    nCalcAllParamSum = le16toh(*r16[0])+le16toh(*r16[1]);

    printf(" All param page: word[0x%06X]+word[0x%06X]\n",
        desc->all_param.start, desc->all_param.end);
    printf(" @%06x Add=0x%06X CalcAdd=0x%06X", off,
        nAllParamSum, nCalcAllParamSum);

    st->checksums_found ++;

    if (nCalcAllParamSum != nAllParamSum) {
        st->errors_found++;
        if (st->config.readonly) {
            printf(" ** NOT OK **\n");
            return -1;
        } else {
            *p32=le32toh(nCalcAllParamSum);
            st->errors_corrected++;
            printf(" ** FIXED **\n");
        }
    } else {
        printf("  ADD OK\n");
    }

    return 0;
}

static int romsys_erased(struct me7sum *st, const struct ImageHandle *ih)
{
    if (!st->config.romsys || st->config.romsys+sizeof(struct ROMSYSDescriptor)>ih->len)
        return 0;

    return bytecmp(ih->d.u8+st->config.romsys, 0xff, sizeof(struct ROMSYSDescriptor))==0;
}

static int DoROMSYS(struct me7sum *st, struct ImageHandle *ih)
{
    struct ROMSYSDescriptor desc;
    int result = 0;

    if (ih->d.u16[0]==0) {
        printf(" ** ERROR! First word is zero... corrupted bin? **\n");
        st->errors_uncorrectable++;
    }

    memcpy_from_le32(&desc, ih->d.u8+st->config.romsys, sizeof(desc));

    if (romsys_erased(st, ih)) {
        printf(" No ROMSYS block\n");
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
            if (Verbose>1) {
                printf(" Found possible CRC table #%d @0x%06x\n", found+1, i);
            }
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
        printf("ref #%d %08X @0x%06x\n", ++found, addr, i);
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
            printf("*** WARNING: %s @0x%06x, CRC[0]=%08X in %s\n",
                how, off[i], crc0, ih->filename);
            continue;
        }
        st->config.crctab[found++]=off[i];
    }
    return found;
}

static int FindCRCTab(struct me7sum *st, const struct ImageHandle *ih)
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


    printf(" Searching for CRC table(s)...");
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "CRC table", needle0, mask0, sizeof(needle0), 1, 3, off, 2, &where);

    if (found<1 || found>2)
        found=FindData(st, ih, "CRC table", needle1, mask1, sizeof(needle1), 1, 3, off, 2, &where);

    no_walk = (found<1);

    if (found<1 || found>2)
        printf("missing\n");
    else
        found=store_crc_tab(st, ih, off, found, "ASM detect");

    if (found<1 || found>2) {
        int temp=crc_table_fallback(ih, off);
        printf(" Searching for CRC table(s) using fallback...");
        found=(temp>=1 && temp<=2) ? store_crc_tab(st, ih, off, temp, "fallback") : 0;
        if (found<1) {
            if (no_walk && crc_table_runtime(ih)) {
                st->config.crc_runtime = 1;
                printf("generated at runtime\n");
                return 0;
            }
            printf("UNDEFINED\n");
            return -1;
        }

        for (i=0;i<found;i++)
            locate_helper(st, ih, st->config.crctab[i]);

        printf("*** WARNING: ASM detect failed, fell back (found %d) in %s\n",
            found, ih->filename);
    }

    printf("OK\n");
    return 0;
}

static int DoCRCTab(struct me7sum *st, struct ImageHandle *ih)
{
    uint8_t letab[1024];
    int i;

    assert(sizeof(letab)==sizeof(crc32_tab));

    memcpy_to_le32(letab, crc32_tab, sizeof(letab));

    for (i=0;i<2;i++) {
        if (!st->config.crctab[i]) continue;
        CreateRecord(st, "CRC32 table", st->config.crctab[i], sizeof(letab));
        if (memcmp(ih->d.u8+st->config.crctab[i], letab, sizeof(letab))) {
            printf(" CRC table #%d: ", i);
            st->errors_found++;
            if (Verbose>2) {
                hexdump(ih->d.u8+st->config.crctab[i], 1024, "\n");
                hexdump(letab, 1024, "\n");
            }
            if (st->config.readonly) {
                printf(" ** NOT OK - TUNER MODIFIED? **\n");
                return -1;
            }
            memcpy(ih->d.u8+st->config.crctab[i], letab, sizeof(letab));
            st->errors_corrected++;
            printf(" ** FIXED - WARNING: REVERTED TUNER MODIFICATION! **\n");
        }
    }

    printf(" CRC table(s) OK\n");
    return 0;
}

static int FindMainCRCPreBlk(struct me7sum *st, const struct ImageHandle *ih)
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

    printf(" Searching for main data CRC pre block...");
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "CRC pre block", needle, mask, sizeof(needle), 1, 3, &offset, 1, &where);

    if (found==1) {
        // crc0 is reserved for pre-region
        st->config.crc[0].r.start=offset;
        st->config.crc[0].r.end=offset+(ih->d.u8[where+9]>>4)-1;    // s
        DEBUG_CRC("Found %s #%d 0x%x-0x%x (0x%x): ", "CRC pre block", 0, offset, st->config.crc[0].r.end, where);

        printf("OK\n");
        return 0;
    }

    if (found>1) {
        DEBUG_CRC("Too many matches (%d). CRC/csum block start find failed\n", found);
    }

    printf("missing\n");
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

static int FindMainCRCBlks(struct me7sum *st, const struct ImageHandle *ih)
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

    printf(" Searching for main data CRC/csum blocks...");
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

    printf("%s\n", (ret0||ret1)?"FAIL":"OK");
    return ret0||ret1;
}

#ifdef DEBUG_CRC_MATCHING
#define MAX_CRC_OFFSETS 10
#else
#define MAX_CRC_OFFSETS MAX_CRC_BLKS
#endif
static int FindMainCRCOffsets(struct me7sum *st, const struct ImageHandle *ih)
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

    printf(" Searching for main data CRC offsets...");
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
        printf("missing\n");
        return -1;
    }

    /* if we found exactly 3 crc values, and region 4 exists, use region 3's crc for calcing 3+4 */
    if (st->config.crc[4].r.start && st->config.crc[4].r.end) {
        st->config.crc[4].offset=st->config.crc[3].offset;
        st->config.crc[3].offset=0;
    }

    printf("OK\n");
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
static int FindByteSum(struct me7sum *st, const struct ImageHandle *ih)
{
    static const uint8_t n[] = {
        0xDC, 0x09, 0xA9, 0x88, 0xC0, 0x8A, 0xE0, 0x0B,
        0xD4, 0x40, 0x04, 0x00, 0xD4, 0x50, 0x06, 0x00,
        0x00, 0x4A, 0x10, 0x5B, 0xC4, 0x40, 0x04, 0x00,
        0xC4, 0x50, 0x06, 0x00, 0x08, 0x81, 0x18, 0x90
    };
    int found = 0;
    int i;

    printf(" Searching for main data byte sum...");

    for (i = 0; i + (int)sizeof(n) < (int)ih->len; i += 2) {
        i = search_image(ih, i, n, NULL, sizeof(n), 2);
        if (i < 0)
            break;
        found++;
    }

    if (found < 1) {
        printf("missing\n");
        return -1;
    }

    st->config.csm_bytesum = 1;
    printf("OK\n");

    return 0;
}

static int FindMainCSMOffsets(struct me7sum *st, const struct ImageHandle *ih)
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

    printf(" Searching for main data checksum offsets...");
    DEBUG_FLUSH_CRC;

    found=FindData(st, ih, "Checksum offset", needle0, mask, sizeof(needle0), 2, 4, &offset, 1, NULL);

    if (found<1) {
        /* try alternate pattern */
        found=FindData(st, ih, "Checksum offset", needle1, mask, sizeof(needle1), 2, 4, &offset, 1, NULL);
        if (found!=1) {
            printf("missing\n");
            return -1;
        }
    } else if (found>1) {
        DEBUG_CRC("Did not find exactly 1 match (got %d). Checksum offset find failed\n", found);
        printf("missing\n");
        return -1;
    }

    DEBUG_CRC("Found checksum offset at 0x%x\n", offset);
    st->config.csm_offset=offset;
    printf("OK\n");
    return 0;
}

static int DoMainCRCs(struct me7sum *st, struct ImageHandle *ih)
{
    int result=0;
    int i;
    uint32_t nCalcCRCSeed = 0;

    printf(" Main CRCs:\n");
    for (i=0; i<5; i++) {
        if (st->config.crc[i].r.start && st->config.crc[i].r.end) {
            uint32_t nStart = st->config.crc[i].r.start;
            size_t nLen = st->config.crc[i].r.end - st->config.crc[i].r.start + 1;
            uint32_t nCRCAddr = st->config.crc[i].offset;
            uint32_t nCRC;
            uint32_t nCalcCRC;
            uint32_t *p32;

            nCalcCRC = crc32(nCalcCRCSeed, ih->d.u8+nStart, nLen);

            printf(" %d) 0x%06X-0x%06X", i, st->config.crc[i].r.start, st->config.crc[i].r.end);

            if (nCRCAddr+4>ih->len) {
                printf(" @%05x INVALID ADDRESS\n", nCRCAddr);
            } else if (nCRCAddr) {
                struct ReportRecord *rr = CreateRecord(st, "CRC32 blocks", nCRCAddr, 3);
                AddRangeStartLength(st, rr, nStart, nLen);

                /* possibly unaligned, so we cant do tricks wtih ih->d.u32 */
                p32=(uint32_t *)(ih->d.u8 + nCRCAddr);
                nCRC=le32toh(*p32);

                printf(" @%05x CRC: %08X CalcCRC: %08X%s", nCRCAddr, nCRC, nCalcCRC, nCalcCRCSeed?"(r)":"   ");
                st->checksums_found ++;

                if (nCalcCRC != nCRC) {
                    st->errors_found++;
                    if (st->config.readonly) {
                        printf(" ** NOT OK **\n");
                        result|=-1;
                    } else {
                        *p32=le32toh(nCalcCRC);
                        st->errors_corrected++;
                        printf(" ** FIXED **\n");
                    }
                } else {
                    printf(" CRC OK\n");
                }
            } else {
                printf("                      CalcCRC: %08X%s\n", nCalcCRC, nCalcCRCSeed?"(r)":"   ");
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

static int DoMainCSMs(struct me7sum *st, struct ImageHandle *ih)
{
    int result=0;
    int i;
    uint32_t nCalcCSM = 0;
    uint32_t nCSMAddr = st->config.csm_offset;
    uint32_t *p32;
    uint32_t nCSM, nCSMinv;
    struct ReportRecord *rr;

    if (nCSMAddr+4>ih->len) {
        printf(" @%05x INVALID ADDRESS\n", nCSMAddr);
        return -1;
    }

    /* possibly unaligned, so we cant do tricks wtih ih->d.u32 */
    p32 =(uint32_t *)(ih->d.u8 + nCSMAddr);
    nCSM = le32toh(p32[0]);
    nCSMinv = le32toh(p32[1]);

    printf(" Main Checksums:\n");
    rr = CreateRecord(st, "byte sum", nCSMAddr, 3);

    for (i=1; i<5; i++) {
        if (st->config.crc[i].r.start && st->config.crc[i].r.end) {
            AddRange(st, rr, &st->config.crc[i].r);
            printf(" %d) 0x%06X-0x%06X", i,
                st->config.crc[i].r.start, st->config.crc[i].r.end);

            /* 8-bit accumulator. FindByteSum selects this when its loop is present;
             * the main checksum is a byte sum on images without that loop too. */
            nCalcCSM += CalcChecksumBlk8(ih, &st->config.crc[i].r);

            printf(" CalcCSM: %08X\n", nCalcCSM);
        }
    }

    printf(" @%05x CSM: %08X CalcCSM: %08X", nCSMAddr, nCSM, nCalcCSM);
    st->checksums_found ++;

    if (nCalcCSM != nCSM) {
        st->errors_found++;
        if (st->config.readonly) {
            printf(" ** NOT OK **\n");
            result|=-1;
        } else {
            p32[0]=le32toh(nCalcCSM);
            p32[1]=le32toh(~nCalcCSM);
            st->errors_corrected++;
            printf(" ** FIXED **\n");
        }
    } else if (nCSM != ~nCSMinv) {
        printf(" @%05x CSM: %08X CSMinv: %08X (%08X)", nCSMAddr, nCSM, nCSMinv, ~nCSMinv);

        st->errors_found++;
        if (st->config.readonly) {
            printf(" ** NOT OK **\n");
            result|=-1;
        } else {
            p32[1]=le32toh(~nCSM);
            st->errors_corrected++;
            printf(" ** FIXED **\n");
        }
    } else {
        printf(" OK\n");
    }
    return result;
}

static int FindMainProgramOffset(struct me7sum *st, const struct ImageHandle *ih)
{
    int i, found=0, offset=0;
    uint32_t needle[4];
    uint32_t mask[4];

    printf(" Searching for main program checksum..");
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
        printf("OK\n");
        return 0;
    } else if (found>1) {
        DEBUG_MAIN("Found %d main block descriptor matches\n", found);
    }

    printf("FAIL\n");
    return -1;
}

static int main_program_absent(const struct ImageHandle *ih)
{
    const uint8_t *p;
    uint16_t mark;

    if (ih->len<0x20) return 0;

    p=ih->d.u8+ih->len-0x20;

    if (bytecmp(p, 0xff, 0x1e)!=0) return 0;

    memcpy(&mark, p+0x1e, sizeof(mark));

    return le16toh(mark)==0xA5A5;
}

static int FindMainProgramFinal(struct me7sum *st, const struct ImageHandle *ih)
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
static int DoMainProgramCSM(struct me7sum *st, struct ImageHandle *ih)
{
    int errors=0;
    struct Range r[2];
    struct ChecksumPair csum;
    uint32_t nCsumAddr = st->config.main_checksum_final;
    uint32_t nCalcChksum;
    uint32_t nCalcChksum2;
    int inside=0;

    struct ReportRecord *rr = CreateRecord(st, "main program word sum", nCsumAddr, 8);

    printf(" ROM Checksum Block Offset Table @%05x [16 bytes]:\n",
        st->config.main_checksum_offset);

    // C16x processors are little endian
    // copy from (le) buffer into our descriptor
    memcpy_from_le32(r, ih->d.u8+st->config.main_checksum_offset, sizeof(r));

    if (NormalizeRange(st, ih, r) || NormalizeRange(st, ih, r+1) ||
        r[0].start==0xffffffff || r[1].start==0xffffffff) {
        printf(" ERROR! BAD MAIN CHECKSUM DESCRIPTOR(s)\n");
        st->errors_uncorrectable++;
        return -1;
    }

    // block 1. The hole before block 2 is skipped, so it stays unregistered.
    nCalcChksum = CalcChecksumBlk16(ih, &r[0]);
    printf(" 1) 0x%06X-0x%06X CalcChk: %08X\n", r[0].start, r[0].end, nCalcChksum);
    AddRange(st, rr, &r[0]);

    if (r[0].end + 1 != r[1].start) {
        struct Range sr={};
        uint32_t ss, sc;
        sr.start = r[0].end+1;
        sr.end = r[1].start-1;
        ss = CalcChecksumBlk16(ih, &sr);
        sc = crc32(0, ih->d.u8+sr.start, sr.end-sr.start+1);
        printf("    0x%06X-0x%06X CalcChk: %08X CalcCRC: %08X SKIPPED\n",
            sr.start, sr.end, ss, sc);
    }

    // C16x processors are little endian
    // copy from (le) buffer
    memcpy_from_le32(&csum, ih->d.u8+nCsumAddr, sizeof(csum));

    // block 2
    /* test if checksum is inside block, if so, mark it */
    if (nCsumAddr+8 >= r[1].start && nCsumAddr <= r[1].end) inside++;

    AddRange(st, rr, &r[1]);
    if (inside && csum.iv != ~csum.v) {
        // if csum inside and iv!=~v, pre-correct iv so v+iv cancels out
        // properly
        uint32_t temp;
        volatile struct ChecksumPair *cs=
            (struct ChecksumPair *)(ih->d.u8+nCsumAddr);
        temp = cs->iv;  // save inv
        cs->iv = ~cs->v;
        nCalcChksum2 = CalcChecksumBlk16(ih, &r[1]);
        cs->iv = temp;  // restore inv
    } else {
        nCalcChksum2 = CalcChecksumBlk16(ih, &r[1]);
    }

    nCalcChksum += nCalcChksum2;

    printf(" 2) 0x%06X-0x%06X CalcChk: %08X\n", r[1].start, r[1].end,
        nCalcChksum);

    printf(" @%05x Chk: %08X CalcChk: %08X", nCsumAddr, csum.v, nCalcChksum);
    st->checksums_found ++;
    if (csum.v != nCalcChksum) { errors++; }

    if (csum.iv != ~csum.v) { errors++; }

    if (!errors) {
        printf(" OK%s\n", inside?" (i)":"");
        return 0;
    }

    st->errors_found+=errors;

    if (st->config.readonly) {
        printf(" ** NOT OK **\n");
        if (csum.iv!=~csum.v) {
            printf(" %08X!=%08X, ChkInv: %08X ** NOT OK **\n",
                csum.v, ~csum.iv, csum.iv);
            if (inside) {
                printf("*** WARNING! Checksum offset %x inside block 0x%x-0x%x!\n",
                    nCsumAddr, r[1].start, r[1].end);
            }
        }
        return -1;
    }

    csum.v = nCalcChksum;
    csum.iv = ~nCalcChksum;

    memcpy_to_le32(ih->d.u8+nCsumAddr, &csum, sizeof(csum));

    printf(" ** FIXED **\n");
    st->errors_corrected+=errors;
    return 0;
}

/* Background checksum descriptors: at most the anchor plus a few predecessors. */
#define BG_CSUM_MAX 4
#define BG_CSUM_MAX_LEN (64*1024)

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
static int FindChecksumBlks(struct me7sum *st, const struct ImageHandle *ih, int which)
{
    int i, found=0, offset=0;
    uint32_t needle[2];
    int size=0;

    printf(" Searching for multipoint block descriptor #%d...",
        which+1);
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
            printf("OK\n");
            return 0;
        }
    }

    /* Block 1 is two descriptors then an end marker. The first range starts
     * at base+0x34000. Block 2 also has a descriptor with that start, so the
     * end marker is what makes this the table. */
    if (st->config.is_me72 && which == 0) {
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
            printf("OK\n");
            return 0;
        }
    }

    printf(which==0?"missing\n":"FAIL\n");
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
    printf("    <%x>  0x%06X-0x%06X Chk: %08X CalcChk: %08X",
        rr->checksum.start-8, full.start, full.end, csum.v, nCalcChksum);
    if (csum.v != nCalcChksum) {
        st->errors_found++;
        csum.v = nCalcChksum;
        csum.iv = ~nCalcChksum;
        if (st->config.readonly) {
            printf(" ** NOT OK ** (recheck)\n");
        } else {
            memcpy_to_le32(pcsum, &csum, sizeof(csum));
            st->errors_corrected++;
            printf(" ** FIXED ** (recheck)\n");
        }
    } else {
        printf(" OK (recheck)\n");
    }

    return 0;
}

/* Predecessor of the anchor: in-image range, even length, complement matches. */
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
static int FindBgChecksums(struct me7sum *st, const struct ImageHandle *ih, uint32_t *offs, int max)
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

static int DoBgChecksums(struct me7sum *st, struct ImageHandle *ih)
{
    uint32_t offs[BG_CSUM_MAX];
    int n, i;

    printf(" Searching for background checksums...");
    n = FindBgChecksums(st, ih, offs, BG_CSUM_MAX);
    if (n <= 0) {
        printf("missing\n");
        return 0;
    }
    printf("OK\n");
    for (i = 0; i < n; i++) {
        struct strbuf buf;

        memset(&buf, 0, sizeof(buf));
        sbprintf(&buf, "%2d) ", i+1);
        DoChecksumBlk(st, ih, offs[i], &buf, 0, "background word sum");
        if (buf.pbuf) {
            printf("%s", buf.pbuf);
            free(buf.pbuf);
        }
    }
    return 0;
}

// Reads the individual checksum blocks that start at nStartBlk
// -2 for ignored bootrom block
// -1 for error
//  0 for no error
//  1 for last block
static int DoChecksumBlk(struct me7sum *st, struct ImageHandle *ih, uint32_t nStartBlk, struct strbuf *buf, int bootrom, const char *name)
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
        sbprintf(buf, " ERROR! INVALID STARTBLK/LEN 0x%x/%ld ** NOT OK **\n", nStartBlk, (long int)ih->len);
        st->errors_uncorrectable++;
        return -1;      // Uncorrectable Error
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
        if (desc.r.start == desc.r.end) {
            nCalcChksum = 0;
        } else if (inside && desc.csum.iv != ~desc.csum.v) {
            // if csum inside and iv!=~v, pre-correct iv so v+iv cancels out
            // properly
            uint32_t temp;
            volatile struct ChecksumPair *cs=
                (struct ChecksumPair *)(ih->d.u8+nCsumAddr);
            temp = cs->iv;   // save inv
            cs->iv = ~cs->v;
            nCalcChksum = CalcChecksumBlk16(ih, &desc.r);
            cs->iv = temp;  // restore inv
        } else {
            nCalcChksum = CalcChecksumBlk16(ih, &desc.r);
        }

        sbprintf(buf, " CalcChk: %08X", nCalcChksum);
        st->checksums_found ++;

        if (desc.csum.v != nCalcChksum) { errors++; }
    }

    if (desc.csum.iv != ~desc.csum.v) { errors++; }

    if (!errors) {
        sbprintf(buf, " OK%s\n", inside?" (i)":"");
        return bootrom?-2:0;
    }

    st->errors_found+=errors;

    if (st->config.readonly) {
        sbprintf(buf, " ** NOT OK **\n");
        if (desc.csum.iv != ~desc.csum.v) {
            sbprintf(buf, "%26s%08X!=%08X, ChkInv: %08X ** NOT OK **\n",
                "", desc.csum.v, ~desc.csum.iv, desc.csum.iv);
            if (inside) {
                sbprintf(buf, "*** WARNING! Checksum offset %x inside block 0x%x-0x%x!\n",
                    nCsumAddr, desc. r.start, desc.r.end);
            }
        }
        return -1;
    }

    desc.csum.v = nCalcChksum;
    desc.csum.iv = ~nCalcChksum;
    pDesc=(struct MultipointDescriptor *)(ih->d.u8+nStartBlk);
    memcpy_to_le32(&pDesc->csum, &desc.csum, sizeof(desc.csum));

    sbprintf(buf, " ** FIXED **\n");
    st->errors_corrected+=errors;
    return 0;
}

/* vim: set sw=4 ts=8 expandtab: */
