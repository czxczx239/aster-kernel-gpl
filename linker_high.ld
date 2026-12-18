# Aster Kernel (GPL Edition)
# Copyright (C) 2026 Aster Kernel contributors
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; version 2 of the License.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, see <https://www.gnu.org/licenses/>.

/* Aster Kernel - Higher Half 链接脚本（3GB/1GB 划分）
 * 内核链接到 0xC0100000（3GB+1MB），但物理加载仍在 1MB。
 * 依据 OSDev Wiki <Multiboot 1 Higher Half x86 Bare Bones>：
 *   . = 0x00100000; 放 multiboot 头; . += 0xC0000000;
 *   各段用 AT(ADDR(.sec) - 0xC0000000) 指定物理加载地址（低半）。
 * boot_high.S 建临时页表把 0xC0000000 映射到物理 0，开分页后跳到高半。 */
ENTRY(_start)
OUTPUT_FORMAT(elf32-i386)

SECTIONS
{
    . = 0x00100000;                 /* 物理加载基址 1MB */
    _kernel_phys_start = .;

    /* multiboot 头必须在前 8KB 且物理低地址 */
    .multiboot :
    {
        KEEP(*(.multiboot))
    }
    /* 低半执行的 bootstrap 代码：_start 在此段，入口点保持物理低地址，
     * QEMU/GRUB 才会按 Multiboot 加载（高入口会被误判为 PVH）。 */
    .multiboot.text :
    {
        *(.multiboot.text)
    }

    . += 0xC0000000;                /* 切换到高半虚拟地址 */

    .text ALIGN(4K) : AT(ADDR(.text) - 0xC0000000)
    {
        *(.text .text.*)
    }
    .rodata ALIGN(4K) : AT(ADDR(.rodata) - 0xC0000000)
    {
        *(.rodata .rodata.*)
    }
    .data ALIGN(4K) : AT(ADDR(.data) - 0xC0000000)
    {
        *(.data .data.*)
    }
    /* 用户态测试程序独占一页（高地址，运行时需映射到用户区才能执行） */
    .user ALIGN(4K) : AT(ADDR(.user) - 0xC0000000)
    {
        _user_start = .;
        *(.user .user.*)
        _user_end = .;
    }
    .bss ALIGN(4K) : AT(ADDR(.bss) - 0xC0000000)
    {
        *(COMMON)
        *(.bss .bss.*)
        _kernel_end = .;            /* 高地址符号，PMM 用时需转物理 */
        . += 16384;                 /* 16KB 内核栈 */
        _stack_top = .;
    }

    /DISCARD/ : { *(.comment) *(.note .note.*) }
}
