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

#ifndef ASTER_SERIAL_H
#define ASTER_SERIAL_H

#include <types.h>

/* COM1 串口端口 */
#define SERIAL_COM1_BASE 0x3F8

void serial_init(void);
void serial_putchar(char c);
void serial_write(const char *str);

#endif
