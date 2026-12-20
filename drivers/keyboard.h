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

#ifndef ASTER_KEYBOARD_H
#define ASTER_KEYBOARD_H

#include <types.h>

#define KEYBOARD_DATA_PORT 0x60

void keyboard_init(void);

/* 非阻塞读一个按键字符。返回 1=读到（*out 为 ASCII），0=缓冲空。 */
int keyboard_getc(char *out);

#endif
