#include "me7x.h"

static struct csum_reg table[CSUM_ID_COUNT];
static int reg_error;

void csum_register(enum csum_id id, const char *verb, const char *name,
    csum_run_fn run)
{
    if ((unsigned)id >= CSUM_ID_COUNT) {
        error("checksum id %d is out of range\n", (int)id);
        reg_error = 1;
        return;
    }
    if (table[id].run) {
        error("checksum id %d registered twice\n", (int)id);
        reg_error = 1;
        return;
    }
    table[id].verb = verb;
    table[id].name = name;
    table[id].run = run;
}

const struct csum_reg *csum_lookup(enum csum_id id)
{
    if ((unsigned)id >= CSUM_ID_COUNT || !table[id].run)
        return NULL;
    return &table[id];
}

int csum_registry_ok(void)
{
    return !reg_error;
}
