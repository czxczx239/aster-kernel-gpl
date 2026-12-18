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

/* Aster Kernel - Higher Half Multiboot v1 引导入口
 * 依据 OSDev Wiki <Multiboot 1 Higher Half x86 Bare Bones>：
 *   GRUB 把内核加载到物理 1MB，分页关闭时 EIP 在低半物理地址。
 *   本代码建临时页表把 0 与 0xC0000000 都映射到内核物理页，开分页后
 *   用绝对跳转切到高半虚拟地址，再设置栈并调用高地址的 kmain。
 */
.set MULTIBOOT_MAGIC, 0x1BADB002
.set MULTIBOOT_FLAGS, 0x0
.set MULTIBOOT_CHECKSUM, -(MULTIBOOT_MAGIC + MULTIBOOT_FLAGS)

.section .multiboot, "a"
.align 4
.long MULTIBOOT_MAGIC
.long MULTIBOOT_FLAGS
.long MULTIBOOT_CHECKSUM

/* 临时页表放在 .bss（物理地址由链接脚本定位在低半加载区，运行时用
 * 符号-0xC0000000 得到其物理地址）。映射 0..8MB 足够覆盖内核+栈。 */
.section .bss
.align 4096
boot_page_directory:
    .skip 4096
boot_page_table:
    .skip 4096

/* _start 必须在低地址（物理 1MB），QEMU/GRUB 才会按 Multiboot 加载。
 * 分页建立后通过绝对跳转进入高地址的 .text。 */
.section .multiboot.text, "ax"
.global _start
.type _start, @function
_start:
    /* GRUB 进入：EAX=0x2BADB002, EBX=mbi 物理地址。
     * 先保存这两个值（后面切到高半后还要用，EBX 需转高地址）。 */
    mov %eax, %ebp
    mov %ebx, %esi

    /* 填充 boot_page_table：映射物理 0..4MB（1024 项 * 4KB），
     * 每项 = 物理地址 | 0x003(P|RW)。 */
    movl $(boot_page_table - 0xC0000000), %edi
    movl $0, %edx
    movl $1024, %ecx
1:
    movl %edx, %eax
    orl  $0x003, %eax
    movl %eax, (%edi)
    addl $4096, %edx
    addl $4, %edi
    loop 1b

    /* boot_page_table 同时挂到 PDE[0]（identity, 0..4MB）和
     * PDE[768]（0xC0000000..0xC0400000）。内核在 1MB，落在覆盖范围内。 */
    movl $(boot_page_table - 0xC0000000 + 0x003), %eax
    movl %eax, (boot_page_directory - 0xC0000000 + 0)
    movl %eax, (boot_page_directory - 0xC0000000 + 768 * 4)

    /* CR3 = boot_page_directory 物理地址 */
    movl $(boot_page_directory - 0xC0000000), %eax
    movl %eax, %cr3

    /* 开分页(CR0.PG) + 写保护(CR0.WP) */
    movl %cr0, %eax
    orl  $0x80010000, %eax
    movl %eax, %cr0

    /* 绝对跳转到高半（此时 EIP 仍是低半物理地址，需远跳刷新）。
     * lea 得到的是链接期高地址，jmp *%ecx 切过去。 */
    lea higher_half, %ecx
    jmp *%ecx

.section .text
higher_half:
    /* 已在 0xCxxxxxxx 运行。设置内核栈（_stack_top 高地址符号）。 */
    mov $_stack_top, %esp
    and $-16, %esp

    /* 撤销低半 identity 映射（可选，保留也无害；这里保留以便 VGA 0xB8000
     * 仍可通过 identity 访问——但 kmain 里 VGA 已改用高半地址，故可清掉。
     * 为稳妥先保留 identity，避免 multiboot 结构/栈的低地址访问出问题）。 */

    /* 恢复参数：EAX=magic(高半执行后仍有效)，EBX=mbi 物理地址需转高地址 */
    mov %ebp, %eax
    addl $0xC0000000, %esi        /* mbi 物理 -> 高半虚拟 */
    push %esi                      /* 参数2: multiboot_info* */
    push %eax                      /* 参数1: magic */
    call kmain

    cli
1:
    hlt
    jmp 1b

