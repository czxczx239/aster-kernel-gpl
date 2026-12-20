# Aster Kernel (GPL Edition)
# Copyright (C) 2026 Aster Kernel contributors
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; version 2 of the License.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, see <https://www.gnu.org/licenses/>.

# Aster Kernel 架构设计

## 设计目标

Aster 是一个 32 位 x86 单核（monolithic）教学内核。设计原则是**最小可用、层次清晰、全部自研**：从 BIOS/GRUB 交棒开始，到能显示字符、响应中断、处理按键，形成一条完整可验证的链路。

## 启动流程

```
BIOS → GRUB (Multiboot v1)
        │  校验 magic 0x1BADB002
        │  将内核 ELF 载入 1MB 处，进入 32 位保护模式（无分页）
        ▼
     _start (boot/boot.S)
        │  设置内核栈（_stack_top，16KB）
        │  EAX=magic, EBX=multiboot_info*
        ▼
     kmain (kernel/kernel.c)
        ├─ serial_init()   初始化 COM1 调试口
        ├─ 校验 magic == 0x2BADB002
        ├─ vga_init()      清屏、开启光标
        ├─ gdt_init()      加载 GDT，刷新段寄存器
        ├─ idt_init()      装载 IDT，PIC 重映射
        ├─ pit_init(100)   100Hz 定时器
        ├─ keyboard_init() 注册 IRQ1 处理
        └─ sti + hlt       开中断，进入事件等待循环
```

## 内存布局

内核以 1MB 为加载基址（linker.ld）：

```
0x00000000 ── 0x0009FFFF   传统内存（640KB）
0x000A0000 ── 0x000FFFFF   VGA/BIOS 保留区
0x00100000 ── _start       内核映像起点
              .text        代码 + Multiboot 头
              .rodata      只读数据
              .data        已初始化数据
              .user        用户态测试程序（4KB 对齐，独占一页）
              .bss         未初始化数据 + 16KB 内核栈
              _kernel_end  内核映像终点
```

段模型为平坦 4 GiB（GDT 区分代码/数据段）。分页已启用：低 16MB identity map（虚拟=物理），4KB 页。

### 用户/内核地址隔离（v0.3.0）

分页初始化时逐页设置 U/S 位（依据 OSDev Wiki/Paging：PDE 与 PTE 的 U/S 必须同时为 1，用户态才可访问）：

| 区域 | 权限 | 说明 |
|------|------|------|
| 内核代码/数据/栈/堆/页表 | Supervisor (U/S=0) | 用户态访问触发 #PF |
| `.user` 段页（`_user_start`~`_user_end`） | User (U/S=1) | 用户程序代码 |
| 用户栈区 `0x8d000`~`0x90000`（16KB） | User (U/S=1) | 栈从 0x90000 向下增长 |

PDE 均带 USER 位（否则整目录用户态进不去），权限在 PTE 粒度精细控制。

**隔离有效性实测**（已验证通过）：
- 正常：用户程序在 Ring3 执行 `.user` 页代码，`int 0x80` 陷入内核，打印 `Hello from Ring 3`。
- 越界：定义 `USER_ISOLATION_TEST` 编译，用户态读取内核页 `0x109000` → `#PF`，`CR2=0x109000`、`ERR=0x5`（用户态读保护违规）。
- 结论：用户态确实无法访问内核内存，硬件级隔离生效。

> 注：以上是**单地址空间内的权限隔离**。真正的**每进程独立地址空间**（独立页目录 + CR3 切换）已在 v0.4.1/v0.5.0 实现，见下文「每进程地址空间」。

### 每进程地址空间（v0.4.1 / v0.5.0）

每个任务拥有独立的页目录（CR3 指向），结构如下：

