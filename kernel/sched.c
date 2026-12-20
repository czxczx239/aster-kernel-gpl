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

/* Aster Kernel - 优先级轮转调度器实现
 * 参考：OSDev Wiki <Context_Switching>、Linux 2.6.18 kernel/sched.c 的 O(1) 调度器思想
 * 说明：本阶段所有任务运行在 Ring0/共享内核映射，切换只换内核栈 + CR3。
 */
#include <sched.h>
#include <printk.h>
#include <memory.h>
#include <string.h>     /* memcpy：fork 复制用户地址空间 */
#include <userland.h>   /* tss_set_kernel_stack() / user_program() */

extern void switch_to(uint32_t *old_esp, uint32_t new_esp);
extern void jump_to_task(uint32_t new_esp);
extern void jump_to_user(uint32_t code, uint32_t stack);
extern void fork_child_enter(void);   /* user.S：子进程 iret 回用户态、eax=0 */

/* 前向声明：创建任务时需要用它判断新任务是否应立即抢占 */
static uint32_t eff_prio(const task_t *t);
/* 前向声明：统一切换出口，定义在下方 */
static void switch_task(task_t *old, task_t *next);

/* 任务控制块静态数组 + 每任务独立内核栈（16 字节对齐供 SSE 安全） */
static task_t tasks[SCHED_MAX_TASKS];
static uint8_t task_stacks[SCHED_MAX_TASKS][TASK_STACK_SIZE]
    __attribute__((aligned(16)));

task_t *current_task = 0;
static uint32_t task_count = 0;

/* 抢占式：由定时器中断驱动的时间片计时开关 */
static volatile int sched_preempt_enabled = 0;

/* 1=调度器已切入任务栈并开始按 tick 调度。
 * 0=仅完成初始化（此时创建任务不触发抢占，避免在栈未就绪时切换）。 */
static volatile int sched_running = 0;

/* 自调度启动以来的 tick 总数（用于统计快照与验收） */
static uint32_t sched_tick_total = 0;

/* 统计快照采样点（tick）：到点后由任务上下文打印一次份额统计 */
static const uint32_t stats_sample_ticks[] = { 300, 600, 900, 1200 };
#define STATS_SAMPLE_COUNT \
    (sizeof(stats_sample_ticks) / sizeof(stats_sample_ticks[0]))
static uint32_t stats_sample_idx = 0;
static volatile int stats_snapshot_pending = 0;

/* 时间片长度按优先级线性缩放 —— 与 Linux 2.6.18 kernel/sched.c:172-180 同构：
 *     SCALE_PRIO(x, prio) = max(x * (MAX_PRIO - prio) / (MAX_PRIO/2), MIN_TIMESLICE)
 *     static_prio_timeslice(static_prio):
 *         if (static_prio < NICE_TO_PRIO(0))  return SCALE_PRIO(DEF_TIMESLICE*4, prio);
 *         else                                 return SCALE_PRIO(DEF_TIMESLICE, prio);
 * 依据 Linux 源码注释(kernel/sched.c:163-168)：
 *   "The higher a thread's priority, the bigger timeslices it gets during
 *    one round of execution. But even the lowest priority thread gets
 *    MIN_TIMESLICE worth of execution time."
 * 因此高优先级任务获得更大 CPU 份额，而最低优先级任务也不会饿死。
 * 本实现对应关系：MAX_PRIO=8 对应 Linux 的 MAX_PRIO=140（按比例缩放），
 *              NICE_TO_PRIO(0) 对应 SCHED_DEF_PRIO=4。
 *   prio 0 -> 80 tick (0.8s), 1 -> 70, 2 -> 60, 3 -> 50,
 *   prio 4 -> 10 tick (0.1s), 5 -> 7, 6 -> 5, 7 -> 2 */
static uint32_t slice_for_prio(uint32_t prio)
{
    uint32_t x;
    uint32_t s;
    if (prio >= SCHED_MAX_PRIO) prio = SCHED_MAX_PRIO - 1;
    /* 优于默认优先级的一档，用 4 倍基准（Linux: DEF_TIMESLICE*4） */
    x = (prio < SCHED_DEF_PRIO) ? (SCHED_DEF_SLICE * 4) : SCHED_DEF_SLICE;
    s = (x * (SCHED_MAX_PRIO - prio)) / (SCHED_MAX_PRIO / 2);
    if (s < SCHED_MIN_SLICE) s = SCHED_MIN_SLICE;
    if (s > SCHED_MAX_SLICE) s = SCHED_MAX_SLICE;
    return s;
}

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
    tasks[slot].kstack_top = (uint32_t)(uintptr_t)&task_stacks[slot][TASK_STACK_SIZE] & ~0xFu;
    tasks[slot].is_user = 0;
    tasks[slot].prio    = SCHED_DEF_PRIO;
    tasks[slot].slice_ticks = slice_for_prio(SCHED_DEF_PRIO);
    tasks[slot].slice_used  = 0;
    tasks[slot].expired = 0;
    tasks[slot].wait_avg = 0;
    tasks[slot].cpu_ticks = 0;

    /* 每进程独立地址空间：分配私有物理页 + 建独立页目录 */
    void *priv = pmm_alloc_page();
    tasks[slot].private_page = priv;
    tasks[slot].pd_phys = priv ? paging_create_task_dir(priv, 0) : 0;
    if (priv) {
        /* 在私有页写入本任务标记（通过 TASK_PRIVATE_VADDR 映射访问） */
        volatile uint32_t *p = (volatile uint32_t *)TASK_PRIVATE_VADDR;
        /* 注意：此刻 CR3 仍是内核目录，需临时切到本任务目录才能写到它的私有页 */
        uint32_t save_cr3;
        __asm__ volatile ("mov %%cr3, %0" : "=r"(save_cr3));
        paging_switch_dir(tasks[slot].pd_phys);
        *p = 0xA0000000u | tasks[slot].pid;   /* 标记：A0000001 / 2 / 3 */
        paging_switch_dir(save_cr3);
    }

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
    /* 新任务优先级高于当前任务 -> 立即抢占。
     * 对应 Linux 2.6.18 kernel/sched.c:1665-1666 的 wake_up_new_task()：
     *     if (TASK_PREEMPTS_CURR(p, rq)) resched_task(rq->curr);
     * (sched_running 守卫：演示初始化阶段栈尚未就绪，不做切换) */
    if (sched_running && current_task && current_task != &tasks[slot] &&
        eff_prio(&tasks[slot]) < eff_prio(current_task)) {
        switch_task(current_task, &tasks[slot]);
    }
    return (int)tasks[slot].pid;
}

