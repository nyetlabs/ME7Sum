#ifndef _RANGE_H
#define _RANGE_H

#include <stdio.h>
#include <stdint.h>

#include "str.h"
#include "list.h"

struct me7sum;

struct Range {
    uint32_t start;
    uint32_t end;
};

struct RangeList {
    struct list_head list;

    struct Range r;
};

struct ReportRecord {
    int index;
    char *name;             /* name of this region */
    struct RangeList data;  /* data ranges that it spans */
    struct Range checksum;  /* range of checksum data */
    struct strbuf msg;      /* dependency messages */
    int dep_errs;           /* number of other checksums found later that are in my data */

    int (*callback)(void *, struct ReportRecord *);
    void *cb_data;  /* pointer passed to callback */
};

struct ReportRecordList {
    struct list_head list;
    struct ReportRecord rr;
};

extern struct ReportRecord *CreateRecord(struct me7sum *st, const char *name, uint32_t start, int len);
extern void AddRange(struct me7sum *st, struct ReportRecord *rr, const struct Range *r);
extern void AddRangeStartEnd(struct me7sum *st, struct ReportRecord *rr, uint32_t start, uint32_t end);
extern void AddRangeStartLength(struct me7sum *st, struct ReportRecord *rr, uint32_t start, int len);
extern void PrintRecord(FILE *fh, const struct ReportRecord *rr);
extern void PrintAllRecords(struct me7sum *st, FILE *fh);
extern void FreeAllRecords(struct me7sum *st);
extern int ProcessRecordDeps(struct me7sum *st);

#endif /* ! RANGE_H */
/* vim: set sw=4 ts=8 expandtab: */
