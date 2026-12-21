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

/* Aster Kernel - 用户态与系统调用（简化版，对齐 Linux 0.01 思路）
 * TSS 布局/LTR/用户段依据 OSDev Wiki Task_State_Segment 与 GDT_Tutorial：
 *   ESP0@0x04, SS0@0x08, IOPB@0x64, TSS 共 104 字节
 *   用户代码段 GDT 条目3 -> selector 0x1B (DPL=3)
 *   用户数据段 GDT 条目4 -> selector 0x23 (DPL=3)
 */
#include <userland.h>
#include <string.h>     /* static inline memcpy：长字符串初始化在 Ring3 内联展开 */
#include <gdt.h>
#include <idt.h>
#include <printk.h>
#include <serial.h>
#include <vga.h>
#include <memory.h>
#include <sched.h>

/* 验证开关（默认关闭，验证方法见 docs/ARCHITECTURE.md）：
 * - USER_ISOLATION_TEST：用户态越界读内核页 -> #PF（证明地址隔离）
 * - USER_EFAULT_TEST：用户态传内核地址给 syscall -> -EFAULT（证明参数校验） */

/* ---- TSS (104 字节) ---- */
typedef struct {
    uint32_t link;
    uint32_t esp0;
    uint16_t ss0, __ss0_pad;
    uint32_t esp1;
    uint16_t ss1, __ss1_pad;
    uint32_t esp2;
    uint16_t ss2, __ss2_pad;
    uint32_t cr3, eip, eflags, eax, ecx, edx, ebx, esp, ebp, esi, edi;
    uint16_t es, __es_pad, cs, __cs_pad, ss, __ss_pad, ds, __ds_pad;
    uint16_t fs, __fs_pad, gs, __gs_pad, ldtr, __ldtr_pad;
    uint16_t iopb, __iopb_pad;
} __attribute__((packed)) tss_t;

static tss_t tss __attribute__((aligned(16)));
/* 导出给 gdt.c 在 gdt_init 时填入 TSS 描述符 */
void *aster_tss_ptr = (void *)&tss;

extern void tss_load(uint16_t sel);
extern void jump_to_user(uint32_t code, uint32_t stack);
extern void isr128(void);
extern uint32_t _stack_top;   /* 内核栈顶，用作 Ring0 中断栈 */

/* 用户态测试程序：直接调用 int 0x80，全部为 Ring3 指令（不碰内核地址） */
void user_program(uint32_t tag);
static void user_program_end(void);

static uint32_t current_pid = 1;

/* 更新 TSS.esp0（每个用户态任务切换时调用） */
void tss_set_kernel_stack(uint32_t esp0)
{
    tss.esp0 = esp0;
}

void userland_init(void)
{
    /* 1. 填充 TSS：Ring3→Ring0 中断时 CPU 从 TSS 取 SS0:ESP0 切换内核栈 */
    tss.ss0  = GDT_KERNEL_DATA;
    tss.esp0 = (uint32_t)(uintptr_t)&_stack_top;  /* Ring3→Ring0 中断时切到这里 */
    tss.iopb = sizeof(tss_t);
    /* 加载 TSS 描述符：需在 gdt.c 中已放入条目5，selector = 0x28 */
    tss_load(0x28);
    printk("[OK] TSS loaded (SS0=%x, IOPB=%d)\n", tss.ss0, tss.iopb);

    /* 2. 安装 int 0x80 系统调用门
     * type_attr 0xEE = P(1) DPL(11=3) 0 中断门(1110) -> 用户态可调用 */
    idt_set_gate(0x80, (uint32_t)isr128, GDT_KERNEL_CODE, 0xEE);
    printk("[OK] Syscall gate installed (int 0x80, DPL=3)\n");
}