/* 用户态任务 trampoline：以 iret 进入 Ring3。
 * 进入前把用户栈铺成"一次 call 之后"的布局：[ESP]=伪返回地址，[ESP+4]=参数 tag。 */
static void user_task_trampoline(void)
{
    task_t *t = current_task;
    *(volatile uint32_t *)t->user_stack = 0;                 /* 伪返回地址 */
    *(volatile uint32_t *)(t->user_stack + 4) = t->user_tag; /* 第 1 个参数 */
    /* iret 进用户态：CS/SS/EFLAGS/EIP/ESP 由 jump_to_user 构造 */
    jump_to_user(t->user_code, t->user_stack);
    for (;;) { }
}

/* 创建用户态任务：独立页目录(CR3) + 独立用户栈物理页 */
int sched_create_user(const char *name, uint32_t code, uint32_t user_stack, uint32_t tag)
{
    if (task_count >= SCHED_MAX_TASKS) return -1;
    uint32_t slot = task_count;
    tasks[slot].pid     = slot + 1;
    tasks[slot].state   = TASK_RUNNABLE;
    tasks[slot].name    = name;
    tasks[slot].entry   = 0;
    tasks[slot].is_user = 1;
    tasks[slot].user_code  = code;
    tasks[slot].user_stack = user_stack;
    tasks[slot].user_tag   = tag;
    tasks[slot].kstack_top = (uint32_t)(uintptr_t)&task_stacks[slot][TASK_STACK_SIZE] & ~0xFu;
    tasks[slot].esp     = make_initial_stack(slot, user_task_trampoline);
    tasks[slot].prio    = SCHED_DEF_PRIO;
    tasks[slot].slice_ticks = slice_for_prio(SCHED_DEF_PRIO);
    tasks[slot].slice_used  = 0;
    tasks[slot].expired = 0;
    tasks[slot].wait_avg = 0;
    tasks[slot].cpu_ticks = 0;

    void *priv   = pmm_alloc_page();
    void *ustack = pmm_alloc_page();
    tasks[slot].private_page     = priv;
    tasks[slot].user_stack_phys  = ustack;
    tasks[slot].pd_phys = (priv && ustack) ? paging_create_task_dir(priv, ustack) : 0;

    /* 插入循环链表尾部 */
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
    /* 同 sched_create()：新任务优先级更高则立即抢占
     * （Linux: wake_up_new_task() -> TASK_PREEMPTS_CURR） */
    if (sched_running && current_task && current_task != &tasks[slot] &&
        eff_prio(&tasks[slot]) < eff_prio(current_task)) {
        switch_task(current_task, &tasks[slot]);
    }
    return (int)tasks[slot].pid;
}

task_t *sched_task_by_pid(uint32_t pid)
{
    for (uint32_t i = 0; i < task_count; i++)
        if (tasks[i].pid == pid) return &tasks[i];
    return 0;
}

/* ==================== 进程管理 v0.8.0 ====================
 * 设计依据：
 *  - Linux 0.11 kernel/fork.c copy_process(): 复制 task_struct，"p->tss.eax = 0"
 *    （子进程 fork 返回 0），eip/eflags/esp 等寄存器从父的中断帧复制；
 *    kernel/exit.c do_exit() 置 TASK_ZOMBIE；sys_waitpid() 回收 ZOMBIE 子进程。
 *  - Linux 2.6.18 kernel/fork.c do_fork(): copy_process() + wake_up_new_task()。
 * 本实现为单 CPU、静态任务数组，只取上述语义，不复制数据结构。
 */

/* 构造 fork 子进程的内核栈：从高到低预置
 *   [iret 帧: eip/cs/eflags/esp/ss]  <- fork_child_enter iret 用
 *   [ret 目标: fork_child_enter]
 *   [ebp/ebx/esi/edi/eflags]         <- switch_to 恢复用
 * switch_to 切入后 ret 到 fork_child_enter，其 esp 恰指向 iret 帧的 eip。
 * iret 从父 int 0x80 中断帧恢复 eip/eflags/esp -> 回到 fork 调用点之后。 */
