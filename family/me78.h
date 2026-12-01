#ifndef ME78_H
#define ME78_H

#include "me7x.h"

int me78_layout(const struct ImageHandle *ih);
void fill_me78_ident(struct me7sum *st);
const struct csum_job *me78_jobs(int *n);

#endif
