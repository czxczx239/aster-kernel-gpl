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

/* Aster Kernel - Multiboot v1 引导入口
 * magic/flags/checksum 依据 GNU Multiboot 规范:
 *   magic = 0x1BADB002, flags = 0x0, checksum = -(magic + flags)
 */
.set MULTIBOOT_MAGIC, 0x1BADB002
.set MULTIBOOT_FLAGS, 0x0
.set MULTIBOOT_CHECKSUM, -(MULTIBOOT_MAGIC + MULTIBOOT_FLAGS)

.section .multiboot
.align 4
.long MULTIBOOT_MAGIC
.long MULTIBOOT_FLAGS
.long MULTIBOOT_CHECKSUM

/* 引导栈顶由链接脚本 linker.ld 的 _stack_top 符号提供（16KB .bss 空间） */

.section .text
.global _start
.type _start, @function
_start:
    /* GRUB 进入时：EAX=0x2BADB002, EBX=multiboot_info 物理地址 */
    mov $_stack_top, %esp
    and $-16, %esp          /* 16 字节对齐，满足 ABI */
    push %ebx               /* 参数2: multiboot_info* */
    push %eax               /* 参数1: magic */
    call kmain

    /* kmain 不应返回；若返回则关中断并停机 */
    cli
1:
    hlt
    jmp 1b

.size _start, . - _start
