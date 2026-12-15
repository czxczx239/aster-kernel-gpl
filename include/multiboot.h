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

#ifndef ASTER_MULTIBOOT_H
#define ASTER_MULTIBOOT_H

#include <types.h>

/* Multiboot v1 结构，依据 GNU Multiboot 规范 */
#define MULTIBOOT_HEADER_MAGIC  0x1BADB002
#define MULTIBOOT_BOOTLOADER_MAGIC 0x2BADB002

/* multiboot_info->flags 位定义 */
#define MULTIBOOT_INFO_MEMORY       0x00000001
#define MULTIBOOT_INFO_BOOTDEV      0x00000002
#define MULTIBOOT_INFO_CMDLINE      0x00000004
#define MULTIBOOT_INFO_MODS         0x00000008
#define MULTIBOOT_INFO_MEM_MAP      0x00000040

/* mmap_entry.type */
#define MULTIBOOT_MEMORY_AVAILABLE  1
#define MULTIBOOT_MEMORY_RESERVED   2

typedef struct {
    uint32_t flags;
    uint32_t mem_lower;      /* KB, 低 640K 内存 */
    uint32_t mem_upper;      /* KB, 1MB 以上扩展内存 */
    uint32_t boot_device;
    uint32_t cmdline;
    uint32_t mods_count;
    uint32_t mods_addr;
    uint32_t syms[4];
    uint32_t mmap_length;
    uint32_t mmap_addr;
} multiboot_info_t;

typedef struct {
    uint32_t size;           /* 本条目大小 */
    uint64_t addr;           /* 内存区起始物理地址 */
    uint64_t len;            /* 内存区长度 */
    uint32_t type;           /* 1=可用 2=保留 */
} __attribute__((packed)) memory_map_entry_t;

#endif
