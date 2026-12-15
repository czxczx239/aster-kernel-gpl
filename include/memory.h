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

#ifndef ASTER_MEMORY_H
#define ASTER_MEMORY_H

#include <types.h>
#include <multiboot.h>

/* ---- 物理页帧分配器 (bitmap) ---- */
void     pmm_init(multiboot_info_t *mbi);
void    *pmm_alloc_page(void);
void     pmm_free_page(void *page);
uint32_t pmm_free_page_count(void);

/* ---- 32 位分页 (identity map 0-8MB) ---- */
void paging_init(void);

/* ---- 内核堆 (bump allocator) ---- */
void    *kmalloc(uint32_t size);
void     kfree(void *ptr);
uint32_t kmalloc_used(void);

#endif
