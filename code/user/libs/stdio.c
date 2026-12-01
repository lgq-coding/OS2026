#include <defs.h>
#include <stdio.h>
#include <syscall.h>

#define PRINT_BUF_SIZE 128

struct print_buf {
    char data[PRINT_BUF_SIZE];
    int len;
    int cnt;
};

static void
flush_print_buf(struct print_buf *buf) {
    if (buf->len != 0) {
        sys_puts(buf->data, buf->len);
        buf->len = 0;
    }
}

/* Buffer one formatted output operation and flush it with a single syscall.
 * A newline also forces a flush so concurrent processes cannot interleave
 * characters within one output line. */
static void
cputch(int c, void *putdat) {
    struct print_buf *buf = putdat;
    buf->data[buf->len++] = (char)c;
    buf->cnt++;
    if (c == '\n' || buf->len == PRINT_BUF_SIZE) {
        flush_print_buf(buf);
    }
}

/* *
 * vcprintf - format a string and writes it to stdout
 *
 * The return value is the number of characters which would be
 * written to stdout.
 *
 * Call this function if you are already dealing with a va_list.
 * Or you probably want cprintf() instead.
 * */
int
vcprintf(const char *fmt, va_list ap) {
    struct print_buf buf = { .len = 0, .cnt = 0 };
    vprintfmt(cputch, &buf, fmt, ap);
    flush_print_buf(&buf);
    return buf.cnt;
}

/* *
 * cprintf - formats a string and writes it to stdout
 *
 * The return value is the number of characters which would be
 * written to stdout.
 * */
int
cprintf(const char *fmt, ...) {
    va_list ap;

    va_start(ap, fmt);
    int cnt = vcprintf(fmt, ap);
    va_end(ap);

    return cnt;
}

/* *
 * cputs- writes the string pointed by @str to stdout and
 * appends a newline character.
 * */
int
cputs(const char *str) {
    return cprintf("%s\n", str);
}
