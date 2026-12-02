#include <string.h>

#include "me7x.h"
#include "plugin/slots.h"
#include "plugin/tunerpro.h"

/* {a3c91e07-5b46-4d18-9f2a-6e8d4c0b71f5} little-endian. */
static const uint8_t me7_guid[16] = {
    0x07, 0x1e, 0xc9, 0xa3, 0x46, 0x5b, 0x18, 0x4d,
    0x9f, 0x2a, 0x6e, 0x8d, 0x4c, 0x0b, 0x71, 0xf5
};

#define S_OK         0u
#define E_INVALIDARG 0x80070057u
#define E_BADSIZE    0x80070666u
#define E_BADINDEX   0x80070585u
#define E_FAIL       0x80004005u

#ifndef __GIT_VERSION
#define __GIT_VERSION "unknown"
#endif

static void copy_field(char *dst, size_t n, const char *src)
{
    size_t i;

    if (!n)
        return;
    for (i = 0; i + 1 < n && src[i]; i++)
        dst[i] = src[i];
    dst[i] = 0;
}

ME7_EXPORT uint32_t MMCSGetChecksumPluginInfo(struct plugin_info *p)
{
    if (!p)
        return E_INVALIDARG;
    if (p->cbSize != sizeof *p)
        return E_BADSIZE;
    memset(p, 0, sizeof *p);
    p->cbSize = (uint32_t)sizeof *p;
    p->version = 1;
    memcpy(p->guid, me7_guid, sizeof p->guid);
    p->count = (uint32_t)me7_csum_count();
    copy_field(p->name, sizeof p->name, "ME7Sum");
    copy_field(p->desc, sizeof p->desc,
        "Bosch ME7.1, ME7.5, ME7.2, ME7.4, ME7.8, M3.8, and M5.9 checksums. "
        "Each slot corrects that family in place. "
        "XDF range and store fields are ignored.");
    copy_field(p->author, sizeof p->author, "360trev and nyet");
    copy_field(p->version_text, sizeof p->version_text, __GIT_VERSION);
    return S_OK;
}

ME7_EXPORT uint32_t MMCSGetChecksumInfo(int index, struct checksum_info *p)
{
    const struct me7_csum_info *info;

    if (!p)
        return E_INVALIDARG;
    if (p->cbSize != sizeof *p)
        return E_BADSIZE;
    info = me7_csum_info(index);
    if (!info)
        return E_BADINDEX;
    memset(p, 0, sizeof *p);
    p->cbSize = (uint32_t)sizeof *p;
    copy_field(p->name, sizeof p->name, info->name);
    copy_field(p->desc, sizeof p->desc, info->desc);
    copy_field(p->id, sizeof p->id, info->id);
    return S_OK;
}

ME7_EXPORT uint32_t MMCSCalculateChecksum(struct calc_info *c)
{
    if (!c)
        return E_INVALIDARG;
    if (c->cbSize != sizeof *c)
        return E_BADSIZE;
    if (c->index >= (uint32_t)me7_csum_count())
        return E_BADINDEX;
    if (!c->bin)
        return E_INVALIDARG;
    if (me7_csum_calculate((int)c->index, c->bin, c->binsize))
        return E_FAIL;
    return S_OK;
}

ME7_EXPORT uint32_t MMCSGetLastErrorMessage(char *buf, int len)
{
    const char *msg = me7_last_error();
    int i;

    if (!buf || len <= 0)
        return S_OK;
    for (i = 0; i + 1 < len && msg[i]; i++)
        buf[i] = msg[i];
    buf[i] = 0;
    return S_OK;
}

ME7_EXPORT uint32_t MMMH(uint32_t msg, void *host)
{
    (void)msg;
    (void)host;
    return S_OK;
}

/* Nothing else calls these. /O2 implies /Gy, and /OPT:REF then drops them
 * before the module definition can export them. */
#if defined(_MSC_VER)
#if defined(_M_IX86)
#pragma comment(linker, "/include:_MMCSCalculateChecksum")
#pragma comment(linker, "/include:_MMCSGetChecksumInfo")
#pragma comment(linker, "/include:_MMCSGetChecksumPluginInfo")
#pragma comment(linker, "/include:_MMCSGetLastErrorMessage")
#pragma comment(linker, "/include:_MMMH")
#else
#pragma comment(linker, "/include:MMCSCalculateChecksum")
#pragma comment(linker, "/include:MMCSGetChecksumInfo")
#pragma comment(linker, "/include:MMCSGetChecksumPluginInfo")
#pragma comment(linker, "/include:MMCSGetLastErrorMessage")
#pragma comment(linker, "/include:MMMH")
#endif
#endif