| 页目录项 | 映射内容 | 权限 | 说明 |
|----------|----------|------|------|
| `pd[0..3]` | 低 16MB identity map | Supervisor（内核页）/ User（`.user` 页、用户栈页） | 4 个页表**全局共享**，保证切 CR3 后内核代码/ISR 栈仍处处有效 |
| `pd[4]` PTE[0] | 私有数据页 @ `TASK_PRIVATE_VADDR` (0x1000000) | Supervisor | 各任务不同物理页，用于验证隔离 |
| `pd[4]` PTE[16] | 用户栈页 @ `USER_STACK_VADDR` (0x1010000) | User | 各用户进程不同物理页 |

**关键硬件规则**：x86 要求 **PDE 与 PTE 的 U/S 位同时为 1** 才允许用户态访问，缺一不可。
- 共享内核 identity map 的 PDE 必须带 `PAGE_USER`，否则 `.user` 页在任务页目录里完全进不去；
- 但内核页在共享页表中的 PTE 没有 USER 位，因此仍然只有 Ring0 能访问——**内核数据不会被用户态读到**。

**切换时机**：`sched_yield()` 在 `switch_to` 之前写 CR3（`MOV to CR3` 使非 Global 的 TLB 项失效，私有页映射随即生效，依据 OSDev Wiki/Paging）。

**中断落点**：`TSS.esp0` 必须随任务切换更新为该任务自己的内核栈顶，否则 Ring3 任务被中断时 CPU 会把用户态栈帧压到错误的任务栈上。

**实测**（QEMU，两版本一致）：
- 内核任务读各自私有页 → `a0000001` / `a0000002`，MISMATCH=0；
- 两个 Ring3 用户进程在**同一虚拟地址 0x1010100** 读到**不同值** `0xc0de0001` / `0xc0de0002`；
- 两进程用户栈物理页不同（`0x13c000` / `0x13e000`）→ **真进程级地址空间隔离**；
- 无 #PF / 无 panic。

> 两个已修复的真实 bug（均由 QEMU 实测暴露）：
> 1. 任务页目录 PDE 缺 `PAGE_USER` → 用户态访问 `.user` 页必然 #PF；
> 2. 用户栈顶距页边界仅 4 字节，trampoline 写 `[ESP+4]` 参数槽会写穿到相邻未映射页 → #PF（`CR2=0x1011000`）。

### 用户态进程调度（v0.5.0）

Ring3 用户进程与 Ring0 内核任务**共用同一个抢占式调度器**，链路：

```
sched_create_user()  →  分配用户栈物理页 + 建页目录(CR3) + 预置内核栈
        │
        ▼
switch_to 切入 → user_task_trampoline()
        │  铺用户栈：[ESP]=伪返回地址, [ESP+4]=tag 参数（模拟一次 call 后的布局）
        ▼
jump_to_user() → iret 进 Ring3，执行 .user 段的 user_program()
        │
        ├─ int 0x80 → CPU 按 TSS.esp0 切到本任务内核栈 → syscall_dispatch()
        │     SYS_PUTS / SYS_WRITE / SYS_GETPID / SYS_EXIT
        │
        ▼
SYS_EXIT → 标记 TASK_DEAD → sched_yield() 让出 → 调度器切到下一个任务
```

- 用户程序只能通过 `int 0x80` 请求内核服务，不得引用任何内核全局变量；
- `is_user_range()` 扩展为接受每进程用户栈区（`0x1010000`~`0x1011000`），内核据此拒绝越界指针并返回 `-EFAULT`；
- 抢占仍由定时器 IRQ0 驱动：切走时保存 ESP 指向 ISR 栈，切回时 `ret` 回到 `irq_dispatch` 走完 `iret`。

### 抢占式调度与上下文切换（v0.4.0）

