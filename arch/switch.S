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

/* Aster Kernel - 软件上下文切换
 * 依据 OSDev Wiki <Context_Switching> 软件上下文切换：
 *   保存当前 ESP 到旧任务的 esp 槽，加载新任务 ESP，恢复 callee-saved 寄存器。
 * 按 i386 System V ABI，调用者负责保存 eax/ecx/edx，被调函数负责保存
 *   ebx/esi/edi/ebp；EFLAGS 用 pushf/popf 随栈保存，返回地址由 call/ret 压弹。
 *
 * void switch_to(uint32_t *old_esp, uint32_t new_esp)
 *   old_esp = 保存当前栈指针的目的地址
 *   new_esp = 新任务的栈指针（该栈上已按本函数返回布局预置上下文）
 */

.section .text
.global switch_to
.type switch_to, @function
switch_to:
    /* 压栈顺序：调用时 call 已压返回地址；这里再压 callee-saved + eflags */
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    pushfl

    /* 保存当前 ESP：esp 现在指向刚压入的 eflags（即上下文顶部） */
    movl 24(%esp), %eax        /* old_esp 参数（5 次 push 共 20B + 返回地址 4B） */
    movl %esp, (%eax)

    /* 加载新 ESP 并反向恢复 */
    movl 28(%esp), %esp        /* new_esp 参数 */
    popfl
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret                        /* 弹新任务预置的返回地址，切入其执行点 */
.size switch_to, . - switch_to

/* void jump_to_task(uint32_t new_esp)
 * 单向切入第一个任务：只加载新栈、恢复上下文，不保存当前内核栈。
 * 用于演示入口（切入后不再返回原内核执行流）。 */
.global jump_to_task
.type jump_to_task, @function
jump_to_task:
    movl 4(%esp), %esp
    popfl
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret
.size jump_to_task, . - jump_to_task
