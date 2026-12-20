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

    /* 内核占用区（0 到 _kernel_end 之后 64KB）标记为已用。
     * higher-half 下 _kernel_end 是高地址，需 V2P 转回物理地址。 */
    uint32_t kernel_pages = (V2P(&_kernel_end) + 0x10000) / PAGE_SIZE + 1;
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

/* ============ 2. 32 位分页（含用户/内核权限隔离） ============
 * 低 16MB identity map。默认每个 4KB 页为 Supervisor（U/S=0），
 * 内核代码/数据/栈/堆受到硬件保护；仅以下页设为 User（U/S=1）：
 *   - .user 段独占页（用户态测试程序代码+数据）
 *   - 用户栈页 0x90000
 * 依据 OSDev Wiki/Paging：PDE 与 PTE 的 U/S 必须同时为 1 用户态才可访问。
 */
#define PD_ENTRIES 1024
#define PT_ENTRIES 1024
#define PAGE_PRESENT 0x1
#define PAGE_RW      0x2
#define PAGE_USER    0x4

extern uint32_t _user_start;    /* linker.ld: .user 段起止 */
extern uint32_t _user_end;
/* 用户栈区：栈从 0x90000 向下增长，预留连续 4 页(16KB)供其使用 */
#define USER_STACK_TOP  0x90000u
#define USER_STACK_LO   0x8d000u

/* 页目录和页表必须 4096 字节对齐 */
static uint32_t page_directory[PD_ENTRIES] __attribute__((aligned(4096)));
static uint32_t page_table[4][PT_ENTRIES]   __attribute__((aligned(4096)));

void paging_init(void)
{
    uint32_t i, t;

    /* 用户区页帧号（按 4KB 对齐）——必须转成物理地址再与 phys 比较。
     * 高半构建下 &_user_start 是 0xC0109000，而下方 phys 遍历 0..16MB 低地址，
     * 直接比较永不匹配 -> 用户代码页 PTE 缺 USER 位 -> Ring3 取指 #PF(ERR=0x5)。
     * V2P() 在普通构建是恒等、高半构建减 0xC0000000，两种构建统一正确。 */
    uint32_t user_code_page = V2P(&_user_start) & 0xFFFFF000u;
    uint32_t user_code_end  = (V2P(&_user_end) + 4095u) & 0xFFFFF000u;

    /* 清空页目录 */
    for (i = 0; i < PD_ENTRIES; i++) page_directory[i] = 0;

    /* identity map 前 16MB；逐页设置 U/S 权限 */
    for (t = 0; t < 4; t++) {
        for (i = 0; i < PT_ENTRIES; i++) {
            uint32_t phys = (t * PT_ENTRIES + i) * PAGE_SIZE;
            uint32_t flags = PAGE_PRESENT | PAGE_RW;   /* 默认 Supervisor */
            /* 用户代码页 + 用户栈区(向下增长)开放 User 访问 */
            if ((phys >= user_code_page && phys < user_code_end) ||
                (phys >= USER_STACK_LO && phys <= USER_STACK_TOP))
                flags |= PAGE_USER;
            page_table[t][i] = phys | flags;
        }
        /* PDE 带 USER 位：否则该目录覆盖的所有页用户态都进不去 */
        uint32_t pt_phys = V2P(&page_table[t][0]);
        page_directory[t] = pt_phys | PAGE_PRESENT | PAGE_RW | PAGE_USER;
#ifdef ASTER_HIGH_HALF
        /* higher-half：把同一张页表也挂到 PDE[768..771]（0xC0000000..0xC0400000），
         * 这样切到本页目录后，当前高半 EIP/栈/数据仍有映射，不会 #PF triple fault。 */
        page_directory[768 + t] = pt_phys | PAGE_PRESENT | PAGE_RW | PAGE_USER;
#endif
    }

    /* 加载 CR3 = 页目录物理地址 */
    uint32_t pd_phys = V2P(&page_directory[0]);
    __asm__ volatile ("mov %0, %%cr3" :: "r"(pd_phys));

    /* 设置 CR0.PG(bit31) 和 CR0.PE(bit0) 启用分页 */
    uint32_t cr0;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000001;
    __asm__ volatile ("mov %0, %%cr0" :: "r"(cr0));

    printk("[OK] Paging + isolation enabled (kernel Supervisor, user code %x-%x, stack %x-%x)\n",
           user_code_page, user_code_end, USER_STACK_LO, USER_STACK_TOP);
}