- **协作式**（v0.3.3）：任务主动调用 `sched_yield()`。
- **抢占式**（v0.4.0）：定时器 IRQ0 在发完 EOI 后调用 `sched_on_timer_irq()`，每 30 tick（100Hz 下 0.3s）强制切换一次，任务无需配合。
- 上下文切换（`arch/switch.S`）保存/恢复 ESP + callee-saved 寄存器（ebx/esi/edi/ebp）+ EFLAGS，依据 OSDev Wiki/Context Switching，与 Linux 0.01 的 `switch_to()` 同思路。
- 切换点位于 ISR 栈内：被切走的任务恢复后从同一 ESP 继续执行 `irq_dispatch`，最终由 `iret` 返回原上下文。

### 优先级调度器（v0.6.0）

设计依据为本地 Linux 2.6.18 源码（`D:/linux-2.6.18/linux-2.6.18/kernel/sched.c`），**取思想不抄代码**：本实现是单 CPU、线性扫描选任务，远非 Linux 的位图 O(1) 结构。

**优先级约定**（`include/linux/sched.h:487-490`："Priority values are inverted: lower `p->prio` value means higher priority"）—— prio 数值越小优先级越高，0 为最高，共 8 档。

**时间片缩放**（`kernel/sched.c:172-180` 的 `SCALE_PRIO` 同构）：

```
slice = max(x * (MAX_PRIO - prio) / (MAX_PRIO/2), MIN_TIMESLICE)
x = (prio < 默认档) ? DEF_SLICE*4 : DEF_SLICE      // Linux: DEF_TIMESLICE*4
```

| prio | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
|---|---|---|---|---|---|---|---|---|
| 时间片(tick) | 80 | 70 | 60 | 50 | 10 | 7 | 5 | 2 |

依据 `kernel/sched.c:163-168`："The higher a thread's priority, the bigger timeslices it gets ... but even the lowest priority thread gets MIN_TIMESLICE worth of execution time" —— 最低优先级也不饿死。

**抢占语义（与 Linux 2.6.18 一致，不是每 tick 都按优先级重选）**：

| Linux 2.6.18 位置 | 行为 | 本实现对应 |
|---|---|---|
| `kernel/sched.c:3034-3039` `update_process_times` | 时间片用尽 → `dequeue_task(p, rq->active)` + `set_tsk_need_resched(p)` + 重算 `p->prio = effective_prio(p)` | `slice_used >= slice_ticks` → 标记 `expired`（退出 active 集）→ 重新选任务 |
| `kernel/sched.c:1508` `try_to_wake_up` | 唤醒更高优先级任务 → `TASK_PREEMPTS_CURR` → `resched_task` | 任务创建时 `eff_prio(新) < eff_prio(当前)` → 立即抢占 |
| `kernel/sched.c:1666` `wake_up_new_task` | 创建更高优先级任务 → 同上 | `sched_create()` / `sched_create_user()` 中的抢占检查 |

若每个 tick 都按优先级选，同级 A/B 会退化成每 tick 互切，优先级语义（时间片长短）完全失效。

**防饿死：active/expired 双集轮换**（`kernel/sched.c:3348-3362`）—— 时间片用尽的任务移入 expired 集，只有当 active 集空了才整批换回，因此低优先级任务每轮仍能拿到自己的时间片。

**交互性加成**（`kernel/sched.c:713-724` 的 `__normal_prio` 语义）—— `wait_avg` 近似 Linux 的 `sleep_avg`：等待越久 bonus 越大 → 实际 prio 越小（优先级越高）；一直占用 CPU 的任务被降级。

**实测**（QEMU，3 个 Ring0 任务 prio 0/4/6 + 2 个 Ring3 用户进程）：

| 任务 | prio | slice | 1200 tick 内 cpu_ticks | 实测份额 | 时间片比例 |
|---|---|---|---|---|---|
| A | 0 | 80 | 1020 | 85% | 84.2% |
| B | 4 | 10 | 120 | 10% | 10.5% |
| C | 6 | 5 | 60 | 5% | 5.3% |

三者均非零（无饿死），内核自动比对实测份额与时间片比例并输出 `[RESULT] PASS`。

### 系统调用参数校验（v0.3.1）

