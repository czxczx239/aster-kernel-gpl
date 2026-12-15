/* Aster Kernel (GPL Edition)
 * Copyright (C) 2026 Aster Kernel contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; version 2 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <https://www.gnu.org/licenses/>.
 */

#include <printk.h>
#include <vga.h>
#include <serial.h>

/* 简易可变参数（freestanding 下 stdarg 由编译器内建提供） */
typedef __builtin_va_list va_list;
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_end(ap) __builtin_va_end(ap)
#define va_arg(ap, type) __builtin_va_arg(ap, type)

static void put(char c)
{
    vga_putchar(c);
    serial_putchar(c);
}

static void print_uint(uint32_t value, int base, int upper)
{
    char buf[32];
    int i = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (value == 0) {
        put('0');
        return;
    }
    while (value > 0) {
        buf[i++] = digits[value % base];
        value /= base;
    }
    while (i > 0) {
        put(buf[--i]);
    }
}

static void print_int(int32_t value)
{
    if (value < 0) {
        put('-');
        /* 避免对 INT_MIN 取负溢出 */
        print_uint((uint32_t)(-(value + 1)) + 1, 10, 0);
    } else {
        print_uint((uint32_t)value, 10, 0);
    }
}

void printk(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);

    for (const char *p = fmt; *p; p++) {
        if (*p != '%') {
            put(*p);
            continue;
        }
        p++;
        if (*p == '\0') break;

        switch (*p) {
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                while (*s) put(*s++);
                break;
            }
            case 'd':
            case 'i':
                print_int(va_arg(ap, int32_t));
                break;
            case 'u':
                print_uint(va_arg(ap, uint32_t), 10, 0);
                break;
            case 'x':
                put('0'); put('x');
                print_uint(va_arg(ap, uint32_t), 16, 0);
                break;
            case 'X':
                put('0'); put('X');
                print_uint(va_arg(ap, uint32_t), 16, 1);
                break;
            case 'c':
                put((char)va_arg(ap, int32_t));
                break;
            case '%':
                put('%');
                break;
            default:
                put('%');
                put(*p);
                break;
        }
    }
    va_end(ap);
}

void printk_set_color(uint8_t fg, uint8_t bg)
{
    vga_set_color(fg, bg);
}
