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
/* 用户指针边界校验：addr..addr+len 是否完全落在用户可访问区（.user页/用户栈区）。
 * 依据 Linux write(2) EFAULT 语义。syscall 用它防止用户传内核地址读取敏感数据。 */
int  is_user_range(uint32_t addr, uint32_t len);

/* ---- 内核堆 (fixed-block / size-class 分配器) ----
 * 按 2 的幂分 8 个尺寸等级(16..2048)，每级一个空闲链表；
 * 缺块时从 PMM 申请一页切成等大槽。块头记录 magic/等级/状态。
 * 支持真正的 kfree（放回对应链表）与 double-free 检测。
 */
void    *kmalloc(uint32_t size);
void     kfree(void *ptr);
uint32_t kmalloc_used(void);
uint32_t kmalloc_free_bytes(void);   /* 各空闲链表中的可用字节总数 */
void     kmalloc_selftest(void);     /* 分配/写入/释放/再分配自检，打印 PASS/FAIL */

#endif
