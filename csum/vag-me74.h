#ifndef CSUM_VAG_ME74_H
#define CSUM_VAG_ME74_H

#include "me7x.h"

int FindRSAOffsets(struct me7sum *st, const struct ImageHandle *ih);
int FindMD5Ranges(struct me7sum *st, const struct ImageHandle *ih);
int DoRSA(struct me7sum *st, struct ImageHandle *ih);
int FindCRCTab(struct me7sum *st, const struct ImageHandle *ih);
int DoCRCTab(struct me7sum *st, struct ImageHandle *ih);
int FindBgChecksums(struct me7sum *st, const struct ImageHandle *ih,
    uint32_t *offs, int max);
int DoBgChecksums(struct me7sum *st, struct ImageHandle *ih);

#endif