/* ---- 每进程独立页目录 ----
 * 每个任务一份独立页目录（4KB 对齐）。前 4 个 PDE 指向全局共享的
 * page_table[0..3]（低 16MB identity map，内核 Supervisor），
 * 这样切换 CR3 后内核代码/数据/ISR 栈仍处处有效（栈在低 1MB）。
 * 第 5 个 PDE (index 4 -> 虚拟 4MB) 指向该任务独立页表，
 * 其 PTE[0] 把 TASK_PRIVATE_VADDR 映射到该任务的私有物理页。
 *
 * 槽位数必须 >= SCHED_MAX_TASKS（6）：曾用 4 时，5 个任务里第 5 个被
 * 钳制到最后一个槽位，直接覆盖了第 4 个任务的页目录与私有页表，
 * 导致两个用户进程读到同一物理页（地址空间隔离验证 FAIL）。
 * 现在超出容量返回 0（失败），不再静默覆盖。 */
#define MAX_TASK_DIRS 8
static uint32_t task_page_dirs[MAX_TASK_DIRS][PD_ENTRIES] __attribute__((aligned(4096)));
static uint32_t task_private_pt[MAX_TASK_DIRS][PT_ENTRIES] __attribute__((aligned(4096)));
static uint32_t task_dir_count = 0;

uint32_t paging_create_task_dir(void *private_phys, void *user_stack_phys)
{
    if (task_dir_count >= MAX_TASK_DIRS) return 0;   /* 槽位耗尽：失败，不覆盖已有槽位 */
    uint32_t slot = task_dir_count++;

    uint32_t *pd = task_page_dirs[slot];
    uint32_t *pt = task_private_pt[slot];
    uint32_t i;

    for (i = 0; i < PD_ENTRIES; i++) pd[i] = 0;
    /* 共享内核低 16MB 的 4 个页表。
     * PDE 必须带 USER 位：x86 要求 PDE 与 PTE 同时为 User 才允许用户态访问
     * （U/S 两级都要设，缺一不可）。内核页在共享 page_table 里的 PTE 没有
     * USER 位，因此仍然只有 Supervisor 能访问，隔离不被破坏。 */
    for (i = 0; i < 4; i++) {
        pd[i] = V2P(&page_table[i][0]) | PAGE_PRESENT | PAGE_RW | PAGE_USER;
#ifdef ASTER_HIGH_HALF
        pd[768 + i] = pd[i];   /* 高半内核映射：切 CR3 后高地址 EIP/栈仍有效 */
#endif
    }

    /* 私有页表：
     *   PTE[0]  -> 私有物理页（内核用，Supervisor 可读写）
     *   PTE[16] -> 本进程的用户栈物理页（映射到 USER_STACK_VADDR，User 可读写）
     * 各进程的用户栈映射到同一 VA 但不同物理页 => 用户栈互相隔离。 */
    for (i = 0; i < PT_ENTRIES; i++) pt[i] = 0;
    pt[0] = ((uint32_t)(uintptr_t)private_phys & 0xFFFFF000u) | PAGE_PRESENT | PAGE_RW;
    if (user_stack_phys)
        pt[USER_STACK_PTE_IDX] = ((uint32_t)(uintptr_t)user_stack_phys & 0xFFFFF000u)
                                  | PAGE_PRESENT | PAGE_RW | PAGE_USER;

    /* PDE[4] 覆盖虚拟地址 16MB..20MB（起点即 TASK_PRIVATE_VADDR），指向该任务私有页表。
     * PDE 带 USER 位，用户栈页才能被用户态访问。 */
    pd[4] = V2P(&pt[0]) | PAGE_PRESENT | PAGE_RW | PAGE_USER;

    return V2P(pd);   /* 返回页目录物理地址供 CR3 使用 */
}

void paging_switch_dir(uint32_t pd_phys)
{
    __asm__ volatile ("mov %0, %%cr3" :: "r"(pd_phys));
}

