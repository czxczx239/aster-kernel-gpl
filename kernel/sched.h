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

#ifndef ASTER_SCHED_H
#define ASTER_SCHED_H

#include <types.h>

/* Aster Kernel - 协作式轮转调度器
 * 设计依据：OSDev Wiki <Context_Switching> 软件上下文切换一节
 *   "provide a function that saves the current stack pointer (ESP) and
 *    reloads a new stack pointer (SS:ESP)"；callee-saved 寄存器随栈保存。
 * 与 Linux 0.01 的 switch_to() 同思路：切换只换内核栈指针，不切 CR3
 *   （本阶段所有内核线程共享同一分页，故不涉及 TLB 刷新）。
 */

#define SCHED_MAX_TASKS 4
#define TASK_STACK_SIZE 8192

#define TASK_UNUSED   0
#define TASK_RUNNABLE 1
#define TASK_DEAD     2

typedef void (*task_entry_t)(void);

typedef struct task {
    uint32_t esp;          /* 保存的内核栈指针，由 switch_to 更新 */
    uint32_t pid;
    uint32_t state;
    const char *name;
    task_entry_t entry;
    uint32_t pd_phys;      /* 本任务页目录物理地址（CR3），0=共享内核目录 */
    void *private_page;    /* 本任务私有物理页，映射到 TASK_PRIVATE_VADDR */
    void *user_stack_phys; /* 用户态栈物理页（仅用户态任务） */
    uint32_t kstack_top;   /* 本任务内核栈顶 -> 写入 TSS.esp0（Ring3 中断落点） */
    uint32_t is_user;      /* 1=用户态任务(Ring3)，0=内核态任务(Ring0) */
    uint32_t user_code;    /* 用户态入口虚拟地址 */
    uint32_t user_stack;   /* 用户态栈顶虚拟地址 */
    uint32_t user_tag;     /* 用户进程标记（演示用） */
    struct task *next;     /* 单循环链表，实现 round-robin */
} task_t;

extern task_t *current_task;

void sched_init(void);
int  sched_create(const char *name, task_entry_t entry);
/* 创建用户态任务：独立页目录 + 独立用户栈物理页，入口 code 在 Ring3 执行 */
int  sched_create_user(const char *name, uint32_t code, uint32_t user_stack, uint32_t tag);
/* 按 pid 查任务（供隔离验证用） */
task_t *sched_task_by_pid(uint32_t pid);
void sched_yield(void);
void sched_shutdown(void);
void sched_demo(void);

/* 抢占式钩子：由 IRQ0 (timer) 在 EOI 之后调用。
 * scheduler 已启动且到达调度周期时，切到下一任务（切换点位于 ISR 栈内）。 */
void sched_on_timer_irq(void);

#endif
