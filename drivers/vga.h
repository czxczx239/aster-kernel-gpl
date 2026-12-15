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

#ifndef ASTER_VGA_H
#define ASTER_VGA_H

#include <types.h>

/* VGA 文本模式常量（来源：OSDev Wiki Text mode） */
#define VGA_ADDRESS    ((volatile uint16_t *)0xB8000)
#define VGA_WIDTH      80
#define VGA_HEIGHT     25

/* 标准调色板颜色值 */
#define VGA_BLACK      0
#define VGA_BLUE       1
#define VGA_GREEN      2
#define VGA_CYAN       3
#define VGA_RED        4
#define VGA_MAGENTA    5
#define VGA_BROWN      6
#define VGA_LIGHT_GRAY 7
#define VGA_DARK_GRAY  8
#define VGA_LIGHT_BLUE 9
#define VGA_LIGHT_GREEN 10
#define VGA_LIGHT_CYAN 11
#define VGA_LIGHT_RED  12
#define VGA_LIGHT_MAGENTA 13
#define VGA_YELLOW     14
#define VGA_WHITE      15

void vga_init(void);
void vga_putchar(char c);
void vga_putchar_at(char c, uint8_t color, size_t x, size_t y);
void vga_write(const char *str);
void vga_clear(void);
void vga_set_color(uint8_t fg, uint8_t bg);
void vga_scroll(void);
void vga_enable_cursor(uint8_t start, uint8_t end);
void vga_disable_cursor(void);
void vga_move_cursor(size_t x, size_t y);

#endif