static uint32_t make_fork_stack(uint32_t slot, registers_t *regs)
{
    uint32_t top = (uint32_t)(uintptr_t)&task_stacks[slot][TASK_STACK_SIZE];
    top &= ~0xFu;
    uint32_t *sp = (uint32_t *)top;

    /* iret 帧（push 顺序从高到低：ss, esp, eflags, cs, eip） */
    *--sp = regs->ss;             /* ss    = 0x23 用户数据段 */
    *--sp = regs->useresp;        /* esp   = 用户栈指针（与父相同 VA，页已复制） */
    *--sp = regs->eflags | 0x200; /* eflags: IF=1 */
    *--sp = regs->cs;             /* cs    = 0x1B 用户代码段 */
    *--sp = regs->eip;            /* eip   = int 0x80 下一条指令 = fork 返回点 */
    /* switch_to 恢复帧：通用寄存器必须取父 int 0x80 中断帧里的值，
     * 否则子进程 ebp=0 -> 局部数组地址 -0x4c(%ebp)=0xffffffb4 -> EFAULT。
     * 对齐 Linux 0.11 copy_process() 复制 ebp/ebx/esi/edi/esp 全部寄存器。
     * switch_to 恢复顺序：popfl / pop edi / pop esi / pop ebx / pop ebp / ret，
     * 故 push 顺序（高->低）必须与之相反：retaddr, ebp, ebx, esi, edi, eflags。 */
    *--sp = (uint32_t)(uintptr_t)fork_child_enter;  /* ret -> 子进程入口 */
    *--sp = regs->ebp;            /* ebp：栈帧基址，子进程须与父一致 */
    *--sp = regs->ebx;            /* ebx */
    *--sp = regs->esi;            /* esi */
    *--sp = regs->edi;            /* edi */
    *--sp = 0x202;                /* eflags IF=1 */
    return (uint32_t)(uintptr_t)sp;
}

int sched_fork(registers_t *regs)
{
    if (task_count >= SCHED_MAX_TASKS) return -1;
    if (!current_task || !current_task->is_user) return -1;

    uint32_t slot = task_count;
    task_t *parent = current_task;

    /* 复制父的用户地址空间到新物理页（当前 CR3 仍是父目录，虚拟地址可读） */
    void *new_priv = pmm_alloc_page();
    void *new_ustack = pmm_alloc_page();
    if (!new_priv || !new_ustack) {
        if (new_priv) pmm_free_page(new_priv);
        if (new_ustack) pmm_free_page(new_ustack);
        return -1;
    }
    memcpy(new_priv, (const void *)TASK_PRIVATE_VADDR, 4096);
    memcpy(new_ustack, (const void *)USER_STACK_VADDR, 4096);

    uint32_t pd = paging_create_task_dir(new_priv, new_ustack);
    if (!pd) {
        pmm_free_page(new_priv);
        pmm_free_page(new_ustack);
        return -1;
    }

    task_t *child = &tasks[slot];
    child->pid     = slot + 1;
    child->state   = TASK_RUNNABLE;
    child->name    = "child";
    child->entry   = 0;
    child->is_user = 1;
    child->private_page    = new_priv;
    child->user_stack_phys = new_ustack;
    child->pd_phys = pd;
    child->kstack_top = (uint32_t)(uintptr_t)&task_stacks[slot][TASK_STACK_SIZE] & ~0xFu;
    child->esp     = make_fork_stack(slot, regs);
    child->user_code  = regs->eip;
    child->user_stack = regs->useresp;
    child->user_tag   = parent->user_tag;
    child->parent_pid = parent->pid;
    child->exit_code  = 0;
    child->prio       = parent->prio;
    child->slice_ticks = parent->slice_ticks;
    child->slice_used  = 0;
    child->wait_avg = 0;
    child->cpu_ticks = 0;
    child->expired  = 0;

    /* 插入循环链表尾（Linux 2.6 wake_up_new_task：新子任务进入运行队列） */
    task_t *p = parent;
    while (p->next != parent) p = p->next;
    p->next = child;
    child->next = parent;
    task_count++;

    printk("[FORK] parent pid=%d forked child pid=%d (child resumes at eip=%x, eax=0)\n",
           parent->pid, child->pid, regs->eip);
    return (int)child->pid;
}

void sched_exit(int code)
{
    if (!current_task || !current_task->is_user) return;
    task_t *t = current_task;
    t->exit_code = code;
    t->state = TASK_ZOMBIE;   /* Linux 0.11 do_exit(): current->state = TASK_ZOMBIE */
    printk("[FORK] pid=%d exit(%d) -> ZOMBIE\n", t->pid, code);

    /* 唤醒阻塞在 wait 中的父进程（Linux: tell_father -> SIGCHLD） */
    for (uint32_t i = 0; i < task_count; i++) {
        if (tasks[i].state == TASK_BLOCKED && tasks[i].pid == t->parent_pid) {
            tasks[i].state = TASK_RUNNABLE;
            break;
        }
    }
    sched_yield();
    /* 子进程已被置 ZOMBIE，不会再被调度回来；保险停机 */
    for (;;) { __asm__ volatile ("hlt"); }
}

