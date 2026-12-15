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

/* GDT 加载桥接：gdt_flush(gdt_ptr)
 * gdt_ptr 指向 6 字节 GDTR（2 字节 limit + 4 字节 base） */
.section .text
.global gdt_flush
.type gdt_flush, @function
gdt_flush:
    mov 4(%esp), %eax       /* 取参数 gdt_ptr */
    lgdt (%eax)

    /* 刷新数据段寄存器：0x10 = GDT_KERNEL_DATA */
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss

    /* 远跳转刷新 CS：0x08 = GDT_KERNEL_CODE */
    ljmp $0x08, $flush_cs
flush_cs:
    ret

.size gdt_flush, . - gdt_flush
