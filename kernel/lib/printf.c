/*
 * MyOS Freestanding Formatted Output (kvsnprintf + kprintf)
 *
 * Uses <stdarg.h>, which is a freestanding C11 compiler header (no libc).
 */

#include "kprintf.h"
#include "arch/hal.h"
#include "kstring.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KPRINTF_BUF_SIZE 256U
#define NUM_TMP_BUF_SIZE 32U

struct fmt_state {
    char *buf;
    size_t size;
    size_t total;
};

struct fmt_opts {
    bool left_align;
    bool zero_pad;
    size_t width;
};

struct fmt_pad {
    char ch;
    size_t count;
};

static void fmt_emit_char(struct fmt_state *st, char c)
{
    if ((st->buf != NULL) && (st->size > 0U) && (st->total < (st->size - 1U))) {
        st->buf[st->total] = c;
    }
    st->total++;
}

static void fmt_emit_pad(struct fmt_state *st, struct fmt_pad pad)
{
    for (size_t i = 0U; i < pad.count; i++) {
        fmt_emit_char(st, pad.ch);
    }
}

static void fmt_emit_str(struct fmt_state *st, const char *s,
                         const struct fmt_opts *opts)
{
    const char *str = (s != NULL) ? s : "(null)";
    const size_t len = kstrlen(str);
    const size_t pad = (opts->width > len) ? (opts->width - len) : 0U;

    if (!opts->left_align) {
        fmt_emit_pad(st, (struct fmt_pad){' ', pad});
    }
    for (size_t i = 0U; i < len; i++) {
        fmt_emit_char(st, str[i]);
    }
    if (opts->left_align) {
        fmt_emit_pad(st, (struct fmt_pad){' ', pad});
    }
}

static size_t fmt_uint_digits(uintptr_t val, uintptr_t base, bool upper,
                              char out[NUM_TMP_BUF_SIZE])
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    size_t idx = 0U;

    if (val == 0U) {
        out[idx++] = '0';
        return idx;
    }
    while ((val > 0U) && (idx < NUM_TMP_BUF_SIZE)) {
        out[idx++] = digits[val % base];
        val /= base;
    }
    return idx;
}

static void fmt_emit_number(struct fmt_state *st, uintptr_t mag, bool negative,
                            uintptr_t base, bool upper, const char *prefix,
                            const struct fmt_opts *opts)
{
    char digits[NUM_TMP_BUF_SIZE];
    const size_t dlen = fmt_uint_digits(mag, base, upper, digits);
    const size_t plen = (prefix != NULL) ? kstrlen(prefix) : 0U;
    const size_t sign_len = negative ? 1U : 0U;
    const size_t content_len = sign_len + plen + dlen;
    const size_t pad = (opts->width > content_len) ? (opts->width - content_len) : 0U;
    const char pad_ch = (opts->zero_pad && !opts->left_align) ? '0' : ' ';

    if (!opts->left_align && (pad_ch == ' ')) {
        fmt_emit_pad(st, (struct fmt_pad){' ', pad});
    }
    if (negative) {
        fmt_emit_char(st, '-');
    }
    for (size_t i = 0U; i < plen; i++) {
        fmt_emit_char(st, prefix[i]);
    }
    if (!opts->left_align && (pad_ch == '0')) {
        fmt_emit_pad(st, (struct fmt_pad){'0', pad});
    }
    for (size_t i = dlen; i > 0U; i--) {
        fmt_emit_char(st, digits[i - 1U]);
    }
    if (opts->left_align) {
        fmt_emit_pad(st, (struct fmt_pad){' ', pad});
    }
}

static const char *fmt_parse_opts(const char *p, struct fmt_opts *opts)
{
    opts->left_align = false;
    opts->zero_pad = false;
    opts->width = 0U;

    while ((*p == '-') || (*p == '0')) {
        if (*p == '-') {
            opts->left_align = true;
        } else {
            opts->zero_pad = true;
        }
        p++;
    }
    while ((*p >= '0') && (*p <= '9')) {
        opts->width = (opts->width * 10U) + (size_t)(*p - '0');
        p++;
    }
    return p;
}

static void fmt_handle_spec(struct fmt_state *st, char spec,
                            const struct fmt_opts *opts, va_list *ap)
{
    if (spec == 'c') {
        const char ch = (char)va_arg(*ap, int);
        const size_t pad = (opts->width > 1U) ? (opts->width - 1U) : 0U;
        if (!opts->left_align) {
            fmt_emit_pad(st, (struct fmt_pad){' ', pad});
        }
        fmt_emit_char(st, ch);
        if (opts->left_align) {
            fmt_emit_pad(st, (struct fmt_pad){' ', pad});
        }
    } else if (spec == 's') {
        fmt_emit_str(st, va_arg(*ap, const char *), opts);
    } else if (spec == 'd') {
        const int v = va_arg(*ap, int);
        const bool neg = (v < 0);
        const uint32_t mag = neg ? (0U - (uint32_t)v) : (uint32_t)v;
        fmt_emit_number(st, mag, neg, 10U, false, NULL, opts);
    } else if (spec == 'u') {
        fmt_emit_number(st, va_arg(*ap, unsigned int), false, 10U, false, NULL, opts);
    } else if (spec == 'x') {
        fmt_emit_number(st, va_arg(*ap, unsigned int), false, 16U, false, NULL, opts);
    } else if (spec == 'X') {
        fmt_emit_number(st, va_arg(*ap, unsigned int), false, 16U, true, NULL, opts);
    } else if (spec == 'p') {
        const uintptr_t ptr = (uintptr_t)va_arg(*ap, const void *);
        fmt_emit_number(st, ptr, false, 16U, false, "0x", opts);
    } else if (spec == '%') {
        fmt_emit_char(st, '%');
    } else {
        fmt_emit_char(st, '%');
        fmt_emit_char(st, spec);
    }
}

int kvsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    struct fmt_state st;
    va_list args;

    st.buf = buf;
    st.size = size;
    st.total = 0U;

    if (fmt == NULL) {
        if ((buf != NULL) && (size > 0U)) {
            buf[0] = '\0';
        }
        return 0;
    }

    va_copy(args, ap);
    for (const char *p = fmt; *p != '\0'; p++) {
        if (*p != '%') {
            fmt_emit_char(&st, *p);
            continue;
        }
        p++;
        if (*p == '\0') {
            fmt_emit_char(&st, '%');
            break;
        }
        struct fmt_opts opts;
        p = fmt_parse_opts(p, &opts);
        if (*p == '\0') {
            fmt_emit_char(&st, '%');
            break;
        }
        fmt_handle_spec(&st, *p, &opts, &args);
    }
    va_end(args);

    if ((buf != NULL) && (size > 0U)) {
        const size_t nul_pos = (st.total < size) ? st.total : (size - 1U);
        buf[nul_pos] = '\0';
    }
    return (int)st.total;
}

void kprintf(const char *fmt, ...)
{
    char buf[KPRINTF_BUF_SIZE];
    va_list ap;

    va_start(ap, fmt);
    const int n = kvsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if (n <= 0) {
        return;
    }
    const size_t limit = ((size_t)n < sizeof(buf)) ? (size_t)n : (sizeof(buf) - 1U);
    for (size_t i = 0U; i < limit; i++) {
        hal_vga_putc(buf[i]);
        hal_serial_putc(buf[i]);
    }
}
