/* Permission is hereby granted, free of charge, to any person obtaining
   a copy of this software and associated documentation files (the
   "Software"), to deal in the Software without restriction, including
   without limitation the rights to use, copy, modify, merge, publish,
   distribute, sublicense, and/or sell copies of the Software, and to
   permit persons to whom the Software is furnished to do so, subject to
   the following conditions:

   The above copyright notice and this permission notice shall be
   included in all copies or substantial portions of the Software.

   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
   EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
   OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
   NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
   BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN
   AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF
   OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
   IN THE SOFTWARE.
*/

#include <stdio.h>
#include <stdlib.h>

#include "image.h"

int iload_file(struct ImageHandle *ih, const char *fname, struct strbuf *buf)
{
    FILE *fp;
    long size;
    size_t n;

    memset(ih, 0, sizeof(*ih));
    if ((fp = fopen(fname, "rb")) == NULL) {
        sbprintf(buf, "\nCan't open '%s'.\n", fname);
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) || (size = ftell(fp)) <= 0 || fseek(fp, 0, SEEK_SET)) {
        sbprintf(buf, "Error: Problem with seeking filesize\n");
        fclose(fp);
        return -1;
    }
    ih->d.p = malloc((size_t)size);
    if (!ih->d.p) {
        sbprintf(buf, "\nFailed to allocate memory to load module\n");
        fclose(fp);
        return -1;
    }
    n = fread(ih->d.p, 1, (size_t)size, fp);
    fclose(fp);
    if (n != (size_t)size) {
        sbprintf(buf, "\nFailed to load module into buffer\n");
        free(ih->d.p);
        ih->d.p = NULL;
        return -1;
    }
    ih->len = (size_t)size;
    ih->owned = 1;
    snprintf(ih->filename, sizeof(ih->filename), "%s", fname);
    return 0;
}

void ih_borrow(struct ImageHandle *ih, uint8_t *bin, size_t len)
{
    memset(ih, 0, sizeof(*ih));
    ih->d.u8 = bin;
    ih->len = len;
    snprintf(ih->filename, sizeof(ih->filename), "image");
}

void ifree_file(struct ImageHandle *ih)
{
    if (ih->owned)
        free(ih->d.p);
    memset(ih, 0, sizeof(*ih));
}

int save_file(const char *filename, const uint8_t *filebuf, size_t filelen, struct strbuf *buf)
{
    FILE *fp;
    size_t n;

    if ((fp = fopen(filename, "wb")) == NULL) {
        sbprintf(buf, "\nCan't open file \"%s\".", filename);
        return -1;
    }
    n = fwrite(filebuf, 1, filelen, fp);
    fclose(fp);
    if (n != filelen) {
        sbprintf(buf, "\nFailed to write buffer\n");
        return -2;
    }
    return 0;
}

static int memcmp_mask(const void *a, const void *b, const void *mask, size_t len)
{
    const uint8_t *p = a, *q = b, *m = mask;

    while (len--) {
        int diff = m ? (*q & *m) - (*p & *m) : *q - *p;

        if (diff)
            return diff > 0 ? 1 : -1;
        p++;
        q++;
        if (m)
            m++;
    }
    return 0;
}

/* returns -1 on failure, start if found */
int search_image(const struct ImageHandle *ih, size_t start, const void *needle, const void *mask, int len, int align)
{
    if (len <= 0 || (size_t)len > ih->len)
        return -1;
    for (; start + (size_t)len < ih->len; start += align)
        if (memcmp_mask(ih->d.u8 + start, needle, mask, (size_t)len) == 0)
            return (int)start;
    return -1;
}

/* vim: set sw=4 ts=8 expandtab: */
