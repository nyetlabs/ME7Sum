#ifndef CSUM_M38_H
#define CSUM_M38_H

#include "me7x.h"

/* 128KB M3.8 and 256KB M5.9. The ident version field is /1/M3.8 or /1/M5.9. */
int m38_detect(const struct ImageHandle *ih);
void m38_ident(const struct ImageHandle *ih);
void m38_checksum(struct me7sum *st);

#endif