int sched_wait(int pid, int *status)
{
    if (!current_task) return -1;
    uint32_t me = current_task->pid;

    for (;;) {
        int have_child = 0;
        for (uint32_t i = 0; i < task_count; i++) {
            task_t *t = &tasks[i];
            if (t->parent_pid != me) continue;
            if (pid > 0 && t->pid != (uint32_t)pid) continue;
            have_child = 1;
            if (t->state != TASK_ZOMBIE) continue;

            /* 找到 ZOMBIE 子进程：回收（Linux 0.11 release()） */
            int code = t->exit_code;
            uint32_t cpid = t->pid;
            if (t->private_page)    pmm_free_page(t->private_page);
            if (t->user_stack_phys) pmm_free_page(t->user_stack_phys);
            t->state = TASK_UNUSED;
            if (status) *status = code;
            printk("[FORK] pid=%d wait -> reaped child pid=%d status=%d\n", me, cpid, code);
            return (int)cpid;
        }
        if (!have_child) return -1;   /* ECHILD */

        /* 有子进程但尚未退出：阻塞让出，等 exit 唤醒 */
        current_task->state = TASK_BLOCKED;
        sched_yield();
        /* 被唤醒后 current_task 仍是本任务，回到循环重新扫描 */
    }
}

/* 交互性加成（Linux 的 interactivity bonus）：
 * Linux 2.6.18 kernel/sched.c:132-160 用 sleep_avg 派生 CURRENT_BONUS，
 * 再由 __normal_prio()（:713-724）算出：
 *     bonus = CURRENT_BONUS(p) - MAX_BONUS / 2;
 *     prio  = p->static_prio - bonus;   （prio 越小 = 优先级越高）
 * 即：等待越久 -> bonus 越大 -> prio 越小 -> 实际优先级越高；
 *     而一直占用 CPU 的任务（sleep_avg 低）会被降级。
 * 本实现用 wait_avg 近似 sleep_avg，语义同向。 */
static uint32_t eff_prio(const task_t *t)
{
    /* bonus = wait_avg 归一化到 [0, MAX_BONUS] */
    uint32_t bonus = (t->wait_avg * SCHED_MAX_BONUS) / SCHED_MAX_WAIT_AVG;
    if (bonus > SCHED_MAX_BONUS) bonus = SCHED_MAX_BONUS;

    /* prio = static_prio - (bonus - MAX_BONUS/2) */
    int32_t p = (int32_t)t->prio - ((int32_t)bonus - (int32_t)(SCHED_MAX_BONUS / 2));
    if (p < 0) p = 0;
    if (p > (int32_t)(SCHED_MAX_PRIO - 1)) p = SCHED_MAX_PRIO - 1;
    return (uint32_t)p;
}

/* 选取本轮应运行的任务：优先级最高者（prio 数值最小），同优先级内按链表 FIFO。
 * 对应 Linux 2.6.18 schedule() 的：
 *     idx = sched_find_first_bit(array->bitmap);   （bitmap 找最高优先级队列）
 *     queue = array->queue + idx;
 *     next = list_entry(queue->next, ...);         （该队列内 FIFO 队首）
 * 本实现是线性扫描而非位图 O(1)，任务数少时等价且更易读。
 *
 * 只考虑"active 集"（本轮尚未耗尽时间片的任务）；active 空了才换入 expired 集，
 * 对应 Linux 的 rq->active / rq->expired 双数组轮换（sched.c:3348-3362）。 */
static task_t *pick_next_task(void)
{
    task_t *best = 0;
    uint32_t best_prio = 0xFFFFFFFFu;

    task_t *start = current_task ? current_task->next : &tasks[0];
    task_t *c = start;
    uint32_t guard = 0;
    do {
        /* 只考虑 active 集（本轮尚未耗尽时间片），且排除当前任务自身 */
        if (c->state == TASK_RUNNABLE && !c->expired && c != current_task) {
            uint32_t p = eff_prio(c);
            if (p < best_prio) {       /* 严格小于才替换 -> 同优先级保留先遇到的（FIFO） */
                best_prio = p;
                best = c;
            }
        }
        c = c->next;
    } while (c != start && ++guard <= SCHED_MAX_TASKS);

    return best;
}

/* 查找下一个可运行任务：环形链上从当前任务之后找第一个 RUNNABLE。
 * 同优先级内为 FIFO 轮转（Linux prio_array 用 list_add_tail 入队，同层 FIFO）。
 * high_only=1 时只挑优先级严格高于（prio 数值更小）当前任务者——用于显式抢占。 */
static task_t *find_next_runnable(uint32_t high_only)
{
    if (current_task == 0) return 0;
    task_t *old = current_task;
    task_t *cand = old->next;
    task_t *fallback = 0;
    uint32_t guard = 0;
    while (guard++ <= SCHED_MAX_TASKS) {
        if (cand->state == TASK_RUNNABLE && !cand->expired) {
            if (!high_only) return cand;
            if (eff_prio(cand) < eff_prio(old)) return cand;   /* 优先级更高 */
            if (!fallback) fallback = cand;            /* 记住同级候选 */
        }
        if (cand == old) break;
        cand = cand->next;
    }
    return fallback;
}

/* 统一的任务切换出口：更新 TSS.esp0、切 CR3、保存/恢复内核栈 */
static void switch_task(task_t *old, task_t *next)
{
    old->slice_used = 0;
    current_task = next;
    next->slice_used = 0;

    /* 切到新任务前更新 TSS.esp0：Ring3 任务被中断时 CPU 用它取该任务的内核栈 */
    tss_set_kernel_stack(next->kstack_top);

    /* 切地址空间：加载新任务的页目录（CR3 物理地址）。
     * 因所有任务页目录共享低 16MB 内核映射，切换后 ISR 栈/内核代码仍有效；
     * MOV to CR3 使非 Global TLB 项失效，私有页映射随即生效（OSDev/Paging）。 */
    if (next->pd_phys) paging_switch_dir(next->pd_phys);

    switch_to(&old->esp, next->esp);
}

