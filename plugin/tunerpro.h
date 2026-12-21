#ifndef PLUGIN_TUNERPRO_H
#define PLUGIN_TUNERPRO_H

#include <stdint.h>

/* TunerPro RT checksum plug-in, cdecl. Field names and widths match
 * MMChecksumPlugin.h. PLUGININFO is 0x2C4, CHECKSUMINFO is 0x24C,
 * CALCINFO is 0x38 on Win32. On a 64-bit host the two pointers widen
 * CALCINFO; the test and this library share that layout.
 *
 * Reference SDK version: 6.00.419
 */

#define MMCS_CONTRACT_VERSION 1
#define MMCS_MAX_NAME         50
#define MMCS_MAX_DESC         512
#define MMCS_MAX_VERSION      15
#define MMCS_MAX_AUTHOR       100

struct MMCHECKSUMPLUGININFO {
    uint32_t cbStructSize;
    uint32_t dwContractVersion;
    uint8_t ID[16];
    uint32_t dwChecksumCount;
    char strName[MMCS_MAX_NAME];
    char strDesc[MMCS_MAX_DESC];
    char strAuthor[MMCS_MAX_AUTHOR];
    char strVersion[MMCS_MAX_VERSION];
};

struct MMCHECKSUMINFO {
    uint32_t cbStructSize;
    char strName[MMCS_MAX_NAME];
    char strDesc[MMCS_MAX_DESC];
    char strVersion[MMCS_MAX_VERSION];
    uint32_t cbExpectedDataSize;
};

struct MMCHECKSUMCALC {
    uint32_t cbStructSize;
    uint32_t dwChecksumIndex;
    uint8_t *pBaseData;
    uint32_t cbBaseData;
    uint32_t dwRegionStartAddress;
    uint32_t dwRegionEndAddress;
    uint32_t dwChecksumFlags;
    uint32_t dwStoreAddress;
    uint32_t dwStoreSizeBits;
    uint32_t dwStoreTypeFlags;
    uint32_t dwElementSizeBits;
    uint32_t dwElementTypeFlags;
    void *pUserData;
    uint32_t cbUserdata;
};

typedef char plugin_info_size[(sizeof(struct MMCHECKSUMPLUGININFO) == 0x2C4) ? 1 : -1];
typedef char checksum_info_size[(sizeof(struct MMCHECKSUMINFO) == 0x24C) ? 1 : -1];
typedef char calc_info_size[(sizeof(void *) != 4 || sizeof(struct MMCHECKSUMCALC) == 0x38) ? 1 : -1];
typedef char calc_info_size64[(sizeof(void *) != 8 || sizeof(struct MMCHECKSUMCALC) == 72) ? 1 : -1];

#if defined(_MSC_VER)
#define ME7_EXPORT
#elif defined(__GNUC__)
#define ME7_EXPORT __attribute__((visibility("default")))
#else
#define ME7_EXPORT
#endif

#endif
