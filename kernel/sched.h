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
#include <idt.h>        /* registers_t：fork 复制 int 0x80 中断帧用 */

/* Aster Kernel - 优先级轮转调度器
 * 设计依据：
 *  1) OSDev Wiki <Context_Switching> 软件上下文切换一节
 *     "provide a function that saves the current stack pointer (ESP) and
 *      reloads a new stack pointer (SS:ESP)"；callee-saved 寄存器随栈保存。
 *  2) Linux 2.6.18 kernel/sched.c 的 O(1) 调度器（Ingo Molnar, 2002）
 *     —— 本文件采用其"优先级决定时间片长度"的核心思想：
 *       * include/linux/sched.h:487-490  "Priority values are inverted:
 *         lower p->prio value means higher priority"（优先级数值越小越高）
 *       * kernel/sched.c:172-173  SCALE_PRIO(x,prio) =
 *         max(x * (MAX_PRIO - prio) / (MAX_USER_PRIO/2), MIN_TIMESLICE)
 *       * kernel/sched.c:163-168  "The higher a thread's priority, the bigger
 *         timeslices it gets ... even the lowest priority thread gets
 *         MIN_TIMESLICE worth of execution time"（低优先级也不饿死）
 *     —— 只取思想，不复制代码；本实现为单 CPU、线性扫描选任务，
 *        远非 Linux 的位图 O(1) 结构。
 *
 * 抢占语义（重要，与 Linux 2.6.18 一致）：
 *   Linux 2.6.18 不是"每 tick 都按优先级抢占"。它用 need_resched 标志位：
 *     kernel/sched.c:3034-3039  时间片用尽 -> dequeue_task(active) +
 *                               set_tsk_need_resched(p) + 重算 effective_prio
 *     kernel/sched.c:1508        try_to_wake_up()   唤醒更高优先级任务时抢占
 *     kernel/sched.c:1666        wake_up_new_task() 创建更高优先级任务时抢占
 *   即"正在跑的任务能一直跑到自己的时间片结束"，
 *   只有"新被唤醒/创建的更高优先级任务"才能立刻踢掉它。
 *   若每 tick 都按优先级选，同级任务会退化成每 tick 互切，优先级语义失效。
 */

#define SCHED_MAX_TASKS 6
#define TASK_STACK_SIZE 8192

/* ---- 优先级与时间片参数 ----
 * prio 采用 Linux 的反向约定：0 = 最高优先级，数值越大优先级越低
 * （Linux: include/linux/sched.h:487-490 "Priority values are inverted:
 *   lower p->prio value means higher priority"）。
 *
 * 时间片按优先级线性缩放，公式与 Linux 2.6.18 kernel/sched.c:172-180 的
 * SCALE_PRIO 同构：
 *     slice = max(x * (MAX_PRIO - prio) / (MAX_PRIO/2), MIN_TIMESLICE)
 *     优先级优于默认值的用 DEF_SLICE 的 4 倍（Linux 对应 DEF_TIMESLICE*4）
 * Linux 的取值范围是 [800ms ... 100ms ... 5ms]（sched.c:164-167），
 * 本实现按 8 个优先级档位等比缩放：
 *   prio 0 -> 80 tick(0.8s), 1 -> 70, 2 -> 60, 3 -> 50,
 *   prio 4 -> 10 tick(0.1s), 5 -> 7, 6 -> 5, 7 -> 2
 * CPU 份额因此近似正比于优先级权重，而最低优先级任务仍保有最小时间片。 */
#define SCHED_MAX_PRIO      8       /* 优先级档位 0..7 */
#define SCHED_DEF_PRIO      4       /* 默认优先级（对应 nice 0） */
#define SCHED_MIN_SLICE     1       /* 最小时间片：10ms（Linux: 1 jiffy） */
#define SCHED_DEF_SLICE     10      /* 默认时间片：100ms */
#define SCHED_MAX_SLICE     80      /* 最大时间片：800ms */

