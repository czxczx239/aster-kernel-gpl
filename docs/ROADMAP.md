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

# 开发路线图

## v0.1.0 — 基础内核（当前）

- [x] Multiboot v1 引导
- [x] GDT 平坦段模型
- [x] IDT + PIC 重映射 + 异常/IRQ 分发
- [x] PIT 100Hz 定时器
- [x] VGA 文本输出 + 光标
- [x] 串口调试输出
- [x] PS/2 键盘输入
- [x] 自研 printk

## v0.2.0 — 内存管理（v0.2.0 已完成主体，2026-12-14）

- [x] 解析 Multiboot 内存映射，建立物理页帧分配器（bitmap，128MB 上限）
- [x] 启用分页（4KB 页，identity map 低 16MB；尚未映射内核到高位）
- [x] 真正的 kfree：fixed-block size-class 分配器（8 级 16~2048B + 空闲链表 + 块头 magic 校验 + double-free 检测），`kmalloc_selftest()` 实测 PASS（2026-12-15）
- [x] 内核高位映射（higher half）—— v0.7.0 完成：`linker_high.ld` 链接到 0xC0000000，`V2P/P2V` 转换 + PDE[768] 高半映射，实测高半下存储 + ELF exec 通过

## v0.3.0 — 进程与调度

- [x] TSS 加载（`ltr`），Ring3→Ring0 中断栈切换（SS0/ESP0）
- [x] 用户态（Ring 3）与系统调用（int 0x80, DPL=3 门）：4 个调用 write/puts/getpid/exit，实测用户程序在 Ring3 运行并成功陷入内核
- [x] **用户/内核地址空间隔离**（2026-12-15）：链接脚本 `.user` 独占页；分页默认 Supervisor，仅用户代码页+用户栈区设 User。实测用户态访问内核页 0x109000 触发 #PF（CR2=0x109000, ERR=0x5），证明隔离生效
- [x] **系统调用参数校验**（2026-12-15）：`is_user_range()` 校验用户指针落在 `.user` 页/用户栈区；SYS_PUTS/SYS_WRITE 越界返回 `-EFAULT`（对齐 Linux `write(2)` 语义，EFAULT=14）。实测传内核地址 0x109000 被拒、返回 -EFAULT、不 panic
- [x] **多任务轮转调度器 v0.3.3（2026-12-15）**：协作式 round-robin，3 个 Ring0 内核任务各有独立 4KB 栈；`switch_to` 按 OSDev <Context_Switching> 保存/恢复 ESP + callee-saved 寄存器 + EFLAGS（同 Linux 0.01 switch_to 思路）。QEMU 实测 A/B/C 交替、无 panic。-Ring3 构建开关可切回单用户态演示
- [x] **抢占式调度 v0.4.0（2026-12-15）**：定时器 IRQ0 在 EOI 后调用 `sched_on_timer_irq()`，每 30 tick（0.3s）强制切换；切换点在 ISR 栈内，`switch_to` 保存 ESP，切回时 ret 回 irq_dispatch 走完 iret。QEMU 实测单时间片连跑 ~76 tick 后被抢占、三任务交替、无 panic。`-Coop` 开关可切回协作式；`-Ring3` 切回用户态演示
- [x] **优先级调度 v0.6.0（2026-12-16）**：参考 Linux 2.6.18 O(1) 调度器实现 —— 反向优先级约定（数值越小越高，`include/linux/sched.h:487-490`）、按优先级缩放时间片（`kernel/sched.c:172-180` SCALE_PRIO 同构）、active/expired 双集轮换防饿死（`kernel/sched.c:3348-3362`）、交互性加成（`__normal_prio` 语义，`wait_avg` 近似 `sleep_avg`）。抢占语义与 Linux 2.6.18 一致：时间片到期才调度（`update_process_times` 的 `dequeue_task(active)` + `set_tsk_need_resched`），高优先级任务仅在**唤醒/创建**时抢占（`try_to_wake_up` / `wake_up_new_task` 的 `TASK_PREEMPTS_CURR`），不是每 tick 都按优先级重选。**QEMU 实测：A(prio 0, slice 80) / B(prio 4, slice 10) / C(prio 6, slice 5) 在 1200 tick 内 CPU 份额 85% / 10% / 5%，与时间片比例 84.2% / 10.5% / 5.3% 吻合，三个任务均非零（无饿死），自动判定输出 `PASS`**
- [x] **每进程独立地址空间 v0.4.1（2026-12-15）**：每个任务独立页目录（共享内核低16MB identity map + 私有页映射到统一虚拟地址 0x1000000 的不同物理页），切换时写 CR3；依据 OSDev/Paging + 用户提供的《每进程页表实现资料.md》。QEMU 实测三任务各读到自己的 A0000001/2/3、MISMATCH=0、无 panic。修过一个真 bug：私有页虚拟地址初用 0x400000（pd[1]，共享 identity map）导致互相覆盖，改为 0x1000000（pd[4]）后隔离生效
- [x] Higher-half 内核（3:1 划分，内核映射到高 1GB）—— v0.7.0 完成，见上方条目
- [x] **真正的用户态进程 v0.5.0（2026-12-15）**：2 个 Ring3 用户进程纳入抢占式调度器，各有独立页目录(CR3) + 独立用户栈物理页（映射到同一虚拟地址 0x1010000），user_program 在 Ring3 执行并经 int 0x80 调系统调用；SYS_EXIT 标记 DEAD 后让出调度。**实测：同一 VA 0x1010100 在两个进程读到不同值 0xc0de0001/0xc0de0002，物理页 0x13c000/0x13e000 不同 -> 真隔离**，无 panic。修两个真 bug：① 任务页目录 PDE 缺 PAGE_USER（x86 要求 PDE+PTE 两级都置 User 才允许用户态访问）；② 用户栈顶离页边界仅 4B，trampoline 写 [ESP+4] 参数槽会写穿到未映射页 -> #PF
- [x] **页目录槽位容量修复（2026-12-16，v0.6.0 期间）**：`MAX_TASK_DIRS` 原为 4，任务数增至 5 后第 5 个被静默钳制到最后一个槽位，**直接覆盖了第 4 个任务的页目录与私有页表**，导致两个用户进程读到同一物理页（隔离验证 FAIL）。改为 8 并在耗尽时返回 0（失败）而非覆盖，QEMU 实测恢复 `ISOLATED OK`（U1=0xc0de0001 / U2=0xc0de0002，栈物理页 0x14a000 vs 0x14c000 不同）
- [x] **printk 宽度修饰符支持（2026-12-16）**：原 `printk` 只认 `%s %d %i %u %x %X %c %%`，遇 `%-4s` 会走进 default 分支**不消耗参数**，导致整行参数错位。已支持 `-` 左对齐与十进制字段宽度（`%s %d %i %u %x %X %c` 全部生效）
- [x] **真正的 ELF exec v0.7.0（2026-12-17）**：解析 ELF32、`PT_LOAD` 段加载到 0x08048000、建独立用户页目录后 `iret` 进 Ring3；`tools/make_image.py` 把 USER.ELF 写入 FAT12 镜像。实测输出 `Hello from an ELF loaded off disk!`。完整 fork 于 v0.8.0 实现（见下方）