/* 系统调用实现：运行在 Ring0，由 isr128 调用 */
void syscall_dispatch(registers_t *regs)
{
    switch (regs->eax) {
    case SYS_PUTS: {
        /* 边界校验：非法指针返回 -EFAULT，不读内核内存（对齐 Linux write(2)） */
        const char *s = (const char *)(uintptr_t)regs->ebx;
        uint32_t len = 0;
        /* 先验证起始字节在用户区，才敢解引用扫描长度 */
        if (!is_user_range((uint32_t)regs->ebx, 1)) {
            printk("[SYSCALL] PUTS %x rejected: -EFAULT\n", (uint32_t)regs->ebx);
            regs->eax = (uint32_t)-EFAULT;
            break;
        }
        while (s[len] && len < 4096) len++;   /* 限长防止越界扫 */
        if (!is_user_range((uint32_t)regs->ebx, len + 1)) {
            regs->eax = (uint32_t)-EFAULT;
            break;
        }
        serial_write(s);
        regs->eax = len;
        break;
    }
    case SYS_WRITE:
        if (!is_user_range((uint32_t)regs->ebx, regs->ecx)) {
            printk("[SYSCALL] WRITE %x len %d rejected: -EFAULT\n",
                   (uint32_t)regs->ebx, regs->ecx);
            regs->eax = (uint32_t)-EFAULT;
            break;
        }
        for (uint32_t i = 0; i < regs->ecx; i++)
            serial_putchar((char)((const char *)(uintptr_t)regs->ebx)[i]);
        regs->eax = regs->ecx;
        break;
    case SYS_GETPID:
        regs->eax = current_task ? current_task->pid : current_pid;
        break;
    case SYS_FORK:
        /* 传入完整中断帧：子进程从其 eip/useresp 恢复，eax 置 0 */
        regs->eax = (uint32_t)sched_fork(regs);
        break;
    case SYS_WAIT: {
        int status = 0;
        if (regs->ecx && !is_user_range((uint32_t)regs->ecx, sizeof(int))) {
            regs->eax = (uint32_t)-EFAULT;
            break;
        }
        int pid = sched_wait((int)regs->ebx, &status);
        if (pid > 0 && regs->ecx)
            *(int *)(uintptr_t)regs->ecx = status;
        regs->eax = (uint32_t)pid;
        break;
    }
    case SYS_EXIT:
        /* 用户进程退出：置 ZOMBIE + 记录退出码 + 唤醒父进程（Linux 0.11 do_exit） */
        if (current_task && current_task->is_user) {
            sched_exit((int)regs->ebx);
            for (;;) { __asm__ volatile ("hlt"); }
        }
        regs->eax = 0;
        serial_write("[USER] back in kernel.\n");
        for (;;) { __asm__ volatile ("hlt"); }
    default:
        regs->eax = (uint32_t)-1;
        break;
    }
}

/* ---- 用户态测试程序 ----
 * 放在独立的 .user 段（链接脚本 4KB 对齐），由分页设为 User 权限。
 * 用户程序以 Ring3 执行该页代码，只能访问 .user 页与用户栈页；
 * 触碰内核页（Supervisor）会触发 #PF，实现硬件级地址隔离。
 * 注意：user_program 内不得引用内核全局变量/函数，只能通过 int 0x80 陷入内核。
 */
