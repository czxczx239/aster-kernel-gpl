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

/* Aster Kernel - 用户态切换与系统调用存根
 * 依据 OSDev Wiki: Task State Segment / GDT Tutorial
 */

.extern syscall_dispatch

.section .text

/* tss_load(selector) —— ltr 加载任务状态段 */
.global tss_load
.type tss_load, @function
tss_load:
    mov 4(%esp), %ax
    ltr %ax
    ret
.size tss_load, . - tss_load

/* jump_to_user(code_addr, stack_addr)
 * 用 iret 从 Ring0 切换到 Ring3：
 * 构造 CPU 自动弹出的栈帧（从高到低压入 SS/ESP/EFLAGS/CS/EIP） */
.global jump_to_user
.type jump_to_user, @function
jump_to_user:
    mov 4(%esp), %eax       /* code_addr */
    mov 8(%esp), %edx       /* stack_addr */

    pushl $0x23             /* SS  = 用户数据段 selector */
    pushl %edx              /* ESP = 用户栈 */
    pushfl                  /* EFLAGS（CPL 仍为 0，iret 降为 3 时清 IF 需谨慎） */
    popl %edx
    orl  $0x200, %edx       /* 设置 IF=1，用户态允许中断 */
    pushl %edx
    pushl $0x1B             /* CS  = 用户代码段 selector (DPL=3) */
    pushl %eax              /* EIP = 用户代码入口 */
    iret
.size jump_to_user, . - jump_to_user

/* int 0x80 系统调用存根
 * 与 isr_common_stub 同构，但调用 syscall_dispatch(registers_t*)
 * CPU 从 Ring3 经中断门进 Ring0 时，自动用 TSS.ESP0 切换内核栈，
 * 并压入 SS/ESP/EFLAGS/CS/EIP，之后本存根再压寄存器，布局与 registers_t 一致。 */
.global isr128
.type isr128, @function
isr128:
    pushl $0                /* err_code 占位 */
    pushl $128              /* int_no */
    pusha
    mov %ds, %ax
    push %eax
    mov $0x10, %ax          /* 内核数据段 */
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs

    push %esp
    call syscall_dispatch
    add $4, %esp

    pop %eax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    popa
    add $8, %esp            /* 丢弃 int_no/err_code */
    iret
.size isr128, . - isr128

/* fork_child_enter —— fork 子进程第一次被 switch_to 切入后的入口 (v0.8.0)
 * 栈布局由 sched.c 的 make_fork_stack() 预置：切入后 ESP 正好指向伪造
 * iret 帧的 EIP 字段。此处只需恢复用户段寄存器并把 EAX 清零，然后 iret
 * 回到用户态 int 0x80 的下一条指令——即 fork() 返回点。
 * 依据 Linux 0.11 kernel/fork.c copy_process(): "p->tss.eax = 0"，
 * 子进程 fork 返回 0，父进程返回子进程 pid。 */
.global fork_child_enter
.type fork_child_enter, @function
fork_child_enter:
    mov $0x23, %eax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    xor %eax, %eax          /* fork() 在子进程返回 0 */
    iret
.size fork_child_enter, . - fork_child_enter
