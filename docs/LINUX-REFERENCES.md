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

# MyOS 参考 Linux 做内核：资料地图与避坑指南

> **查证日期**：2026-12-15（所有链接与版本当日联网核对）
> **适用背景**：MyOS —— x86 架构、Multiboot/GRUB 引导阶段、已有 ATA 持久化与网络、目标 Windows XP 级 GUI、在 Debian 虚拟机内编译测试。
> **标记约定**：**【事实】** = 有官方文档或权威来源支撑；**【建议】** = 基于事实的工程判断，不是官方结论。

---

## 0. 一句话结论

**【建议】Linux 是"架构设计教科书"，不是"代码复制源"。** 看它的设计决策（为什么这样分层、数据结构怎么组织、子系统边界在哪），不要复制它的实现代码和内部 API —— 后者既不稳定，也带许可义务。真正该照着敲的是 OSDev 的 Bare Bones / Meaty Skeleton + OSTEP 的概念框架。

---

## 1. 资料地图（按用途分层）

### 1.1 概念打底：OSTEP（免费，优先阅读）

| 项目 | 内容 |
|---|---|
| 名称 | *Operating Systems: Three Easy Pieces* v1.10（2023-11） |
| 地址 | https://www.cs.wisc.edu/~remzi/OSTEP |
| 重点章节 | 6（受限直接执行）、7–11（CPU 调度）、15–22（分页与交换）、26–32（锁/条件变量/并发 bug）、36–45（I/O、磁盘、RAID、文件系统） |
| 适用性 | 【事实】全书围绕**虚拟化、并发、持久化**三大块，免费 PDF 逐章开放；【建议】正好对应"窗口 GUI + ATA 持久化 + 网络"三条主线 |

### 1.2 官方权威文档（中文可用）

| 资料 | 用途 | 地址 |
|---|---|---|
| 内核文档树（简中翻译） | `process/howto`、`coding-style`、`submitting-patches`、`stable-api-nonsense`、`license-rules` | https://www.kernel.org/doc/html/latest/translations/zh_CN/ |
| 官方外部资料索引 | `Documentation/process/kernel-docs.html`，官方维护的"理解/编写内核"书籍与文档清单 | https://www.kernel.org/doc/html/latest/process/kernel-docs.html |
| 中文镜像站 | 上述文档全文中文 | https://docs.linuxkernel.org.cn/ |
| kernelnewbies / LWN Kernel Index | 新手问答社区 + 按主题索引的内核新闻 | https://kernelnewbies.org 、 https://lwn.net/Kernel/Index/ |

**【事实】** 官方 HOWTO 明确指出：内核使用 **GNU C 和 GNU 工具链**，遵循 ISO C11 但用到大量标准外扩展；内核是**自给自足的 C 环境，不依赖标准 C 库**，不支持 `long long` 大数除法和浮点运算。这是 freestanding 环境设计必须知道的边界。

### 1.3 源码解剖（看实现细节）

| 资料 | 说明 | 地址 |
|---|---|---|
| **Bootlin Elixir** | 在线源码浏览器：版本切换、符号跳转、引用统计、跨版本对比。查 `task_struct`、`ext4_file_write_iter` 这类符号最方便 | https://elixir.bootlin.com/linux/latest/source |
| **linux-insides**（0xAX） | 逐行讲启动、初始化、中断、系统调用、内存、同步、SMP、x86 基础 | https://github.com/0xAX/linux-insides |
| 中文翻译 | 上述项目的中文仓库 | https://github.com/takeshineshiro/linux-insides-zh |

**【事实】** linux-insides 从内核 3.18 时代开始写，作者正逐步更新到现代内核（v6.18+/v7.x）；**Booting 章已更新到 v7.x，其余章节仍在逐章修订中**（2026-12-15 查证仓库 README）。因此阅读非 Booting 章节时需注意，其描述的版本可能与最新内核不同。

### 1.4 经典书（⚠️ 版本偏旧，看思想不看 API）

| 书名 | 版本事实 | 备注 |
|---|---|---|
| Linux Kernel Development（Robert Love） | 3rd ed., 2010, ISBN 978-0672329463 | 基于 2.6，讲设计思想最清晰 |
| Understanding the Linux Kernel（Bovet & Cesati） | 第 3 版 | 基于 2.6，细节深 |
| Linux Device Drivers 3rd（LDD3） | 2005，**基于 2.6.10**；CC BY-SA 2.0，**免费 PDF** | https://lwn.net/Kernel/LDD3/ —— 官方声明"仅更新到 2.6.10" |
| 《奔跑吧 Linux 内核·入门篇（第2版）》笨叔/陈悦 | 2021，基于 **Linux 5.0 + ARM64**，含"动手实现小型 OS"训练 | ISBN 9787115555601 |
| 《奔跑吧 Linux 内核（第2版）卷1 基础架构》 | 2026-03 出版，Linux 5.0 + ARM64 | 进程/内存/调度更系统 |
| 《奔跑吧 Linux 内核（第2版）卷2 调试与案例分析》 | 2025-05，基于 Linux 5.0，含 **x86_64** 宕机方案、ftrace/perf | 面向 x86 时，卷2 比卷1 更对口 |