__attribute__((section(".user")))
void user_program(uint32_t tag)
{
    (void)tag;   /* 保留参数以便将来传用户态起始标记 */

    /* 字符串放用户栈（局部数组），避免与函数共享 .user section 的类型冲突 */
    char msg[] = "Hello from Ring 3 user mode!\n";

#ifdef ASTER_USERPROC
    /* 写入本进程自己的用户数据槽：同一虚拟地址 USER_DATA_VADDR，
     * 但各进程映射到不同物理页 —— 用于验证地址空间隔离 */
    *(volatile uint32_t *)USER_DATA_VADDR = 0xC0DE0000u | tag;
#endif

    /* 全部是普通用户指令：通过 int 0x80 请求内核服务 */
    __asm__ volatile (
        "int $0x80"
        :
        : "a"(SYS_PUTS), "b"(msg)
        : "memory"
    );
    __asm__ volatile (
        "int $0x80"
        :
        : "a"(SYS_GETPID)
    );
#ifdef USER_ISOLATION_TEST
    /* 隔离验证：用户态直接读内核数据页(0x109000, Supervisor)应触发 #PF。
     * 已实测：CR2=0x109000, ERR=0x5（用户态读保护违规），证明隔离生效。 */
    __asm__ volatile (
        "mov 0x109000, %%eax"
        :
        :
        : "eax"
    );
#endif
#ifdef USER_EFAULT_TEST
    /* syscall 边界校验验证：传内核地址给 SYS_PUTS，应返回 -EFAULT 而非读内核。
     * 预期串口输出 "[SYSCALL] PUTS 109000 rejected: -EFAULT"，且不 panic。 */
    __asm__ volatile (
        "int $0x80"
        :
        : "a"(SYS_PUTS), "b"(0x109000)
        : "memory"
    );
#endif
    /* 退出：ebx=0 */
    __asm__ volatile (
        "int $0x80"
        :
        : "a"(SYS_EXIT), "b"(0)
        : "memory"
    );
}

static void user_program_end(void) { (void)user_program_end; }

/* ---- fork/wait/exit 测试用户程序 (v0.8.0) ----
 * Ring3 调用 SYS_FORK：父进程返回子 pid(>0)，子进程返回 0。
 * 子进程打印标记后 exit(42)；父进程 wait 拿到 status=42（内核侧校验打印）。
 * 全部为 Ring3 指令 + int 0x80，字符串放用户栈。 */
__attribute__((section(".user")))
void fork_test_program(void)
{
    /* 每条 <= 31 字节：让 -O2 用 movl 立即数写入栈，不生成 memcpy 调用
     * （-fno-builtin 下长字符串初始化会外链 memcpy，Ring3 无此符号） */
    char s_parent[] = "U:parent fork>0 wait\n";
    char s_child[]  = "U:child fork=0 exit42\n";
    int pid, wpid, status;

    /* 地址空间隔离验证：fork 前父在 USER_DATA_VADDR（用户栈页内）写标记。
     * 子进程继承副本后改写它；父 wait 后应仍读到原值 => 证明地址空间已复制隔离。 */
    *(volatile uint32_t *)USER_DATA_VADDR = 0xC0DE0001u;

    __asm__ volatile ("int $0x80" : "=a"(pid) : "a"(SYS_FORK) : "memory");
    if (pid == 0) {
        /* 子进程：fork()==0，改写自己的数据槽（应只影响子进程物理页） */
        *(volatile uint32_t *)USER_DATA_VADDR = 0xBABE0002u;
        __asm__ volatile ("int $0x80" :: "a"(SYS_PUTS), "b"(s_child) : "memory");
        __asm__ volatile ("int $0x80" :: "a"(SYS_EXIT), "b"(42) : "memory");
        for (;;) { }
    } else {
        /* 父进程：wait 子进程，读回自己的数据槽并校验未被子进程改动 */
        __asm__ volatile ("int $0x80" :: "a"(SYS_PUTS), "b"(s_parent) : "memory");
        status = -1;
        __asm__ volatile ("int $0x80" : "=a"(wpid) : "a"(SYS_WAIT), "b"(-1), "c"(&status) : "memory");
        /* 退出码编码：status==42 且父标记完好 -> 0(PASS)，否则 1(FAIL) */
        if (status == 42 && *(volatile uint32_t *)USER_DATA_VADDR == 0xC0DE0001u)
            status = 0;
        else
            status = 1;
        __asm__ volatile ("int $0x80" :: "a"(SYS_EXIT), "b"(status) : "memory");
        for (;;) { }
    }
}

/* 启动用户态：设置 TSS 内核栈，映射到低地址，iret 进 Ring3 */
void userland_start(void)
{
    (void)user_program_end;
    printk("[OK] Entering Ring 3 user mode...\n");
    /* 用户栈放在 0x90000（identity map 覆盖低 16MB，0x90000 在范围内） */
    jump_to_user((uint32_t)(uintptr_t)user_program, 0x90000);
}
