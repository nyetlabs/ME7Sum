#ifndef STR_H
#define STR_H

#include <stdarg.h>
#include <stdlib.h> /* most callers want the prototype for free() too */
#include <memory.h>

/* GCC have printf type attribute check.  */
#ifdef __GNUC__
#define PRINTF_ATTRIBUTE(a,b) __attribute__ ((__format__ (__printf__, a, b)))
#else
#define PRINTF_ATTRIBUTE(a,b)
#endif /* __GNUC__ */

#ifndef STR
# define X__STR(x) # x
# define STR(x) X__STR(x)
#endif

#ifdef  __cplusplus
extern "C" {
#endif

/* Diagnostic text. One megabyte is past any real message. */
#define SB_MAXLEN (1u << 20)

/** expanding string buffer for \ref sbprintf */
struct strbuf {
    char *pbuf;
    size_t offset;
    size_t len;
};

int atomac(unsigned char * mac, char * buf);
int atomac_no_delim(unsigned char * mac, char * buf);
int atohex(unsigned char * mac, char * buf, int *digits);
int atohex_no_delim(unsigned char * mac, char * buf, int *digits);

int chomp(char *str);
int chompn(char *str, int len);
int str_is_digit(char *str, int len);
void str_clean(char *str, int len);
int str_split(char *str, char *argv[], int maxargc, const char *split);
int iszero(const void *buf, int len);
int isempty(const char *buf, int len);
int comma_separated(char *buf, int space);

int sbprintf(struct strbuf *param, const char *fmt, ...) PRINTF_ATTRIBUTE(2, 3);
int vsbprintf(struct strbuf *param, const char *fmt, va_list ap);
int sbhexdump(struct strbuf *buf, const void *p, int len);
void sprint_spaces(char *buf, size_t n, int nspaces);
void sbensure(struct strbuf *sb, size_t n);
char *sbfill(struct strbuf *sb, char fill, int width);
void sbfree(struct strbuf *sb);

/* Hand pbuf to a new owner. The strbuf no longer frees it. */
static inline char *sbdetach(struct strbuf *sb)
{
    char *p = sb->pbuf;
    sb->pbuf = NULL;
    sb->offset = sb->len = 0;
    return p;
}

/* Point sb at a caller-owned string of n chars plus its NUL. */
static inline void strbuf_from_str(struct strbuf *sb, char *str, size_t n)
{
    sb->pbuf = str;
    sb->offset = n;
    sb->len = n < (size_t)-1 ? n + 1 : n;
}

/* Copy at most n-1 bytes and always write a NUL. */
static inline int snputs(char *dest, const char *src, size_t n)
{
    size_t i;

    if (!n || !dest) return 0;
    if (!src) {
        dest[0] = '\0';
        return 0;
    }
    for (i = 0; i + 1 < n && src[i]; i++)
        dest[i] = src[i];
    dest[i] = '\0';
    return (int)i;
}

void sbputs(struct strbuf *sb, const char *s, size_t n);

#ifdef  __cplusplus
}
#endif

#endif /* STR_H */
/* vim: set sw=4 ts=8 expandtab: */