/* active/expired 双集轮换：active 集空了就把 expired 集整体换回来。
 * 对应 Linux 2.6.18 schedule()（sched.c:3348-3362）：
 *     array = rq->active;
 *     if (unlikely(!array->nr_active)) {
 *         rq->active  = rq->expired;    // 交换两个数组
 *         rq->expired = array;
 *     }
 * 作用：时间片用尽的任务不能连续占用 CPU，必须等一轮结束才有机会再跑，
 *       这正是 Linux 防止高优先级任务饿死低优先级任务的机制。 */
static void rotate_active_expired(void)
{
    /* 检查 active 集是否还有未耗尽时间片的任务 */
    uint32_t i;
    int active_empty = 1;
    for (i = 0; i < task_count; i++) {
        if (tasks[i].state == TASK_RUNNABLE && !tasks[i].expired) {
            active_empty = 0;
            break;
        }
    }
    if (!active_empty) return;

    /* active 空 -> expired 全量换入 active，并重置各任务的时间片 */
    for (i = 0; i < task_count; i++) {
        if (tasks[i].state == TASK_RUNNABLE && tasks[i].expired) {
            tasks[i].expired = 0;
            tasks[i].slice_used = 0;
        }
    }
}

/* 轮转：找到下一个 RUNNABLE 任务，切换过去；跳过 DEAD/UNUSED。
 * 注意：显式 yield 用"链表顺序的下一个可运行任务"，而不是"优先级最高者"——
 * 否则最高优先级的任务调用 yield 后又立刻选回自己，永远不让出（自旋）。
 * Linux 的 yield() 同理保证切到别的任务（schedule() 会先把自己重新入队）。 */
void sched_yield(void)
{
    if (current_task == 0) return;
    task_t *old = current_task;
    task_t *next = find_next_runnable(0);
    if (!next || next == old) return;   /* 没有其它可运行任务 */
    switch_task(old, next);
}

/* 显式优先级抢占：让出给优先级严格更高的可运行任务；
 * 若无更高优先级者，则退化为普通轮转。
 * 对应 Linux 2.6.18 kernel/sched.c:100-101
 *   TASK_PREEMPTS_CURR(p, rq) = ((p)->prio < (rq)->curr->prio) */
void sched_yield_highest(void)
{
    if (current_task == 0) return;
    task_t *old = current_task;
    task_t *next = find_next_runnable(1);
    if (!next || next == old) {
        next = find_next_runnable(0);
        if (!next || next == old) return;
    }
    switch_task(old, next);
}

/* 运行时调整优先级（Linux set_user_nice 的简化版）：
 * 更新 prio 并立即重算时间片长度。 */
int sched_set_priority(int pid, uint32_t prio)
{
    if (prio >= SCHED_MAX_PRIO) prio = SCHED_MAX_PRIO - 1;
    task_t *t = sched_task_by_pid((uint32_t)pid);
    if (!t) return -1;
    t->prio = prio;
    t->slice_ticks = slice_for_prio(prio);
    if (t == current_task) t->slice_used = 0;   /* 按新时间片重新计时 */
    return 0;
}

uint32_t sched_get_priority(int pid)
{
    task_t *t = sched_task_by_pid((uint32_t)pid);
    return t ? t->prio : 0xFFFFFFFFu;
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
    /* 从 TASK_PRIVATE_VADDR 读本任务私有页标记；
     * 若页表隔离+CR3 切换正确，每个任务都应读到自己写的 0xA000000{1,2,3}。 */
    volatile uint32_t *priv = (volatile uint32_t *)TASK_PRIVATE_VADDR;
    for (;;) {
        (*counter)++;
        uint32_t seen = *priv;
        printk("[TASK %s] pid=%d tick=%d priv=%x %s\n", tag, pid, *counter,
               seen, (seen == (0xA0000000u | pid)) ? "OK" : "MISMATCH");
        /* 每 50 次打印一次本任务已获得的 CPU tick（优先级越高应越多） */
        if ((*counter % 50) == 0)
            printk("[TASK %s] cpu_ticks=%d prio=%d eff=%d slice=%d\n", tag,
                   current_task->cpu_ticks, current_task->prio, eff_prio(current_task),
                   current_task->slice_ticks);
        for (volatile uint32_t d = 0; d < 500000; d++) { }  /* 延时，放大交替效果 */
        if (!use_preempt) sched_yield();                    /* 协作式才主动让出 */
    }
}

/* 按 user_tag 查找用户进程（每个用户进程的 tag 唯一：1/2） */
static task_t *find_user_task_by_tag(uint32_t tag)
{
    for (uint32_t i = 0; i < task_count; i++)
        if (tasks[i].is_user && tasks[i].user_tag == tag) return &tasks[i];
    return 0;
}

/* 隔离验证：等两个用户进程退出后，分别切到它们的页目录，读同一个虚拟地址。
 * 同一 VA 在两个进程里读到不同的值 => 地址空间确实互相独立。 */