> 【事实】kernel.org 官方文档也指出这些书"上架时就往往有些过时"，但仍能找到大量有价值的信息。

### 1.5 真正动手写 x86 内核（与 MyOS 最匹配）

| 资料 | 关键事实 | 地址 |
|---|---|---|
| OSDev — Multiboot1 Bare Bones | i686-elf 交叉编译器 + GRUB + Multiboot + ELF；**GRUB(Multiboot1) 只能加载 32 位内核** | https://wiki.osdev.org/Multiboot1_Bare_Bones |
| OSDev — Meaty Skeleton | Bare Bones 的"可继续长大"版：sysroot、libk、make 构建、GRUB+ISO、QEMU | https://wiki.osdev.org/Meaty_Skeleton |
| OSDev — Beginner Mistakes | 官方踩坑清单，见第 3 节 | https://wiki.osdev.org/Beginner_Mistakes |
| OSDev 中文站 | 上述教程中文翻译 | http://wiki.foofun.cn/ |

**【事实】** 旧的 `wiki.osdev.org/Bare_Bones` 页面已被官方标注为"历史遗留、不应用于新设计"，新项目请用 **Multiboot1 Bare Bones**。

---

## 2. 针对 MyOS 现状的选读路线

【建议】MyOS 已跨过引导阶段、具备 ATA 与网络、目标是 GUI，按以下顺序阅读效率最高：

1. **OSDev Meaty Skeleton** —— 对齐"ISO 启动 → Setup → 磁盘启动"的流程，sysroot / ISO 构建直接可借鉴。
2. **linux-insides 的 Booting / Interrupts / MM / SysCall 四章** —— 对应后续要补的中断、内存管理、系统调用。
3. **OSTEP 第 6–11、15–22、26–32 章** —— CPU 虚拟化、分页、锁，概念打底。
4. **Bootlin Elixir 对照源码** —— 观察 Linux 如何组织 `arch/x86/`、调度器、VFS；只借鉴结构设计。
5. **《奔跑吧》卷2** —— x86_64 宕机分析、ftrace/perf 调试手段。

---

## 3. 会遇见什么问题（踩坑清单）

### A. 引导与构建

- **【事实】宿主 gcc 不能直接用。** OSDev 官方要求使用 `i686-elf` 交叉编译器；宿主 gcc 生成的是宿主系统的程序，不是目标内核。
- **【事实】GRUB 的 Multiboot1 只能加载 32 位内核。** 用 `x86_64-elf` 交叉编译器 + Multiboot1 会得到一个 GRUB 不认识的内核。想上 64 位要么先做 32 位内核再切长模式，要么改用 Limine/stivale 等支持 64 位的引导协议。
- **【事实】`.rodata` 段漏进链接脚本**会导致：字符串打印不出来、内核莫名变大 1MB、GRUB 报 "kernel too large"。ELF 交叉编译器段名是 `.rodata`，MinGW/Cygwin 的 COFF/PE 是 `.rdata`（OSDev Beginner Mistakes 原文）。
- **【事实】Bran's Kernel Development Tutorial 的链接脚本已知有这个 bug**（漏 `.rodata`）；其 `timer_ticks` 没声明 `volatile` 也会让 `timer_wait()` 永不返回 —— 这是 OSDev 官方列出的已知问题，不要照抄该模板。
- **【事实】不要靠猜。** OSDev 的 Posting Checklist 明确写："坚持事实，不要猜任何事"；排查时要看虚拟机日志（Bochs/QEMU）、给出模拟器名称与版本、把代码缩减到最小复现集。

### B. 编码与运行

- **【事实】freestanding 环境没有 libc。** 需自行提供 `memcpy`/`memset`/`memmove`/`abort` 等（libgcc 要求），见 OSDev Meaty Skeleton 的 libk 方案。
- **【事实】浮点和 `long long` 大数除法不可用**（内核环境），内核代码中不要出现这类运算。
- **【事实】Linux 源码大量使用 `CONFIG_*` 条件编译和宏**。单独抠一个 `.c` 文件出来大概率编译不过 —— 它依赖一堆配置、头文件和内联汇编。
- **【建议】结构体对齐和 ABI 要固定。** Linux 官方文档说结构体对齐会随编译器版本变化；内核自身应固定工具链版本和 ABI，避免漂移。

