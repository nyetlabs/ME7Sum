#include <string.h>

#include "me7x.h"
#include "plugin/slots.h"

struct slot {
    struct me7_csum_info info;
    enum bin_kind kind;
};

static const struct slot slots[] = {
    { { "ME7.1 / ME7.5",
        "Bosch ME7.1 / ME7.5. Corrects the whole family in place. "
        "XDF range and store fields are ignored.",
        "ME7VAG" }, BIN_VAG },
    { { "ME7.2",
        "Bosch ME7.2. Corrects the whole family in place. "
        "XDF range and store fields are ignored.",
        "ME72" }, BIN_ME72 },
    { { "ME7.4",
        "Bosch ME7.4. Corrects the whole family in place. "
        "XDF range and store fields are ignored.",
        "ME74" }, BIN_ME74 },
    { { "ME7.8",
        "Bosch ME7.8. Corrects the whole family in place. "
        "XDF range and store fields are ignored.",
        "ME78" }, BIN_ME78 },
    { { "M3.8 / M5.9",
        "Bosch M3.8 (128KB) and M5.9 (256KB). Corrects the byte sum in place. "
        "XDF range and store fields are ignored.",
        "M38M59" }, BIN_M38 },
};

int me7_csum_count(void)
{
    return (int)(sizeof slots / sizeof slots[0]);
}

const struct me7_csum_info *me7_csum_info(int index)
{
    if (index < 0 || index >= me7_csum_count())
        return NULL;
    return &slots[index].info;
}

int me7_csum_calculate(int index, uint8_t *bin, size_t len)
{
    struct me7sum st;
    int stop, bad;

    me7_clear_error();
    if (index < 0 || index >= me7_csum_count() || !bin) {
        error("checksum index or buffer is invalid\n");
        return -1;
    }
    memset(&st, 0, sizeof st);
    INIT_LIST_HEAD(&st.records);
    ih_borrow(&st.ih, bin, len);
    st.config.base_address = 0x800000;
    st.config.multipoint_desc_len = 0x10;
    st.expect = slots[index].kind;
    st.quiet = 1;
    Verbose = -1;
    stop = me7sum_run(&st, 0, 0);
    bad = stop == ME7_RUN_ABORT || st.errors_uncorrectable
        || st.errors_found != st.errors_corrected;
    if (bad)
        me7_note_failures(&st);
    me7sum_done(&st);
    return bad ? -1 : 0;
}