/* 用户指针边界校验：范围完全落在 .user 代码页或用户栈区才允许。
 * 与 paging_init 的 U/S 设置保持一致；防止用户传内核地址读取敏感数据。
 * 返回 1=合法用户区，0=非法（内核区/越界/溢出）。 */
int is_user_range(uint32_t addr, uint32_t len)
{
    uint32_t user_code_page = ((uint32_t)(uintptr_t)&_user_start) & 0xFFFFF000u;
    uint32_t user_code_end  = (((uint32_t)(uintptr_t)&_user_end) + 4095u) & 0xFFFFF000u;
    uint32_t end;

    if (len == 0) return 0;
    /* 溢出检查：addr+len 回绕则非法 */
    if (addr > 0xFFFFFFFFu - len) return 0;
    end = addr + len - 1;   /* 闭区间末端 */

    /* 必须整体落在单一用户区内（不允许跨越两段之间的内核区） */
    int in_code = (addr >= user_code_page && end < user_code_end);
    int in_stack = (addr >= USER_STACK_LO && end <= USER_STACK_TOP);
    /* 每进程用户栈区：同一 VA，各进程映射到不同物理页 */
    int in_ustack = (addr >= USER_STACK_VADDR && end < USER_STACK_VADDR + USER_STACK_SIZE);
    /* ELF exec 加载页（0x08048000）*/
    int in_elf = is_elf_load_range(addr, end - addr + 1);
    return (in_code || in_stack || in_ustack || in_elf) ? 1 : 0;
}

/* ---- ELF exec 任务地址空间（v0.7.0）----
 * ELF 程序链接到 0x08048000（PDE index 32）。用户栈仍在 USER_STACK_VADDR
 * （0x1010000，PDE index 4）。需要两张页表：一张给 PDE[4]（用户栈），
 * 一张给 PDE[32]（ELF 段）。内核低 16MB identity map（PDE[0..3]）共享。 */
#define ELF_PDE_INDEX   (ELF_LOAD_VADDR / 0x400000u)   /* = 32 */
static uint32_t elf_task_pd[PD_ENTRIES]          __attribute__((aligned(4096)));
static uint32_t elf_stack_pt[PT_ENTRIES]         __attribute__((aligned(4096)));
static uint32_t elf_code_pt[PT_ENTRIES]          __attribute__((aligned(4096)));
static int      elf_task_used = 0;

int is_elf_load_range(uint32_t addr, uint32_t len)
{
    if (len == 0) return 0;
    if (addr > 0xFFFFFFFFu - (len - 1)) return 0;
    return (addr >= ELF_LOAD_VADDR && (addr + len - 1) < ELF_LOAD_VADDR + ELF_LOAD_SIZE);
}

uint32_t paging_create_elf_task_dir(void *elf_phys, void *user_stack_phys)
{
    if (elf_task_used || !elf_phys || !user_stack_phys) return 0;
    elf_task_used = 1;

    for (uint32_t i = 0; i < PD_ENTRIES; i++) elf_task_pd[i] = 0;

    /* 共享内核低 16MB：PDE[0..3] 指向全局 page_table[0..3]，带 USER 位
     * （内核页 PTE 无 USER 位，仍是 Supervisor，隔离不被破坏） */
    for (uint32_t i = 0; i < 4; i++) {
        elf_task_pd[i] = V2P(&page_table[i][0]) | PAGE_PRESENT | PAGE_RW | PAGE_USER;
#ifdef ASTER_HIGH_HALF
        elf_task_pd[768 + i] = elf_task_pd[i];   /* 高半内核映射 */
#endif
    }

    /* 用户栈页：PDE[4] -> elf_stack_pt, PTE[16] -> 用户栈物理页 */
    for (uint32_t i = 0; i < PT_ENTRIES; i++) elf_stack_pt[i] = 0;
    elf_stack_pt[USER_STACK_PTE_IDX] = ((uint32_t)(uintptr_t)user_stack_phys & 0xFFFFF000u)
                                        | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    elf_task_pd[4] = V2P(&elf_stack_pt[0]) | PAGE_PRESENT | PAGE_RW | PAGE_USER;

    /* ELF 段页表：PDE[32] -> 虚拟 0x08048000，对应 PTE -> ELF 段物理页 */
    for (uint32_t i = 0; i < PT_ENTRIES; i++) elf_code_pt[i] = 0;
    uint32_t elf_pte = (ELF_LOAD_VADDR >> 12) & 0x3FFu;
    elf_code_pt[elf_pte] = ((uint32_t)(uintptr_t)elf_phys & 0xFFFFF000u)
                           | PAGE_PRESENT | PAGE_RW | PAGE_USER;
    elf_task_pd[ELF_PDE_INDEX] = V2P(&elf_code_pt[0])
                                 | PAGE_PRESENT | PAGE_RW | PAGE_USER;

    return V2P(elf_task_pd);
}