/* 交互性加成（Linux 的 interactivity bonus）：
 * Linux 2.6.18 kernel/sched.c:132-160 用 sleep_avg（睡眠/等待时长）派生 bonus，
 * 再由 __normal_prio()（:713-724）算出 prio = static_prio - (bonus - MAX_BONUS/2)：
 *   等待越久 -> bonus 越大 -> prio 越小 -> 实际优先级越高（CPU hog 则被罚）。
 * Linux 的 MAX_BONUS=10 覆盖 40 个用户优先级档（约 1/4 档/级），
 * 本实现按同比例取 MAX_BONUS=2 覆盖 8 档，实际优先级浮动 ±1 档。 */
#define SCHED_MAX_BONUS     2       /* bonus 上限；实际浮动 ±MAX_BONUS/2 = ±1 档 */
#define SCHED_MAX_WAIT_AVG  100     /* wait_avg 上限（tick） */

#define TASK_UNUSED   0
#define TASK_RUNNABLE 1
#define TASK_DEAD     2
#define TASK_ZOMBIE   3   /* 已退出、等待父进程 wait 回收（Linux 0.11 exit.c 同名状态） */
#define TASK_BLOCKED  4   /* 在 wait 中阻塞，等待子进程退出 */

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
    uint32_t parent_pid;   /* 父进程 pid（fork 设置，wait 匹配子进程用） */
    int      exit_code;    /* 子进程退出码（ZOMBIE 时由 exit 写入，wait 读出） */
    uint32_t prio;         /* 优先级，0=最高（Linux 反向约定） */
    uint32_t slice_ticks;  /* 本任务时间片长度（tick），由 prio 缩放得出 */
    uint32_t slice_used;   /* 当前时间片已用 tick 数 */
    uint32_t wait_avg;     /* 交互性指标：等待时长均值（Linux sleep_avg 的近似） */
    uint32_t cpu_ticks;    /* 累计获得 CPU 的 tick 数（用于统计优先级效果） */
    uint32_t expired;      /* 1=本轮时间片已用尽，在 expired 集等待下一轮 */
    struct task *next;     /* 单循环链表，实现 round-robin */
} task_t;

extern task_t *current_task;

void sched_init(void);
int  sched_create(const char *name, task_entry_t entry);
/* 创建用户态任务：独立页目录 + 独立用户栈物理页，入口 code 在 Ring3 执行 */
int  sched_create_user(const char *name, uint32_t code, uint32_t user_stack, uint32_t tag);
/* 按 pid 查任务（供隔离验证用） */
task_t *sched_task_by_pid(uint32_t pid);
/* ---- 进程管理（v0.8.0，参考 Linux 0.11 copy_process / do_exit / sys_waitpid）----
 * fork：复制当前用户进程的地址空间（私有页+用户栈页），子进程从 int 0x80
 *       返回点以 eax=0 继续，父进程返回子进程 pid。
 * exit：把当前用户进程置为 ZOMBIE 并记录退出码，唤醒阻塞中的父进程。
 * wait：回收一个 ZOMBIE 子进程（pid 指定或 -1 表示任意），返回子进程 pid，
 *       通过 *status 带回退出码；无子进程返回 -1(ECHILD)。 */
int  sched_fork(registers_t *regs);
void sched_exit(int code);
int  sched_wait(int pid, int *status);
/* 运行时调整优先级：0=最高。返回 0 成功，-1 失败。
 * 时间片会立即按新优先级重算（Linux set_user_nice 的简化版）。 */
int  sched_set_priority(int pid, uint32_t prio);
uint32_t sched_get_priority(int pid);
/* 打印各任务的优先级 / 时间片 / CPU tick 统计（演示优先级效果） */
void sched_print_stats(void);
/* 调度器启动以来的 tick 总数 */
uint32_t sched_tick_count(void);
/* 取走"需要打印统计快照"的标志：返回 1 表示该打印了 */
int sched_stats_requested(void);
void sched_yield(void);
/* 显式让出给优先级更高的任务（Linux TASK_PREEMPTS_CURR 语义） */
void sched_yield_highest(void);
void sched_shutdown(void);
void sched_demo(void);
/* fork/wait/exit 演示：启动一个用户进程，它 fork 出子进程并 wait 回收 */
void sched_fork_demo(void);

/* 抢占式钩子：由 IRQ0 (timer) 在 EOI 之后调用。
 * scheduler 已启动且到达调度周期时，切到下一任务（切换点位于 ISR 栈内）。 */
void sched_on_timer_irq(void);

#endif