系统调用运行在 Ring0，必须假设用户传入的指针可能指向内核区。Linux `write(2)` 手册定义：`EFAULT` = "buf is outside your accessible address space"（errno 14）。本项目对齐该语义：

- `is_user_range(addr, len)`（`kernel/memory.c`）：检查范围完全落在 `.user` 页或用户栈区，含溢出检查，不允许跨段。
- `SYS_PUTS` / `SYS_WRITE`：先验证指针起始合法才解引用；越界返回 `-EFAULT`（在 `regs->eax`），内核不读取内核区内容。
- `SYS_PUTS` 扫描字符串长度上限 4096 字节，防止恶意超长串。

**实测**（定义 `USER_EFAULT_TEST`）：用户态传内核地址 `0x109000` 给 SYS_PUTS → 串口打印 `[SYSCALL] PUTS 109000 rejected: -EFAULT`，进程正常退出，无 #PF/panic。

> 局限：这是**基于固定地址范围的粗粒度校验**（适配单进程固定布局）。多任务引入动态地址空间后，需改为按进程页表查询映射；当前仍缺完整的用户内存映射表。

## 中断子系统

```
硬件中断/CPU异常
        │
        ▼
  isr.S 存根（32 异常 + 16 IRQ）
        │  统一压入 int_no / err_code / 全部寄存器
        ▼
  isr_common_stub / irq_common_stub
        │  保存段寄存器，切换内核数据段
        ▼
  exception_dispatch()  或  irq_dispatch()
        │  异常 → 打印 Panic 并停机
        │  IRQ  → 查表调用已注册 handler → 发 EOI
```

关键点：
- CPU 对异常 8/10/11/12/13/14/17 会自动压入错误码，其余异常由存根压 0 占位，保证 `registers_t` 栈帧布局统一。
- PIC 重映射后 IRQ0–15 对应 INT 0x20–0x2F，避开了 CPU 保留的 0x00–0x1F。
- 来自从片的中断需向主、从两片 PIC 都发送 EOI。

## 模块清单