/* ============ 3. 内核堆 (fixed-block size-class 分配器) ============
 * 设计依据：OSDev Wiki - Memory Allocation（固定大小分配 + FreeList 池）。
 * 8 个尺寸等级 16/32/64/128/256/512/1024/2048，每级一条空闲链表。
 * 缺块时向 PMM 申请一页，切成等大槽挂入对应链表（O(1) 分配/释放）。
 * 块头 16 字节：magic(4) + size_class(4) + magic2(4) + pad(4)，
 * 用户指针指向块头之后；kfree 由用户指针反推块头校验并归还。
 */
#define NUM_CLASSES  8
#define BLOCK_MAGIC  0xA5A5BEEFu   /* 用于块有效性 / double-free 检测 */
#define BLOCK_MAGIC2 0x5A5A2112u
#define USER_ALIGN   16u

/* 等级 -> 用户区大小（2 的幂，16..2048） */
static const uint32_t class_size[NUM_CLASSES] = {
    16, 32, 64, 128, 256, 512, 1024, 2048
};

/* 每个槽 = 块头 + 用户区，16 字节对齐 */
typedef struct block_header {
    uint32_t magic;       /* BLOCK_MAGIC：已分配 / 已释放用 0 标记 */
    uint32_t class_idx;   /* 所属尺寸等级 */
    uint32_t magic2;      /* 双重校验 */
    uint32_t pad;
} block_header_t;

#define BLOCK_HEADER_SIZE  ((uint32_t)sizeof(block_header_t))   /* = 16 */

/* 空闲链表节点直接复用用户区的前 4/8 字节（此时块已释放，用户数据无效） */
typedef struct free_node {
    struct free_node *next;
} free_node_t;

static free_node_t *free_list[NUM_CLASSES];   /* 每级空闲链表头 */
static uint32_t heap_used = 0;                /* 当前已分配用户字节 */
static uint32_t heap_free_bytes = 0;          /* 各空闲链表可用字节 */
static uint32_t heap_alloc_fail = 0;          /* 分配失败计数（自检用） */

/* 把一个页面切成该等级的多个槽，挂入空闲链表 */
static void heap_refill(uint32_t c)
{
    void *page = pmm_alloc_page();
    if (!page) return;

    uint32_t slot_size = BLOCK_HEADER_SIZE + class_size[c];
    /* 槽大小按 16 对齐（块头已 16，class_size 是 16 的倍数） */
    uint32_t n = PAGE_SIZE / slot_size;
    /* higher-half 下 pmm 返回物理地址，写堆需转成内核虚拟地址 */
    uint8_t *base = (uint8_t *)(uintptr_t)P2V((uint32_t)(uintptr_t)page);

    for (uint32_t i = 0; i < n; i++) {
        uint8_t *slot = base + i * slot_size;
        block_header_t *h = (block_header_t *)slot;
        h->magic     = 0;              /* 0 = 空闲 */
        h->class_idx = c;
        h->magic2    = 0;
        free_node_t *node = (free_node_t *)(slot + BLOCK_HEADER_SIZE);
        node->next = free_list[c];
        free_list[c] = node;
        heap_free_bytes += class_size[c];
    }
}

/* size -> 尺寸等级索引；超出最大等级返回 -1 */
static int class_of(uint32_t size)
{
    for (uint32_t c = 0; c < NUM_CLASSES; c++)
        if (size <= class_size[c]) return (int)c;
    return -1;
}

