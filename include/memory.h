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

/* Higher Half 支持：内核链接在 0xC0000000，但页表/CR3 需要物理地址。
 * V2P(虚拟地址)=物理地址。普通内核 KERNEL_BASE=0，higher-half=0xC0000000。 */
#ifdef ASTER_HIGH_HALF
#define KERNEL_BASE 0xC0000000u
#else
#define KERNEL_BASE 0x0u
#endif
#define V2P(x) ((uint32_t)(uintptr_t)(x) - KERNEL_BASE)
#define P2V(x) ((uint32_t)(x) + KERNEL_BASE)

/* ---- 物理页帧分配器 (bitmap) ---- */
void     pmm_init(multiboot_info_t *mbi);
void    *pmm_alloc_page(void);
void     pmm_free_page(void *page);
uint32_t pmm_free_page_count(void);

/* ---- 32 位分页 (identity map 0-16MB) ---- */
void paging_init(void);

/* ---- 每进程独立地址空间（v0.4.1）----
 * 每个任务一个独立页目录：共享内核低 16MB identity map（Supervisor），
 * 并把一个"私有页"映射到所有任务相同的虚拟地址 TASK_PRIVATE_VADDR，
 * 但指向不同物理页 —— 以此证明切换 CR3 后地址空间相互隔离。
 * 依据 OSDev Wiki/Paging：CR3 存页目录物理地址，PDE/PTE 的 P/RW/US 位，
 * MOV to CR3 使非 Global 的 TLB 项失效。
 */
/* 注意：pd[i] 覆盖 i*4MB。低 16MB identity map 用 pd[0..3]，
 * 故私有页虚拟地址必须是 pd[4] 的起点 0x1000000 (16MB)。
 * 曾误用 0x400000（是 pd[1]，落在共享 identity map 内）导致各任务互相覆盖。 */
#define TASK_PRIVATE_VADDR  0x1000000u  /* 16MB，PD[4] 起点，低16MB identity map 之外 */

/* 用户态栈：每个用户进程把各自的物理页映射到同一虚拟地址 USER_STACK_VADDR，
 * 从而实现用户栈隔离。位于 PD[4] 内，PTE 索引 = (0x1010000-0x1000000)/4096 = 16。 */
#define USER_STACK_VADDR     0x1010000u
#define USER_STACK_PTE_IDX   16
#define USER_STACK_SIZE      4096u
/* 用户数据槽：同样映射到各进程自己的物理页，用于演示"同一 VA 不同值"的隔离效果 */
#define USER_DATA_VADDR      0x1010100u

/* ELF 用户程序加载区：经典 Linux 用户入口地址 0x08048000，占一页。
 * exec 演示把 ELF 的 PT_LOAD 段（链接到该地址）映射到这里，User 权限。 */
#define ELF_LOAD_VADDR       0x08048000u
#define ELF_LOAD_SIZE        0x1000u
/* 判断 addr..addr+len 是否完全落在 ELF 加载页内 */
int is_elf_load_range(uint32_t addr, uint32_t len);

uint32_t paging_create_task_dir(void *private_phys, void *user_stack_phys);  /* 返回新页目录物理地址 */
/* 为 ELF exec 建一个用户任务页目录：共享内核映射 + ELF 页映射 + 用户栈。
 * 返回页目录物理地址，失败返回 0。 */
uint32_t paging_create_elf_task_dir(void *elf_phys, void *user_stack_phys);
void     paging_switch_dir(uint32_t pd_phys);          /* 写 CR3 切地址空间 */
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