static int verify_user_isolation(void)
{
    task_t *u1 = find_user_task_by_tag(1);
    task_t *u2 = find_user_task_by_tag(2);
    if (!u1 || !u2 || !u1->pd_phys || !u2->pd_phys) return 0;
    /* SYS_EXIT 自 v0.8.0 起把用户进程置为 ZOMBIE（Linux 0.11 do_exit 语义），
     * 旧版置 DEAD。两种终态都允许，保持默认构建验收向后兼容。 */
    if (u1->state != TASK_DEAD && u1->state != TASK_ZOMBIE) return 0;
    if (u2->state != TASK_DEAD && u2->state != TASK_ZOMBIE) return 0;

    uint32_t save_cr3;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(save_cr3));
    paging_switch_dir(u1->pd_phys);
    uint32_t m1 = *(volatile uint32_t *)USER_DATA_VADDR;
    paging_switch_dir(u2->pd_phys);
    uint32_t m2 = *(volatile uint32_t *)USER_DATA_VADDR;
    paging_switch_dir(save_cr3);

    printk("[VERIFY] same VA %x -> U1(pid%d)=%x U2(pid%d)=%x : %s\n",
           USER_DATA_VADDR, u1->pid, m1, u2->pid, m2,
           (m1 != m2 && (m1 & 0xFF) == 1 && (m2 & 0xFF) == 2) ? "ISOLATED OK" : "FAIL");
    printk("[VERIFY] user stack phys: U1=%x U2=%x (distinct=%s)\n",
           (uint32_t)(uintptr_t)u1->user_stack_phys,
           (uint32_t)(uintptr_t)u2->user_stack_phys,
           (u1->user_stack_phys != u2->user_stack_phys) ? "YES" : "NO");
    return 1;
}

static void task_a(void)
{
    static volatile uint32_t c = 0;
    static int verified = 0;
    volatile uint32_t *priv = (volatile uint32_t *)TASK_PRIVATE_VADDR;
    for (;;) {
        c++;
        if (!verified) verified = verify_user_isolation();
        uint32_t seen = *priv;
        printk("[TASK A] pid=%d tick=%d priv=%x %s\n", 1, c, seen,
               (seen == (0xA0000000u | 1)) ? "OK" : "MISMATCH");
        /* 统计快照：到采样点时打印一次各任务优先级/时间片/CPU 份额 */
        if (sched_stats_requested()) sched_print_stats();
        for (volatile uint32_t d = 0; d < 500000; d++) { }
        if (!use_preempt) sched_yield();   /* 协作式才主动让出 */
    }
}
static void task_b(void) { static volatile uint32_t c = 0; task_body("B", 2, &c); }
static void task_c(void) { static volatile uint32_t c = 0; task_body("C", 3, &c); }

/* 定时器中断钩子：在 irq_dispatch 发过 EOI 之后被调用。
 * 注意此时处于 IRQ0 的 C 处理函数栈中（isr.S 已压 registers_t），
 * 抢占式切换必须在这里完成——switch_to 保存的正是这个 ISR 栈指针。
 *
 * 每个 tick 做四件事：
 *  1. 当前任务 CPU tick 计数 +1
 *  2. 更新交互性指标 wait_avg：当前任务下降（它在跑），其它可运行任务上升（它们在等）
 *     —— 对应 Linux 的 sleep_avg 增减方向（sched.c:911 / :3388）
 *  3. 判断"是否需要重新调度"：时间片用尽 -> 本轮出局，进入 expired 集
 *     （对应 Linux 2.6.18 kernel/sched.c:3034-3039 的 update_process_times：
 *        if (!--p->time_slice) { dequeue_task(p, rq->active);
 *                                set_tsk_need_resched(p);
 *                                p->prio = effective_prio(p); ... }
 *      真实 Linux 用 need_resched 标志位传递"要调度了"，
 *      本实现直接在同一处完成切换，效果等价。）
 *  4. 需要调度时：active 集里选有效优先级最高者（同优先级 FIFO）
 *
 * 重要：Linux 2.6.18 **不是每个 tick 都按优先级抢占**。
 *   抢占（TASK_PREEMPTS_CURR + resched_task）只发生在
 *     kernel/sched.c:1508  try_to_wake_up()   —— 唤醒更高优先级任务
 *     kernel/sched.c:1666  wake_up_new_task() —— 创建更高优先级任务
 *     kernel/sched.c:2042  pull_task()        —— 负载均衡迁移
 *   也就是说：一个 runnable 的高优先级任务若不是"新被唤醒"的，
 *   不会把正在跑的任务踢下去；正在跑的任务能一直跑到自己的时间片结束。
 *   若每个 tick 都按优先级选，同级的 A/B 会变成每 tick 互切，
 *   优先级语义（时间片长短）就完全失效了。
 */
