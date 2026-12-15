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

/* Aster Kernel - 协作式轮转调度器实现
 * 参考：OSDev Wiki <Context_Switching>、Linux 0.01 kernel/sched.c 的调度思想
 * 说明：本阶段所有任务运行在 Ring0、共享同一分页（identity map），
 *       切换只换内核栈，不改 CR3，因此不需要刷 TLB。
 */
#include <sched.h>
#include <printk.h>

extern void switch_to(uint32_t *old_esp, uint32_t new_esp);
extern void jump_to_task(uint32_t new_esp);

/* 任务控制块静态数组 + 每任务独立内核栈（16 字节对齐供 SSE 安全） */
static task_t tasks[SCHED_MAX_TASKS];
static uint8_t task_stacks[SCHED_MAX_TASKS][TASK_STACK_SIZE]
    __attribute__((aligned(16)));

task_t *current_task = 0;
static uint32_t task_count = 0;

/* 抢占式：由定时器中断驱动的轮转开关与分频 */
static volatile int sched_preempt_enabled = 0;
static uint32_t preempt_divisor = 0;
#define PREEMPT_TICKS_PER_SLICE 30   /* 100Hz 下每 30 tick = 0.3s 切换一次 */

/* 预置一个新任务的栈，使其第一次被 switch_to 切入时如同从 switch_to 返回。
 * 栈布局（从高地址往低地址压）须与 switch.S 的恢复顺序一致：
 *   retaddr -> ebp -> ebx -> esi -> edi -> eflags
 * 切入后 popfl/pop edi/esi/ebx/ebp/ret，ret 弹 trampoline 入口。 */
static uint32_t make_initial_stack(uint32_t slot, void (*trampoline)(void))
{
    uint32_t top = (uint32_t)(uintptr_t)&task_stacks[slot][TASK_STACK_SIZE];
    top &= ~0xFu;                       /* 16B 对齐 */
    uint32_t *sp = (uint32_t *)top;

    *--sp = (uint32_t)(uintptr_t)trampoline;  /* ret -> trampoline */
    *--sp = 0;                          /* ebp */
    *--sp = 0;                          /* ebx */
    *--sp = 0;                          /* esi */
    *--sp = 0;                          /* edi */
    *--sp = 0x202;                      /* eflags: IF=1 (中断开) */
    return (uint32_t)(uintptr_t)sp;     /* 指向 eflags，即上下文顶部 */
}

/* 任务退出 trampoline：调用用户入口，返回后自标记 DEAD 并让出 */
static void task_trampoline(void)
{
    task_entry_t entry = current_task->entry;
    entry();
    current_task->state = TASK_DEAD;
    for (;;) sched_yield();
}

void sched_init(void)
{
    for (uint32_t i = 0; i < SCHED_MAX_TASKS; i++) {
        tasks[i].state = TASK_UNUSED;
        tasks[i].next = &tasks[i];
    }
    task_count = 0;
    current_task = 0;
}

int sched_create(const char *name, task_entry_t entry)
{
    if (task_count >= SCHED_MAX_TASKS) return -1;
    uint32_t slot = task_count;
    tasks[slot].pid    = slot + 1;
    tasks[slot].state  = TASK_RUNNABLE;
    tasks[slot].name   = name;
    tasks[slot].entry  = entry;
    tasks[slot].esp    = make_initial_stack(slot, task_trampoline);

    /* 插入循环链表尾部；current_task 为 0 时本任务自环 */
    if (current_task == 0) {
        tasks[slot].next = &tasks[slot];
        current_task = &tasks[slot];
    } else {
        task_t *p = current_task;
        while (p->next != current_task) p = p->next;
        p->next = &tasks[slot];
        tasks[slot].next = current_task;
    }
    task_count++;
    return (int)tasks[slot].pid;
}

/* 轮转：找到下一个 RUNNABLE 任务，切换过去；跳过 DEAD/UNUSED */
void sched_yield(void)
{
    if (current_task == 0) return;
    task_t *old = current_task;
    task_t *next = old->next;
    uint32_t guard = 0;
    while (next->state != TASK_RUNNABLE && guard++ <= SCHED_MAX_TASKS)
        next = next->next;
    if (next == old) return;            /* 没有其它可运行任务 */
    if (next->state != TASK_RUNNABLE) return;
    current_task = next;
    switch_to(&old->esp, next->esp);
}

void sched_shutdown(void)
{
    for (uint32_t i = 0; i < task_count; i++)
        if (tasks[i].state == TASK_RUNNABLE)
            tasks[i].state = TASK_DEAD;
}

/* ---- 演示任务：三个任务交替打印。
 * 抢占式下任务不主动 yield，由定时器 IRQ0 强制切换；协作式（-Coop）下主动 yield。 */
#ifdef ASTER_COOP
static volatile int use_preempt = 0;   /* -Coop：任务主动 yield，关闭 IRQ0 抢占 */
#else
static volatile int use_preempt = 1;   /* 默认：IRQ0 抢占式 */
#endif

static void task_body(const char *tag, uint32_t pid, volatile uint32_t *counter)
{
    for (;;) {
        (*counter)++;
        printk("[TASK %s] pid=%d tick=%d\n", tag, pid, *counter);
        for (volatile uint32_t d = 0; d < 500000; d++) { }  /* 延时，放大交替效果 */
        if (!use_preempt) sched_yield();                    /* 协作式才主动让出 */
    }
}

static void task_a(void) { static volatile uint32_t c = 0; task_body("A", 1, &c); }
static void task_b(void) { static volatile uint32_t c = 0; task_body("B", 2, &c); }
static void task_c(void) { static volatile uint32_t c = 0; task_body("C", 3, &c); }

/* 定时器中断钩子：在 irq_dispatch 发过 EOI 之后被调用。
 * 注意此时处于 IRQ0 的 C 处理函数栈中（isr.S 已压 registers_t），
 * 抢占式切换必须在这里完成——switch_to 保存的正是这个 ISR 栈指针。 */
void sched_on_timer_irq(void)
{
    if (!sched_preempt_enabled || current_task == 0) return;
    if (++preempt_divisor < PREEMPT_TICKS_PER_SLICE) return;
    preempt_divisor = 0;
    sched_yield();
}

/* 演示入口：创建三个任务并轮转运行。
 * 默认是抢占式：定时器 IRQ0 每 PREEMPT_TICKS_PER_SLICE 个 tick 强制切换；
 * build-llvm.ps1 -Coop 可切回协作式（任务主动 yield）。 */
void sched_demo(void)
{
    sched_init();
#ifdef ASTER_COOP
    sched_preempt_enabled = 0;   /* 协作式：不启用 IRQ0 抢占钩子 */
#else
    sched_preempt_enabled = 1;   /* 抢占式：IRQ0 会调用 sched_on_timer_irq */
#endif
    printk("[OK] Scheduler: round-robin ready (max %d tasks)\n", SCHED_MAX_TASKS);
    sched_create("A", task_a);
    sched_create("B", task_b);
    sched_create("C", task_c);
#ifdef ASTER_COOP
    printk("[OK] 3 tasks created, entering COOPERATIVE round-robin...\n");
#else
    printk("[OK] 3 tasks created, PREEMPTIVE round-robin (IRQ0, 0.3s slice)...\n");
#endif

    /* 单向切入第一个任务栈（不保存返回点，演示不再回到原内核执行流） */
    jump_to_task(current_task->esp);
    for (;;) sched_yield();   /* 不可达，仅满足编译器 */
}