### C. 从 Linux 源码借鉴时的坑

- **【事实】启动前提完全不同。** Multiboot 交给内核的是一个"栈还没设、虚拟内存没开、硬件没初始化"的极简环境；Linux 的 `start_kernel()` 假定已经有自己的早期初始化链。照抄 Linux 初始化顺序会崩。
- **【事实】用户态接口和内核内部接口的稳定性完全不同**（见第 4 节）—— 抄 syscall 编号和行为相对安全，抄内部函数调用会随版本失效。
- **【建议】不要将 Linux 的"宏 + 条件编译"风格带进项目。** 那种复杂度是为了支持几十种架构和上千种配置，单架构 x86 内核用不上，反而会拖慢开发。

### D. 本机环境（来自项目历史记录，非本次联网查证）

- 本机 `g++`/`clang` 不在 PATH，未装 pyflakes；WSL 被安全策略拦截；C++ 编译验证走 Dev-C++ 自带 TDM-GCC 9.2.0。
- **Debian 虚拟机内编译测试时，非 src 文件（如 Makefile）可能与共享目录不同步** —— 修改 Makefile 后需在虚拟机内核对一遍再编译，否则会"改了没生效"。
- 【建议】将交叉编译器、GRUB、xorriso、QEMU 全装在 Debian 虚拟机里，不要在 Windows 宿主拼凑工具链；Windows 侧只做代码编辑。

---

## 4. 哪些地方不要直接照抄（重点）

### 4.1 许可证红线

**【事实】Linux 内核整体以 GPL-2.0 发布**（见 `COPYING` 与 `Documentation/process/license-rules.rst`）。单个源文件可以是与 GPL-2.0 兼容的其他许可（GPL-1.0+、GPL-2.0+、LGPL-2.0/2.1 系列），也有双许可（如 `GPL-2.0 OR MIT`、`GPL-2.0 OR BSD-3-Clause`）文件。

**【事实】系统调用接口有明确例外**：内核 UAPI 头使用 `GPL-2.0 WITH Linux-syscall-note`，官方说明"syscall 接口是清晰边界，不把 GPL 要求扩展到任何使用它通信的软件"。

**【建议】据此划出安全线：**
- ✅ 抄**设计思想**：调度器分层、VFS 抽象、伙伴系统、RCU 思路、链表/红黑树的实现技巧 —— 思想不受版权保护。
- ✅ 参考**syscall 接口语义**：open/read/write/fork 的参数和行为（这是稳定边界）。
- ⚠️ **不要整段复制 Linux 源文件进 MyOS**。这会引入对应文件的许可义务；具体法律判断请咨询律师（官方文档也强调"文档作者不是律师"）。
- ⚠️ 即便是"双许可"文件，也要看该具体文件的 SPDX 头，不要按"Linux 是 GPL"一刀切。

### 4.2 内部 API —— 官方明确说"不稳定"

**【事实】** `Documentation/process/stable-api-nonsense.rst` 明确解释：Linux **既没有稳定的内核内部 API，也没有二进制内核接口**。原文要点：

- 结构体对齐随 C 编译器版本变化；
- 不同 `CONFIG_*` 选项会让同一结构体成员不同、函数可能根本不实现、内存对齐方式不同；
- 函数名会改、结构体会增删成员、参数会变；
- **USB 驱动接口在整个生命周期中至少重写过三次**；
- 接口没人用就会被删除。

**【建议】因此：**
- 不要照抄 Linux 内部函数签名、结构体字段布局、`struct file_operations` / `struct task_struct` 这类内部结构的定义 —— 它们会变，且对本项目毫无必要。
- 自己定义精简的数据结构，只保留所需能力（例如一个极简 VFS 只需 `open/close/read/write/ioctl` 几个操作）。
- 稳定的是**用户空间 syscall 接口**（官方说"历史上几乎没有变化"），这部分可以放心对齐。

### 4.3 版本与架构差异

- **【事实】LDD3 基于 2.6.10（2005 年）**，书里大量驱动 API 在现代内核已改。看思路，不要敲代码。
- **【事实】《奔跑吧》入门篇和卷1 基于 Linux 5.0 + ARM64**。ARM64 的汇编、内存屏障、独占访问指令（`ldxr/stxr` 等）**不能照搬到 x86**；x86 用的是 `lock` 前缀、MFENCE/LFENCE/SFENCE。
- **【事实】linux-insides 各章更新进度不齐**，非 Booting 章可能停在旧版本 —— 对照 Elixir 选一个固定版本看，不要混版本。
- **【建议】选定一个固定内核版本**（例如 6.6 LTS 或 5.15 LTS）作为唯一参考基准，全文对照，不要今天看 2.6 的书、明天看 7.x 的源码。