## v0.4.0 — 设备与文件系统

- [x] **ATA/IDE 块设备驱动 v0.7.0（2026-12-17）**：`drivers/ata.c` PIO 模式 LBA28 读扇区，QEMU 挂 IDE 硬盘实测识别 primary master
- [x] **简易文件系统 v0.7.0**：`fs/fat12.c` 实现 FAT12 BPB 解析、根目录 8.3 名查找、FAT 簇链读取；实测读 HELLO.TXT 内容与簇链校验 PASS（只读，未实现写入）
- [ ] 交互式 Shell

## v0.7.0 — 存储 / ELF / Higher-half（2026-12-17）

- [x] ATA PIO LBA28 块设备驱动（`drivers/ata.c`）
- [x] FAT12 只读文件系统（`fs/fat12.c`，BPB + 根目录 + 簇链）
- [x] FAT12 镜像生成工具（`tools/make_image.py`，支持 `--add` 写入文件）
- [x] ELF32 加载器与 exec 演示（`fs/elf32.c`，`PT_LOAD` → 0x08048000 → Ring3）
- [x] Higher-half 内核（`linker_high.ld` + `boot/boot_high.S` + `V2P/P2V` + PDE[768] 映射）
- [x] 修复 `build-llvm.ps1` Python 探测（跳过 WindowsApps 商店存根导致 exit=9009，改用实测 `--version` 有效的解释器 + `@ImgArgs` splatting）

