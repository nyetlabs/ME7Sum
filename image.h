/*
   Permission is hereby granted, free of charge, to any person obtaining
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

#ifndef IMAGE_H
#define IMAGE_H

#include <string.h>
#include <stdint.h>
#include <limits.h>

/* Windows limits.h has no PATH_MAX. The CRT path limit is _MAX_PATH. */
#ifndef PATH_MAX
#ifdef _WIN32
#include <stdlib.h>
#define PATH_MAX _MAX_PATH
#endif
#endif

#include "str.h"

enum Padding {
    PADDING_NONE=0,
    PADDING_FF,
    PADDING_TRY_512K_CRC,
    PADDING_DOUBLED
};

struct ImageHandle {
    union {
        uint16_t        *u16;
        uint8_t         *u8;
        char            *s;
        void            *p;
    } d;
    size_t  len;
    enum    Padding pad;
    int     bootrom_whitelist;
    int     owned; /* 1 when iload_file allocated d.p */
    char    filename[PATH_MAX];
};

int iload_file(struct ImageHandle *ih, const char *fname, struct strbuf *buf);
void ih_borrow(struct ImageHandle *ih, uint8_t *bin, size_t len);
void ifree_file(struct ImageHandle *ih);
int save_file(const char *filename, const uint8_t *filebuf, size_t filelen, struct strbuf *buf);

int search_image(const struct ImageHandle *ih, size_t start, const void *needle, const void *mask, int len, int align);

#endif
/* vim: set sw=4 ts=8 expandtab: */
