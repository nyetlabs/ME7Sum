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

static uint32_t fail(uint32_t hr, const char *msg)
{
    me7_set_error(msg);
    return hr;
}

ME7_EXPORT uint32_t MMCSGetChecksumPluginInfo(struct MMCHECKSUMPLUGININFO *p)
{
    me7_clear_error();
    if (!p)
        return fail(E_INVALIDARG, "plugin info pointer is null");
    if (p->cbStructSize != sizeof *p)
        return fail(E_BADSIZE, "plugin info size does not match");
    memset(p, 0, sizeof *p);
    p->cbStructSize = (uint32_t)sizeof *p;
    p->dwContractVersion = MMCS_CONTRACT_VERSION;
    memcpy(p->ID, me7_guid, sizeof p->ID);
    p->dwChecksumCount = (uint32_t)me7_csum_count();
    copy_field(p->strName, sizeof p->strName, "ME7Sum");
    copy_field(p->strDesc, sizeof p->strDesc,
        "Bosch ME7.1, ME7.5, ME7.2, ME7.4, ME7.8, M3.8, and M5.9 checksums. "
        "Each slot corrects that family in place. "
        "XDF range and store fields are ignored.");
    copy_field(p->strAuthor, sizeof p->strAuthor, "360trev and nyet");
    copy_field(p->strVersion, sizeof p->strVersion, __GIT_VERSION);
    return S_OK;
}

ME7_EXPORT uint32_t MMCSGetChecksumInfo(uint32_t dwIndex, struct MMCHECKSUMINFO *p)
{
    const struct me7_csum_info *info;

    me7_clear_error();
    if (!p)
        return fail(E_INVALIDARG, "checksum info pointer is null");
    if (p->cbStructSize != sizeof *p)
        return fail(E_BADSIZE, "checksum info size does not match");
    info = me7_csum_info((int)dwIndex);
    if (!info)
        return fail(E_BADINDEX, "checksum index is out of range");
    memset(p, 0, sizeof *p);
    p->cbStructSize = (uint32_t)sizeof *p;
    copy_field(p->strName, sizeof p->strName, info->name);
    copy_field(p->strDesc, sizeof p->strDesc, info->desc);
    copy_field(p->strVersion, sizeof p->strVersion, __GIT_VERSION);
    p->cbExpectedDataSize = (uint32_t)-1;
    return S_OK;
}

ME7_EXPORT uint32_t MMCSCalculateChecksum(struct MMCHECKSUMCALC *c)
{
    me7_clear_error();
    if (!c)
        return fail(E_INVALIDARG, "calculate info pointer is null");
    if (c->cbStructSize != sizeof *c)
        return fail(E_BADSIZE, "calculate info size does not match");
    if (c->dwChecksumIndex >= (uint32_t)me7_csum_count())
        return fail(E_BADINDEX, "checksum index is out of range");
    if (!c->pBaseData || !c->cbBaseData)
        return fail(E_INVALIDARG, "checksum buffer is empty");
    if (me7_csum_calculate((int)c->dwChecksumIndex, c->pBaseData, c->cbBaseData)) {
        if (!me7_last_error()[0])
            me7_set_error("checksum correction failed");
        return E_FAIL;
    }
    return S_OK;
}

ME7_EXPORT uint32_t MMCSGetLastErrorMessage(char *strTextOut, uint32_t cbTextOut)
{
    const char *msg = me7_last_error();
    uint32_t i, n;

    if (!strTextOut || !cbTextOut)
        return E_INVALIDARG;
    n = cbTextOut;
    for (i = 0; i + 1 < n && msg[i]; i++)
        strTextOut[i] = msg[i];
    while (i && (strTextOut[i - 1] == '\n' || strTextOut[i - 1] == '\r'))
        i--;
    strTextOut[i] = 0;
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
#else
#pragma comment(linker, "/include:MMCSCalculateChecksum")
#pragma comment(linker, "/include:MMCSGetChecksumInfo")
#pragma comment(linker, "/include:MMCSGetChecksumPluginInfo")
#pragma comment(linker, "/include:MMCSGetLastErrorMessage")
#endif
#endif
