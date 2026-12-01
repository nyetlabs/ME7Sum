#ifndef VAG_CSUM_H
#define VAG_CSUM_H

#include "me7x.h"

int FindMainCRCPreBlk(struct me7sum *st, const struct ImageHandle *ih);
int FindMainCRCBlks(struct me7sum *st, const struct ImageHandle *ih);
int FindMainCRCOffsets(struct me7sum *st, const struct ImageHandle *ih);
int FindByteSum(struct me7sum *st, const struct ImageHandle *ih);
int FindMainCSMOffsets(struct me7sum *st, const struct ImageHandle *ih);
int DoMainCRCs(struct me7sum *st, struct ImageHandle *ih);
int DoMainCSMs(struct me7sum *st, struct ImageHandle *ih);
int FindMainProgramOffset(struct me7sum *st, const struct ImageHandle *ih);
int main_program_absent(const struct ImageHandle *ih);
int FindMainProgramFinal(struct me7sum *st, const struct ImageHandle *ih);
int DoMainProgramCSM(struct me7sum *st, struct ImageHandle *ih);

#endif