### 4.4 教程陷阱

- **【事实】旧 OSDev `Bare_Bones` 页已标为历史遗留**，用 Multiboot1 Bare Bones 替代。
- **【事实】Bran's tutorial 有两个已知 bug**（链接脚本漏 `.rodata`、`timer_ticks` 非 `volatile`），见 OSDev 的 Known Bugs 页。
- **【建议】网上大量"从零写内核"教程写于 2000 年代、使用已过时的工具链和假设**。优先信 OSDev Wiki 上标注"community reviewed"的当前版本，不要随便抄来路不明的教程。

---

## 5. 可照抄 vs 不可照抄 速查表

| 类别 | 能不能抄 | 说明 |
|---|---|---|
| 设计思想、架构分层 | ✅ 放心抄 | 不受版权保护，正是参考资料的价值 |
| syscall 编号、参数、行为 | ✅ 放心抄 | 官方明确：用户空间接口稳定且有 GPL 例外 |
| 通用算法（链表、红黑树、伙伴系统） | ✅ 抄思路，自己实现 | 不要复制具体源文件 |
| 数据结构字段布局（内部） | ❌ 不要抄 | 随配置和版本变，且引入许可问题 |
| 内部函数签名 / 驱动 API | ❌ 不要抄 | 官方声明不稳定，USB 接口重写过三次 |
| 架构相关汇编（ARM64 → x86） | ❌ 不要抄 | 指令集不同 |
| 整段 Linux 源文件 | ❌ 不要抄 | GPL-2.0 许可义务 |
| 旧书/旧教程的具体代码 | ❌ 不要抄 | API 早已过时，或含已知 bug |

---

## 6. 来源清单（全部 2026-12-15 查证）

| # | 来源 | 用途 |
|---|---|---|
| 1 | https://www.kernel.org/doc/html/latest/translations/zh_CN/ | 内核官方简中文档（HOWTO、编码风格、稳定 API 说明、许可规则） |
| 2 | https://www.kernel.org/doc/html/latest/process/kernel-docs.html | 官方外部资料索引 |
| 3 | https://docs.linuxkernel.org.cn/ | 内核文档中文镜像 |
| 4 | https://www.kernel.org/doc/html/latest/translations/zh_CN/process/stable-api-nonsense.html | 内部 API 不稳定的官方依据 |
| 5 | https://docs.kernel.org/translations/zh_CN/process/license-rules.html | GPL-2.0 与 syscall 例外的官方依据 |
| 6 | https://elixir.bootlin.com/linux/latest/source | 在线源码浏览器 |
| 7 | https://github.com/0xAX/linux-insides | linux-insides 章节更新状态 |
| 8 | https://www.cs.wisc.edu/~remzi/OSTEP | OSTEP v1.10 免费教材 |
| 9 | https://lwn.net/Kernel/LDD3 | LDD3 免费 PDF 与版本声明 |
| 10 | https://wiki.osdev.org/Multiboot1_Bare_Bones | 交叉编译器、GRUB 32 位限制 |
| 11 | https://wiki.osdev.org/Meaty_Skeleton | sysroot、libk、ISO 构建 |
| 12 | https://wiki.osdev.org/Beginner_Mistakes | `.rodata` / 交叉编译器等踩坑 |
| 13 | https://wiki.osdev.org/index.php?oldid=18211 | Bran's tutorial 已知 bug |
| 14 | http://osdev.foofun.cn/index.php?title=Posting_Checklist | "坚持事实不要猜"、最小复现 |
| 15 | https://www.ptpress.com.cn/ 、https://baike.baidu.com/ | 《奔跑吧 Linux 内核》各卷版本与架构信息 |

---

## 7. Linux 2.6.18 调度器代码位置速查（2026-12-16 查证并在 v0.6.0 中实测使用）

> 本地源码：`D:/linux-2.6.18/linux-2.6.18/`。以下行号均为 **2.6.18 版本实读核对**，不是凭记忆。

