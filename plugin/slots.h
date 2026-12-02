#ifndef PLUGIN_SLOTS_H
#define PLUGIN_SLOTS_H

#include <stddef.h>
#include <stdint.h>

struct me7_csum_info {
    const char *name;
    const char *desc;
    const char *id;
};

int me7_csum_count(void);
const struct me7_csum_info *me7_csum_info(int index);
int me7_csum_calculate(int index, uint8_t *bin, size_t len);

#endif