void *kmalloc(uint32_t size)
{
    if (size == 0) size = 1;
    int c = class_of(size);
    if (c < 0) { heap_alloc_fail++; return (void *)0; }  /* 超大请求暂不支持 */

    if (!free_list[c]) heap_refill((uint32_t)c);
    if (!free_list[c]) { heap_alloc_fail++; return (void *)0; }

    free_node_t *node = free_list[c];
    free_list[c] = node->next;
    heap_free_bytes -= class_size[c];

    /* 用户指针反推块头，打上已分配标记 */
    uint8_t *user = (uint8_t *)node;
    block_header_t *h = (block_header_t *)(user - BLOCK_HEADER_SIZE);
    h->magic  = BLOCK_MAGIC;
    h->magic2 = BLOCK_MAGIC2;
    heap_used += class_size[c];
    return (void *)user;
}

void kfree(void *ptr)
{
    if (!ptr) return;
    uint8_t *user = (uint8_t *)ptr;
    block_header_t *h = (block_header_t *)(user - BLOCK_HEADER_SIZE);

    /* 校验：magic 必须匹配，且等级合法 —— 捕获 double-free / 野指针 */
    if (h->magic != BLOCK_MAGIC || h->magic2 != BLOCK_MAGIC2) return;
    uint32_t c = h->class_idx;
    if (c >= NUM_CLASSES) return;

    h->magic  = 0;      /* 清空标记：再次 free 会被上面的检查挡住 */
    h->magic2 = 0;
    if (heap_used >= class_size[c]) heap_used -= class_size[c];

    free_node_t *node = (free_node_t *)user;
    node->next = free_list[c];
    free_list[c] = node;
    heap_free_bytes += class_size[c];
}

uint32_t kmalloc_used(void)      { return heap_used; }
uint32_t kmalloc_free_bytes(void) { return heap_free_bytes; }

/* 内核堆自检：分配所有等级 -> 写模式 -> 释放 -> 再分配（验证复用） */
void kmalloc_selftest(void)
{
    void *p[NUM_CLASSES];
    int ok = 1;

    for (uint32_t c = 0; c < NUM_CLASSES; c++) {
        p[c] = kmalloc(class_size[c]);
        if (!p[c]) { ok = 0; break; }
        /* 写入边界值，验证用户区可写且互不重叠 */
        ((uint8_t *)p[c])[0] = (uint8_t)(0xA0 + c);
        ((uint8_t *)p[c])[class_size[c] - 1] = (uint8_t)(0x0A + c);
    }

    /* 校验写入内容 */
    for (uint32_t c = 0; c < NUM_CLASSES; c++) {
        if (!p[c]) break;
        if (((uint8_t *)p[c])[0] != (uint8_t)(0xA0 + c) ||
            ((uint8_t *)p[c])[class_size[c] - 1] != (uint8_t)(0x0A + c)) {
            ok = 0; break;
        }
    }

    uint32_t used_before_free = heap_used;
    for (uint32_t c = 0; c < NUM_CLASSES; c++) kfree(p[c]);
    if (heap_used != 0) ok = 0;                       /* 全部释放后应为 0 */

    /* 再次分配同样大小 —— 应命中刚归还的空闲链表，不新增 PMM 页 */
    uint32_t pages_before = pmm_free_page_count();
    for (uint32_t c = 0; c < NUM_CLASSES; c++) {
        void *q = kmalloc(class_size[c]);
        if (!q) { ok = 0; break; }
        kfree(q);
    }
    uint32_t pages_after = pmm_free_page_count();

    /* double-free 检测：释放同一指针两次，第二次应被忽略（used 保持不变） */
    void *d = kmalloc(32);
    uint32_t used_after_first = 0;
    if (d) {
        kfree(d);
        used_after_first = heap_used;
        kfree(d);                                     /* 应被 magic 校验挡住 */
        if (heap_used != used_after_first) ok = 0;
    }

    printk("[HEAP] selftest: %s (used_peak=%d B, reuse_pages=%d, fail=%d)\n",
           ok ? "PASS" : "FAIL", used_before_free,
           (int)(pages_before - pages_after), heap_alloc_fail);
}