void sched_on_timer_irq(void)
{
    if (!sched_preempt_enabled || current_task == 0) return;

    sched_tick_total++;
    current_task->cpu_ticks++;
    current_task->slice_used++;

    /* 交互性指标更新：
     * Linux 中 prev->sleep_avg -= run_time（运行则降），睡眠则升（sched.c:911）。
     * 这里对称处理：正在跑的降，等待中的升。 */
    if (current_task->wait_avg > 0) current_task->wait_avg--;
    for (uint32_t i = 0; i < task_count; i++) {
        if (&tasks[i] == current_task) continue;
        if (tasks[i].state != TASK_RUNNABLE) continue;
        if (tasks[i].wait_avg < SCHED_MAX_WAIT_AVG) tasks[i].wait_avg++;
    }

    /* 时间片用尽 -> 本轮出局，进入 expired 集（Linux: dequeue_task(p, rq->active)） */
    int need_resched = 0;
    if (current_task->slice_used >= current_task->slice_ticks) {
        current_task->expired = 1;
        current_task->slice_used = 0;
        need_resched = 1;               /* set_tsk_need_resched(p) */
    }

    /* active 集空 -> 换入 expired 集（Linux: rq->active / rq->expired 交换） */
    rotate_active_expired();

    /* 没有 need_resched -> 当前任务继续跑完自己的时间片
     * （Linux：need_resched 未置位时不进入 __schedule） */
    if (!need_resched) {
        /* 统计采样点检查（放在这里，保证即使不切换也会推进） */
        if (stats_sample_idx < STATS_SAMPLE_COUNT &&
            sched_tick_total >= stats_sample_ticks[stats_sample_idx]) {
            stats_sample_idx++;
            stats_snapshot_pending = 1;
        }
        return;
    }

    /* 需要调度：选 active 集里有效优先级最高者（同优先级 FIFO 轮转） */
    task_t *next = pick_next_task();
    if (!next) {
        /* 没有别的候选：当前任务留在 active 集继续跑 */
        current_task->expired = 0;
        return;
    }
    switch_task(current_task, next);

    /* 统计采样点检查 */
    if (stats_sample_idx < STATS_SAMPLE_COUNT &&
        sched_tick_total >= stats_sample_ticks[stats_sample_idx]) {
        stats_sample_idx++;
        stats_snapshot_pending = 1;
    }
}

/* 调度器启动后的 tick 总数 */
uint32_t sched_tick_count(void) { return sched_tick_total; }

/* 取走"需要打印统计快照"的标志（返回 1 表示该打印了） */
int sched_stats_requested(void)
{
    if (!stats_snapshot_pending) return 0;
    stats_snapshot_pending = 0;
    return 1;
}

/* 终态判断：DEAD（旧版）与 ZOMBIE（v0.8.0 起，等待 wait 回收）都算已退出，
 * 不计入调度份额统计；否则退出的用户进程会因 cpu_ticks=0 被误报 OFF。 */
static int task_exited(const task_t *t)
{
    return t->state == TASK_DEAD || t->state == TASK_ZOMBIE;
}

/* ---- 优先级调度验收：实测 CPU 份额 vs 时间片比例期望 ----
 * 期望份额 = 本任务时间片 / 全部在用任务时间片之和（Linux 的时间片
 * 缩放语义：优先级越高 -> 时间片越长 -> CPU 份额越大）。
 * 实测份额 = 本任务已获 tick / 全部已获 tick。
 * 允许 ±2 个百分点的舍入偏差。 */
static void print_priority_verdict(void)
{
    uint32_t slice_total = 0, tick_total = 0;
    int ok = 1;

    for (uint32_t i = 0; i < task_count; i++) {
        if (tasks[i].state == TASK_UNUSED || task_exited(&tasks[i])) continue;
        slice_total += tasks[i].slice_ticks;
        tick_total += tasks[i].cpu_ticks;
    }
    if (!slice_total || !tick_total) return;

    printk("[RESULT] priority share check (expected = time-slice ratio):\n");
    for (uint32_t i = 0; i < task_count; i++) {
        task_t *t = &tasks[i];
        if (t->state == TASK_UNUSED || task_exited(t)) continue;
        uint32_t exp = (t->slice_ticks * 100) / slice_total;
        uint32_t act = (t->cpu_ticks * 100) / tick_total;
        int diff = (int)act - (int)exp;
        if (diff < 0) diff = -diff;
        if (diff > 2) ok = 0;
        printk("  %-4s prio=%d slice=%d expected=%d%% actual=%d%% %s\n",
               t->name, t->prio, t->slice_ticks, exp, act,
               (diff <= 2) ? "OK" : "OFF");
    }
    printk("[RESULT] %s\n",
           ok ? "PASS: CPU share proportional to priority, no task starved"
              : "FAIL: CPU share does not match priority");
}

/* 打印各任务统计：优先级、时间片、已获 CPU tick、CPU 份额、老化加成 */
void sched_print_stats(void)
{
    uint32_t total = 0;
    for (uint32_t i = 0; i < task_count; i++)
        if (tasks[i].state != TASK_UNUSED) total += tasks[i].cpu_ticks;

    printk("[SCHED] priority stats @ tick=%d (total cpu ticks=%d)\n",
           sched_tick_total, total);
    for (uint32_t i = 0; i < task_count; i++) {
        task_t *t = &tasks[i];
        if (t->state == TASK_UNUSED) continue;
        uint32_t share = total ? (t->cpu_ticks * 100) / total : 0;
        printk("  pid=%d %-4s prio=%d eff=%d slice=%d cpu_ticks=%d share=%d%% wait_avg=%d %s%s\n",
               t->pid, t->name, t->prio, eff_prio(t), t->slice_ticks,
               t->cpu_ticks, share, t->wait_avg,
               (t->state == TASK_DEAD) ? "(dead)" :
               (t->state == TASK_ZOMBIE) ? "(zombie)" : "",
               t->expired ? " (expired)" : "");
    }
    print_priority_verdict();
}

