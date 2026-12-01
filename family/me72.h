#ifndef ME72_H
#define ME72_H

#include "me7x.h"

int me72_layout(const struct ImageHandle *ih, const struct info_config *info);
void fill_me72_ident(struct me7sum *st);
const struct csum_job *me72_jobs(int *n);

#endif
