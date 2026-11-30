#ifndef ME74_H
#define ME74_H

#include "me7x.h"

int me74_layout(const struct me7sum *st);
void boot_crc32(struct me7sum *st);
void cal_crc32(struct me7sum *st);
void program_crc32(struct me7sum *st);

#endif