/* 演示入口：创建五个任务并按优先级调度。
 * 默认是抢占式：定时器 IRQ0 按各任务的时间片强制切换；
 * build-llvm.ps1 -Coop 可切回协作式（任务主动 yield）。
 *
 * 优先级演示：A/B/C 三个 Ring0 任务分配不同优先级（0 最高），预期 CPU 份额
 * 正比于时间片长度：
 *   A prio=0 -> 时间片 80 tick；B prio=4 -> 10 tick；C prio=6 -> 5 tick
 * 一轮 = 80+10+5 = 95 tick，因此份额约 84% / 10.5% / 5.3%，
 * 且三者都必须非零 —— 说明低优先级任务没有被饿死
 * （这正是引入 Linux active/expired 双集轮换的目的）。
 * U1/U2 设为 prio=1，让它们尽早跑完退出，使后续份额统计只反映 A/B/C。 */
void sched_demo(void)
{
    sched_init();
#ifdef ASTER_COOP
    sched_preempt_enabled = 0;   /* 协作式：不启用 IRQ0 抢占钩子 */
#else
    sched_preempt_enabled = 1;   /* 抢占式：IRQ0 会调用 sched_on_timer_irq */
#endif
    printk("[OK] Scheduler: priority round-robin ready (max %d tasks)\n", SCHED_MAX_TASKS);
    int pa = sched_create("A", task_a);
    int pb = sched_create("B", task_b);
    int pc = sched_create("C", task_c);
    /* 两个 Ring3 用户进程：各自独立的用户栈物理页 + 独立页目录，
     * 但映射到同一虚拟地址 USER_STACK_VADDR —— 用于验证地址空间隔离 */
    /* 用户栈顶：ESP 本身占 4B，返回地址槽 [ESP+0]、参数槽 [ESP+4] 也必须在
     * 映射页内，故留 8B 边距（否则会写穿到相邻未映射页 -> #PF） */
    uint32_t ustack_top = USER_STACK_VADDR + USER_STACK_SIZE - 8;
    int p1 = sched_create_user("U1", (uint32_t)(uintptr_t)user_program, ustack_top, 1);
    int p2 = sched_create_user("U2", (uint32_t)(uintptr_t)user_program, ustack_top, 2);

    /* 分配不同优先级：0 最高、数值越大越低（Linux 反向约定） */
    sched_set_priority(pa, 0);
    sched_set_priority(pb, 4);
    sched_set_priority(pc, 6);
    sched_set_priority(p1, 1);
    sched_set_priority(p2, 1);
#ifdef ASTER_COOP
    printk("[OK] 5 tasks created (3 Ring0 + 2 Ring3 user procs), entering COOPERATIVE round-robin...\n");
#else
    printk("[OK] 5 tasks created (3 Ring0 + 2 Ring3 user procs), PREEMPTIVE priority scheduling (IRQ0)\n");
#endif
    printk("[OK] priorities: A=%d B=%d C=%d (slice=%d/%d/%d ticks)\n",
           sched_get_priority(pa), sched_get_priority(pb), sched_get_priority(pc),
           slice_for_prio(0), slice_for_prio(4), slice_for_prio(6));
    printk("[EXPECT] one round = %d+%d+%d = %d ticks -> A~%d%% B~%d%% C~%d%%\n",
           slice_for_prio(0), slice_for_prio(4), slice_for_prio(6),
           slice_for_prio(0) + slice_for_prio(4) + slice_for_prio(6),
           slice_for_prio(0) * 100 / (slice_for_prio(0) + slice_for_prio(4) + slice_for_prio(6)),
           slice_for_prio(4) * 100 / (slice_for_prio(0) + slice_for_prio(4) + slice_for_prio(6)),
           slice_for_prio(6) * 100 / (slice_for_prio(0) + slice_for_prio(4) + slice_for_prio(6)));

    /* 单向切入第一个任务栈（不保存返回点，演示不再回到原内核执行流） */
    /* 先切到第一个任务的页目录：此后私有页映射才对应它自己 */
    if (current_task->pd_phys) paging_switch_dir(current_task->pd_phys);
    sched_running = 1;   /* 调度器正式开跑：此后创建任务可触发抢占 */
    jump_to_task(current_task->esp);
    for (;;) sched_yield();   /* 不可达，仅满足编译器 */
}

/* fork/wait/exit 演示（v0.8.0）：
 * 只创建一个用户进程跑 fork_test_program。父进程 fork 出子进程 -> wait 阻塞
 * -> 子进程 exit(42) 唤醒父 -> 父回收拿到 status=42。
 * 采用协作式（sched_preempt_enabled=0）：切换完全由 wait/exit 中的 sched_yield
 * 驱动，避免 timer 中断在复制地址空间/构造栈的中途切入导致竞态。 */
extern void fork_test_program(void);
void sched_fork_demo(void)
{
    sched_init();
    sched_preempt_enabled = 0;   /* 协作式，逻辑由 wait/exit 显式让出驱动 */
    printk("[OK] fork/wait/exit demo ready (cooperative)\n");

    uint32_t ustack_top = USER_STACK_VADDR + USER_STACK_SIZE - 8;
    int ppid = sched_create_user("fork-parent", (uint32_t)(uintptr_t)fork_test_program,
                                 ustack_top, 1);
    if (ppid < 0) { printk("[FORK] FAIL: cannot create parent task\n"); return; }

    /* 先切到该任务的页目录，再单向切入其内核栈 */
    if (current_task->pd_phys) paging_switch_dir(current_task->pd_phys);
    jump_to_task(current_task->esp);
    for (;;) { }
}
