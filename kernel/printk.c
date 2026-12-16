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

/* 无符号数转字符串（base 进制），写入 buf，返回长度（不含结尾符） */
static int uint_to_str(uint32_t value, int base, int upper, char *buf)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int i = 0;
    if (value == 0) {
        buf[i++] = '0';
        return i;
    }
    while (value > 0) {
        buf[i++] = digits[value % base];
        value /= base;
    }
    /* 反转成正常顺序 */
    for (int j = 0; j < i / 2; j++) {
        char t = buf[j];
        buf[j] = buf[i - 1 - j];
        buf[i - 1 - j] = t;
    }
    return i;
}

/* 输出 buf[0..len) 并按 width 补空格（left_align=1 时补在右侧） */
static void put_padded(const char *buf, int len, int width, int left_align)
{
    if (!left_align)
        for (int i = len; i < width; i++) put(' ');
    for (int i = 0; i < len; i++) put(buf[i]);
    if (left_align)
        for (int i = len; i < width; i++) put(' ');
}

/* 支持的格式：%s %d %i %u %x %X %c %%，并支持可选修饰符
 *   '-'  左对齐（补空格在右侧）
 *   数字  最小字段宽度（不足时补空格在左侧）
 * 例："%-4s" % "A" -> "A   "；"%3d" % 7 -> "  7"。
 * 注意：修饰符必须在格式符之前解析，且每个格式符只消耗一个参数。 */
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

        /* 修饰符解析：'-' 左对齐 + 十进制宽度 */
        int left_align = 0;
        int width = 0;
        if (*p == '-') {
            left_align = 1;
            p++;
        }
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            p++;
        }
        if (*p == '\0') break;

        char buf[32];
        switch (*p) {
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                int len = 0;
                while (s[len]) len++;
                if (!left_align)
                    for (int i = len; i < width; i++) put(' ');
                for (int i = 0; i < len; i++) put(s[i]);
                if (left_align)
                    for (int i = len; i < width; i++) put(' ');
                break;
            }
            case 'd':
            case 'i': {
                int32_t v = va_arg(ap, int32_t);
                int neg = (v < 0);
                /* 避免对 INT_MIN 取负溢出 */
                uint32_t u = neg ? (uint32_t)(-(v + 1)) + 1 : (uint32_t)v;
                int len = uint_to_str(u, 10, 0, buf);
                int total = len + neg;
                if (!left_align)
                    for (int i = total; i < width; i++) put(' ');
                if (neg) put('-');
                /* buf 已是正序，直接顺序输出 */
                for (int i = 0; i < len; i++) put(buf[i]);
                if (left_align)
                    for (int i = total; i < width; i++) put(' ');
                break;
            }
            case 'u': {
                uint32_t u = va_arg(ap, uint32_t);
                int len = uint_to_str(u, 10, 0, buf);
                put_padded(buf, len, width, left_align);
                break;
            }
            case 'x':
            case 'X': {
                uint32_t u = va_arg(ap, uint32_t);
                put('0');
                put(*p);
                int len = uint_to_str(u, 16, (*p == 'X'), buf);
                put_padded(buf, len, width, left_align);
                break;
            }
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
