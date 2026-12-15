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

/* Aster Kernel - 内存管理
 * 三部分组成：物理页帧位图分配器(PMM)、32位分页、bump 内核堆
 * 技术依据：OSDev Wiki - Page Frame Allocation / Paging / Kernel Heap
 */
#include <memory.h>
#include <printk.h>
#include <multiboot.h>

/* ============ 1. 物理页帧分配器 ============ */
#define PAGE_SIZE       4096
#define MAX_PAGES       (128 * 1024 * 1024 / PAGE_SIZE)   /* 支持最多 128MB */
#define BITMAP_WORDS    (MAX_PAGES / 32)

static uint32_t pmm_bitmap[BITMAP_WORDS];   /* bit=1 已用, bit=0 空闲 */
static uint32_t pmm_total_pages = 0;
static uint32_t pmm_free_pages  = 0;

extern uint32_t _kernel_end;   /* 链接脚本符号：内核映像结束 */

static inline void pmm_set_used(uint32_t page)
{
    pmm_bitmap[page / 32] |= (1u << (page % 32));
}

static inline void pmm_set_free(uint32_t page)
{
    pmm_bitmap[page / 32] &= ~(1u << (page % 32));
}

static inline int pmm_is_free(uint32_t page)
{
    return !(pmm_bitmap[page / 32] & (1u << (page % 32)));
}

void pmm_init(multiboot_info_t *mbi)
{
    uint32_t i;

    /* 默认全部标记为已用 */
    for (i = 0; i < BITMAP_WORDS; i++) pmm_bitmap[i] = 0xFFFFFFFF;

    /* 基线：mem_upper 是 1MB 以上的 KB 数，页索引从 256 开始 */
    uint32_t kb = (mbi->flags & MULTIBOOT_INFO_MEMORY) ? mbi->mem_upper : 8192;
    uint32_t start_page = 0x100000 / PAGE_SIZE;          /* = 256 */
    uint32_t end_page = start_page + kb / 4;             /* 每页 4KB */
    if (end_page > MAX_PAGES) end_page = MAX_PAGES;
    pmm_total_pages = end_page;
    for (i = start_page; i < end_page; i++) pmm_set_free(i);

    /* 用 mmap 把保留区（type != 1）重新标记为已用，修正基线 */
    if (mbi->flags & MULTIBOOT_INFO_MEM_MAP) {
        memory_map_entry_t *e = (memory_map_entry_t *)(uintptr_t)mbi->mmap_addr;
        uint32_t off = 0;
        while (off + 8 <= mbi->mmap_length) {
            uint32_t esize = e->size;
            if (esize < 8) break;
            if (e->type != MULTIBOOT_MEMORY_AVAILABLE) {
                uint64_t start = e->addr;
                uint64_t end   = e->addr + e->len;
                uint32_t p = (uint32_t)(start / PAGE_SIZE);
                uint32_t n = (uint32_t)(end / PAGE_SIZE);
                if (n > MAX_PAGES) n = MAX_PAGES;
                if (p < start_page) p = start_page;
                for (; p < n; p++) pmm_set_used(p);
            }
            off += esize;
            e = (memory_map_entry_t *)((uint8_t *)e + esize);
        }
    }

    /* 内核占用区（0 到 _kernel_end 之后 64KB）标记为已用 */
    uint32_t kernel_pages = ((uint32_t)&_kernel_end + 0x10000) / PAGE_SIZE + 1;
    for (i = 0; i < kernel_pages && i < MAX_PAGES; i++) pmm_set_used(i);

    /* 统计空闲页 */
    pmm_free_pages = 0;
    for (i = 0; i < pmm_total_pages; i++)
        if (pmm_is_free(i)) pmm_free_pages++;
}

void *pmm_alloc_page(void)
{
    for (uint32_t i = 0; i < pmm_total_pages; i++) {
        if (pmm_is_free(i)) {
            pmm_set_used(i);
            pmm_free_pages--;
            return (void *)(uintptr_t)(i * PAGE_SIZE);
        }
    }
    return (void *)0;   /* 内存耗尽 */
}

void pmm_free_page(void *page)
{
    uint32_t i = (uint32_t)(uintptr_t)page / PAGE_SIZE;
    if (i < pmm_total_pages && !pmm_is_free(i)) {
        pmm_set_free(i);
        pmm_free_pages++;
    }
}

uint32_t pmm_free_page_count(void) { return pmm_free_pages; }

/* ============ 2. 32 位分页 ============ */
#define PD_ENTRIES 1024
#define PT_ENTRIES 1024
#define PAGE_PRESENT 0x1
#define PAGE_RW      0x2
#define PAGE_USER    0x4   /* U/S 位：简化版让低 16MB 用户可访问 */

/* 页目录和页表必须 4096 字节对齐 */
static uint32_t page_directory[PD_ENTRIES] __attribute__((aligned(4096)));
static uint32_t page_table[4][PT_ENTRIES]   __attribute__((aligned(4096)));

void paging_init(void)
{
    uint32_t i, t;

    /* 清空页目录 */
    for (i = 0; i < PD_ENTRIES; i++) page_directory[i] = 0;

    /* identity map 物理内存前 16MB：虚拟地址 == 物理地址 */
    for (t = 0; t < 4; t++) {
        for (i = 0; i < PT_ENTRIES; i++) {
            uint32_t phys = (t * PT_ENTRIES + i) * PAGE_SIZE;
            page_table[t][i] = phys | PAGE_PRESENT | PAGE_RW | PAGE_USER;
        }
        /* PDE 指向页表物理地址（identity map 下虚拟地址即物理地址） */
        uint32_t pt_phys = (uint32_t)(uintptr_t)&page_table[t][0];
        page_directory[t] = pt_phys | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    }

    /* 加载 CR3 = 页目录物理地址 */
    uint32_t pd_phys = (uint32_t)(uintptr_t)&page_directory[0];
    __asm__ volatile ("mov %0, %%cr3" :: "r"(pd_phys));

    /* 设置 CR0.PG(bit31) 和 CR0.PE(bit0) 启用分页 */
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000001;
    __asm__ volatile ("mov %0, %%cr0" :: "r"(cr0));

    printk("[OK] Paging enabled (identity map 16MB, 4KB pages)\n");
}

/* ============ 3. 内核堆 (bump allocator) ============ */
#define HEAP_ALIGN 8
static uint8_t *heap_brk = 0;
static uint8_t *heap_end = 0;
static uint32_t heap_used = 0;

void *kmalloc(uint32_t size)
{
    if (size == 0) size = 1;
    size = (size + HEAP_ALIGN - 1) & ~(HEAP_ALIGN - 1);

    if (!heap_brk || (uint32_t)(heap_end - heap_brk) < size) {
        /* 从 PMM 申请新页扩充堆 */
        void *p = pmm_alloc_page();
        if (!p) return (void *)0;
        if (!heap_brk) {
            heap_brk = (uint8_t *)p;
            heap_end = heap_brk + PAGE_SIZE;
        } else {
            /* 只在当前页连续时扩展，否则丢弃碎片页（简单实现） */
            if (heap_end == (uint8_t *)p) {
                heap_end += PAGE_SIZE;
            } else {
                pmm_free_page(p);
                return (void *)0;   /* 不连续，bump 分配器无法拼接 */
            }
        }
    }

    void *ret = heap_brk;
    heap_brk += size;
    heap_used += size;
    return ret;
}

void kfree(void *ptr) { (void)ptr; }   /* bump 分配器不支持单独释放 */
uint32_t kmalloc_used(void) { return heap_used; }
