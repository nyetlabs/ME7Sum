#ifndef PLUGIN_TUNERPRO_H
#define PLUGIN_TUNERPRO_H

#include <stdint.h>

/* TunerPro RT checksum plug-in, cdecl. Layout matches a 32-bit caller:
 * PLUGININFO is 0x2C4, CHECKSUMINFO is 0x24C, CALCINFO is 0x38.
 * On a 64-bit host the bin pointer widens CALCINFO; the test and this
 * library share that layout. The Win32 DLL keeps the 0x38 size.
 */

struct plugin_info {
    uint32_t cbSize;
    uint32_t version;
    uint8_t guid[16];
    uint32_t count;
    char name[50];
    char desc[512];
    char author[100];
    char version_text[16];
};

struct checksum_info {
    uint32_t cbSize;
    char name[50];
    char desc[512];
    char id[16];
    uint32_t flags;
};

struct calc_info {
    uint32_t cbSize;
    uint32_t index;
    uint8_t *bin;
    uint32_t binsize;
    uint32_t datastart;
    uint32_t dataend;
    uint32_t unused18;
    uint32_t storeaddress;
    uint32_t storesizebits;
    uint32_t storeflags;
    uint32_t elementsizebits;
    uint32_t dataflags;
    uint32_t unused30;
    uint32_t unused34;
};

typedef char plugin_info_size[(sizeof(struct plugin_info) == 0x2C4) ? 1 : -1];
typedef char checksum_info_size[(sizeof(struct checksum_info) == 0x24C) ? 1 : -1];
typedef char calc_info_size[(sizeof(void *) != 4 || sizeof(struct calc_info) == 0x38) ? 1 : -1];

#if defined(_MSC_VER)
#define ME7_EXPORT
#elif defined(__GNUC__)
#define ME7_EXPORT __attribute__((visibility("default")))
#else
#define ME7_EXPORT
#endif

#endif
