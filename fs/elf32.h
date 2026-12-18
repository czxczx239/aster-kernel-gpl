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

#ifndef ASTER_ELF32_H
#define ASTER_ELF32_H

#include <types.h>

/* Aster Kernel - ELF32 加载器（静态可执行，无动态链接）
 * 依据 OSDev Wiki <ELF> / System V ABI：
 *   ELF header(52B): e_ident[0..3]=0x7F 'E' 'L' 'F', [4]=class(1=32bit),
 *     [5]=data(1=LE); e_type@16(2=EXEC), e_machine@18(3=i386),
 *     e_entry@24, e_phoff@28, e_phentsize@42, e_phnum@44
 *   Program header(32B): p_type@0(1=PT_LOAD), p_offset@4, p_vaddr@8,
 *     p_paddr@12, p_filesz@16, p_memsz@20, p_flags@24, p_align@28
 *   加载：把 p_filesz 字节从文件 p_offset 复制到 p_vaddr；
 *         p_memsz>p_filesz 的差（.bss）清零。执行入口 = e_entry。 */

/* 把 ELF 映像加载到当前地址空间的用户区，成功返回入口地址，失败返回 0。
 * buf 是完整 ELF 文件字节，size 是文件长度。 */
uint32_t elf32_load(const uint8_t *buf, uint32_t size);

/* 校验 ELF 头是否合法（不加载）。返回 1=合法静态 ELF32/i386 EXEC */
int elf32_validate(const uint8_t *buf, uint32_t size);

#endif