| 模块 | 文件 | 职责 |
|------|------|------|
| 引导 | boot/boot.S | Multiboot 头、栈、入口 |
| 内核核心 | kernel/kernel.c | 初始化顺序、主循环 |
| 输出 | kernel/printk.c | 格式化输出（双通道 VGA+串口） |
| 异常 | kernel/exception.c | Panic 处理 |
| 描述符 | arch/gdt.c, arch/gdt.S | GDT 与 lgdt |
| 中断 | arch/idt.c, arch/isr.S | IDT、存根、分发 |
| 中断控制器 | arch/pic.c, arch/pit.c | PIC 重映射、PIT 时钟 |
| 驱动 | drivers/*.c | VGA、串口、键盘、ATA（PIO LBA28 块设备） |
| 文件系统 | fs/fat12.c | FAT12 BPB 解析、根目录查找、簇链读取 |
| ELF 加载 | fs/elf32.c | ELF32 头校验、`PT_LOAD` 段加载、入口返回 |
| 内存管理 | kernel/memory.c | PMM 页帧分配器、分页、每进程页目录、ELF 任务页目录、higher-half 高半映射（V2P/P2V）、kmalloc/kfree、用户指针校验 |
| 调度器 | kernel/sched.c, arch/switch.S | 优先级调度（反向 prio、按优先级缩放时间片、active/expired 双集轮换、交互性加成）、任务控制块、软件上下文切换 |
| 用户态 | kernel/userland.c, arch/user.S | TSS、Ring3 进入、`int 0x80` 系统调用分发 |
| 镜像工具 | tools/make_image.py | 生成 FAT12 裸镜像并写入测试文件 / USER.ELF |

## 局限与后续方向

以下能力尚未实现（见 ROADMAP.md）：

- 交互式 Shell
- 图形模式（VBE）与窗口管理
- 网络协议栈
- 真正的文件持久化和多文件读写（FAT12 目前只读）

已实现：分页与虚拟内存、PMM 页帧分配器、`kmalloc`/`kfree` 固定块堆、
协作式与抢占式调度、**优先级调度（Linux 2.6.18 O(1) 调度器思想，实测 CPU 份额与优先级成正比）**、
每进程独立页目录（CR3 切换）、Ring3 用户态与 `int 0x80` 系统调用、
`EFAULT` 参数校验、用户态地址空间隔离、
**ATA PIO + FAT12 只读文件系统**（实测读盘并校验簇链 PASS）、
**ELF32 exec**（从磁盘加载 `PT_LOAD` 到 `0x08048000` 并进 Ring3 执行）、
**higher-half 内核**（`-HighHalf` 可选，3:1 划分映射内核到高 1GB，实测高半下存储 + exec 通过）、
**fork/wait/exit 进程管理**（v0.8.0，`-Fork` 演示：子进程复制父的私有页 + 用户栈页并从 `int 0x80` 返回点以 `eax=0` 继续，父 `wait` 回收 ZOMBIE 子进程取退出码；实测 status=42 正确传递、子进程改数据槽不影响父 -> 地址空间隔离）。

### fork 的实现要点（v0.8.0）
参考 Linux 0.11 `kernel/fork.c copy_process()` 与 2.6.18 `kernel/fork.c do_fork()`：
- **复制地址空间**：分配新私有页 + 用户栈页，`memcpy` 复制父页内容（当前 CR3 仍是父目录），再用 `paging_create_task_dir()` 建独立页目录映射新物理页。
- **恢复点**：子进程内核栈预置一份伪造的 iret 帧（`eip/cs/eflags/esp/ss` 取自父的 `int 0x80` 中断帧），`switch_to` 切入后 `ret` 到 `user.S:fork_child_enter`，设用户段 + `eax=0` 后 `iret` 回用户态 fork 返回点——即 `fork()` 在子进程返回 0、父进程返回子 pid。
- **通用寄存器**：`make_fork_stack()` 把父中断帧的 `ebp/ebx/esi/edi` 放进 switch_to 恢复帧。曾因把这些置 0 导致子进程 `ebp=0`、局部数组地址 `0xffffffb4` -> `-EFAULT`；补齐后修复。
- **ZOMBIE/wait**：`SYS_EXIT` 置 `TASK_ZOMBIE` 并记录退出码、唤醒阻塞父进程（Linux 0.11 `do_exit`/`tell_father`）；`SYS_WAIT` 扫描并回收 ZOMBIE 子进程（`release()`），带回 status。无子进程返回 -1（ECHILD）。
- **高半修复**：`paging_init()` 比较用户代码页时用 `V2P()` 转物理地址——高半构建下 `&_user_start` 是 `0xC0109000`，直接与 0..16MB 的 `phys` 比较永不匹配，用户代码页 PTE 缺 USER 位导致 Ring3 取指 `#PF(ERR=0x5)`。

### 交互式 Shell（v0.9.0，`-Shell`）
`kernel/shell.c` 独占主循环：从 PS/2 键盘读一行命令，经 `printk` 输出到 VGA + 串口。命令 `help/ver/mem/time/ps/echo/cls/about` 全部调用内核现有接口（pmm/kmalloc/pit/sched），字符串比较与数字格式化本地实现，不依赖 libc。

键盘路径的关键修复：`keyboard_init()` 原本只注册 IRQ1 handler，PIC 重映射后 IRQ1 默认屏蔽从未解除——键盘输入实际从不触发。补 `pic_unmask_irq(1)` 后，键盘字符进入 128 字节环形缓冲（`keyboard_getc()` 非阻塞读），Shell 主循环 `hlt` 等待中断唤醒后消费。`tools/verify_shell.py` 通过 QEMU monitor TCP 注入按键，实测 `help`/`ps` 全链路通过。
