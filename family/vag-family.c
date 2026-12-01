#include "csum/common.h"
#include "vag-family.h"

CSUM_JOBS(vag_jobs,
    { CSUM_ROMSYS },
    { CSUM_CRC_TABLE },
    { CSUM_RSA },
    { CSUM_MAIN_DATA },
    { CSUM_PAGE_ENDS },
    { CSUM_BACKGROUND },
    { CSUM_MAIN_PROGRAM },
    { CSUM_MULTIPOINT, 0, MAX_MP_BLOCK_LEN, 0 },
    { CSUM_RECHECK })