| 位置 | 内容 |
|---|---|
| `include/linux/sched.h:487-490` | "Priority values are inverted: lower `p->prio` value means higher priority" —— prio 数值越小优先级越高 |
| `kernel/sched.c:64` | `NICE_TO_PRIO(nice) = MAX_RT_PRIO + nice + 20` |
| `kernel/sched.c:87-89` | `MIN_TIMESLICE = max(5*HZ/1000, 1)`、`DEF_TIMESLICE = 100*HZ/1000` |
| `kernel/sched.c:163-168` | "The higher a thread's priority, the bigger timeslices it gets ... but even the lowest priority thread gets MIN_TIMESLICE worth of execution time" |
| `kernel/sched.c:172-180` | `SCALE_PRIO(x, prio) = max(x * (MAX_PRIO - prio) / (MAX_USER_PRIO/2), MIN_TIMESLICE)`；`static_prio_timeslice()` 对优于默认优先级用 `DEF_TIMESLICE*4` |
| `kernel/sched.c:684-687` | `requeue_task()` = `list_move_tail` —— 同优先级层内 FIFO 轮转 |
| `kernel/sched.c:713-724` | `__normal_prio()`：`bonus = CURRENT_BONUS(p) - MAX_BONUS/2; prio = static_prio - bonus` —— 交互性加成 |
| `kernel/sched.c:3034-3039` | **时间片到期**：`dequeue_task(p, rq->active)` + `set_tsk_need_resched(p)` + `p->prio = effective_prio(p)`，随后移入 `rq->expired` |
| `kernel/sched.c:3348-3362` | `rq->active` / `rq->expired` 双数组轮换（active 空时交换）—— 防饿死机制 |
| `kernel/sched.c:1508` / `:1666` / `:2042` | 抢占触发点：`try_to_wake_up()` / `wake_up_new_task()` / `pull_task()` 中的 `TASK_PREEMPTS_CURR` + `resched_task` |

### 7.1 两个容易踩错的点（都已在 v0.6.0 实测中纠正）

1. **2.6.18 没有 `check_preempt_curr()`** —— 那是 2.6.23 引入 CFS 之后的函数。2.6.18 用 `set_tsk_need_resched()` 标志位传递"需要调度"，该标志只在上述三个抢占触发点和"时间片到期"处置位。
2. **不是每个 tick 都按优先级抢占。** 高优先级任务若不是"新被唤醒/新创建"的，就不会把正在运行的任务踢下去；正在跑的任务能一直跑到自己的时间片结束。若照搬成"每 tick 选最高优先级"，同级的两个任务会退化成每 tick 互切，**优先级语义（时间片长短）完全失效**——这是自研内核最容易写错的一处。

---

## 8. 新增参考版本：2.6.32.71 与 3.4（2026-12-19 查证）

`D:\linux` 下新增两份完整内核源码树：`linux-2.6.32.71`（LTS，2016-03 发布）与 `linux-3.4`（2012-05 发布）。本次逐条核对了 fork 路径，确认本项目 v0.8.0 的设计依据在这些版本中依然成立：

| 版本 | 文件与行 | 【事实】实现 |
|---|---|---|
| 2.6.32.71 | `kernel/fork.c:981` | `static struct task_struct *copy_process(...)` —— 子进程由 `copy_process()` 创建 |
| 2.6.32.71 | `kernel/fork.c:1368` | `long do_fork(...)`，`:1417` 调用 `copy_process(clone_flags, ...)` |
| 2.6.32.71 | `kernel/exit.c:1612` | `static long do_wait(struct wait_opts *wo)`，`:1706`/`:1768` 由 `sys_wait4`/`sys_waitpid` 调用 |
| 3.4 | `kernel/fork.c:1116` | `copy_process()` 签名新增 `struct pid *pid, int trace`，核心语义不变 |
| 3.4 | `kernel/fork.c:1544` | `do_fork(...)`，`:1588` 调用 `copy_process()`，`:1610` 调用 `wake_up_new_task(p)` |

**【事实】** 从 0.11 → 2.6.18 → 2.6.32 → 3.4，fork 的骨架始终是 `do_fork()` → `copy_process()` → `wake_up_new_task()`，wait 始终是 `sys_wait4()` → `do_wait()` 回收 `EXIT_ZOMBIE`。本项目 v0.8.0 的 `sched_fork/sched_exit/sched_wait` 只取这套语义（复制地址空间、子返回 0、父 wait 回收、ZOMBIE 终态），不复制其数据结构与锁机制——这个取舍在新版本面前仍然正确。

**【建议】** 2.6.32 与 3.4 已引入 cgroup、userns、RCU 等复杂机制，对自研教学内核没有直接参考价值；若要继续演进调度器，重点仍是 2.6.18 的 O(1) 语义（第 7 节），而非这些版本新增的子系统。

---

*文档生成于 2026-12-15，2026-12-16 追加第 7 节，2026-12-19 追加第 8 节。文中【事实】均附来源；【建议】为工程判断，请结合实测验证。*