## v0.8.0 — 进程管理 fork / wait / exit（2026-12-19）

- [x] **fork()**：参考 Linux 0.11 `copy_process()` / 2.6.18 `do_fork()`，子进程复制父的私有页 + 用户栈页内容、建独立页目录；内核栈预置伪造 iret 帧（取自父 `int 0x80` 中断帧），`user.S:fork_child_enter` 设用户段 + `eax=0` 后 `iret` 回 fork 返回点 —— 子返回 0、父返回子 pid
- [x] **exit() / waitpid()**：`SYS_EXIT` 置 `TASK_ZOMBIE` + 记录退出码 + 唤醒阻塞父进程（Linux 0.11 `do_exit`/`tell_father`）；`SYS_WAIT` 回收 ZOMBIE 子进程（`release()`）带回 status，无子进程返回 -1(ECHILD)
- [x] **地址空间隔离实证**：父 fork 前写 `USER_DATA_VADDR=0xC0DE0001`，子改为 `0xBABE0002` 并 `exit(42)`；父 `wait` 得 status=42 且读回自己仍是 `0xC0DE0001` -> 副本隔离 PASS（父 exit(0) 为证）
- [x] **修复通用寄存器遗漏**：`make_fork_stack()` 初版把 ebp/ebx/esi/edi 置 0，子进程 `ebp=0` 导致局部数组地址 `0xffffffb4` -> `-EFAULT`；改为从父中断帧复制后修复
- [x] **修复高半用户代码页权限（隐藏 bug）**：`paging_init()` 用 `V2P()` 转物理地址比较用户代码页，否则高半构建下 `&_user_start=0xC0109000` 与 0..16MB `phys` 永不匹配、PTE 缺 USER 位 -> Ring3 取指 `#PF(ERR=0x5)`。修复后 `-HighHalf -Fork` 完整通过
- [x] **验收**：默认构建（ISOLATED OK + 优先级份额 85/10/5 PASS）、`-Storage -Exec`、`-HighHalf -Fork`、`-Coop`、MIT 与 GPL 双版 fork 演示全部 QEMU 实测通过

## v0.9.0 — 交互式内核 Shell（2026-12-19）

- [x] **交互式 Shell**：`kernel/shell.c` + `-Shell` 开关，从 PS/2 键盘读一行命令，经 `printk` 输出到 VGA + 串口。命令集 `help/ver/mem/time/ps/echo/cls/about`，全部走内核现有接口（pmm/kmalloc/pit/sched），不依赖 libc（本地字符串比较/数字格式化）。QEMU 实测 `help` → 命令列表、`ps` → `[SCHED] priority stats` 全链路通过（`tools/verify_shell.py`）
- [x] **修复键盘 IRQ1 未使能**：`keyboard_init()` 原只注册 handler，PIC 重映射后 IRQ1 默认屏蔽从未解除——键盘输入实际从不触发。补 `pic_unmask_irq(1)` 后按键真正进入环形缓冲。顺带在 aster-os 发现并修复同一 bug
- [x] **回归**：默认构建 `ISOLATED OK` + 优先级 PASS、`-Fork` 演示 `child fork=0 exit42` + `status=42` 全部通过（`tools/regress_check.py`），键盘改动未破坏原有功能
- [x] **Linux 参考版本扩展**：`D:\linux` 下新增 2.6.32.71 与 3.4 源码；查证两者 fork 语义与 0.11/2.6.18 一脉相承（`copy_process()` + `wake_up_new_task()`，见 `kernel/fork.c`），本项目 v0.8.0 fork 设计依据仍成立

## v1.0.0 — 完整体验

- [ ] 图形模式（VBE）与窗口管理
- [ ] 图形化安装程序
- [ ] 基础用户程序

> 说明：路线图为规划目标，未标注完成日期。每个版本以「编译通过 + QEMU 实测可运行」为完成标准。
