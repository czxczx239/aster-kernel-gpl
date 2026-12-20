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

# Aster Kernel

**简体中文** | [English](README.en.md)

一个**完全从零编写**的 32 位 x86 操作系统内核，用于教学与操作系统开发实践。不复用任何现有内核代码，所有引导、内存、中断、驱动代码均为本项目原创实现。

```
  ___    ____  _____ ____ ____
 / _ \  / ___|| ____/ ___/ ___|
| | | | \___ \|  _|| |   \___ \
| |_| |  ___) | |__| |___ ___) |
 \___/  |____/|_____\____|____/
```

## 特性

- **Multiboot v1** 引导协议，可被 GRUB / QEMU `-kernel` 直接加载
- **GDT** 平坦内存模型（4 GiB 代码段/数据段，含用户态描述符）
- **IDT** 256 项中断门 + 8259 PIC 重映射（IRQ → INT 0x20–0x2F）
- **异常处理**：CPU 异常 0–31 捕获与 Kernel Panic 信息输出
- **PIT 定时器**：100 Hz 系统时钟，屏幕右上角实时计时
- **VGA 文本模式**驱动（80×25、光标控制、滚动、彩色输出）
- **串口 COM1** 调试输出（可通过 QEMU `-serial stdio` 捕获日志）
- **PS/2 键盘**驱动（IRQ1，扫描码集 1）
- **自研 `printk`**：`%s %d %i %u %x %X %c %%` 格式化（支持 `-` 左对齐与字段宽度修饰符），完全不依赖 libc
- **内存管理**：物理页帧分配器（PMM）+ 32 位分页 + `kmalloc`/`kfree` 固定块堆
- **用户/内核隔离**：`.user` 段与用户栈设为 User 权限，内核页保持 Supervisor，硬件级 #PF 保护
- **Ring3 用户态 + 系统调用**：`int 0x80` 门（DPL=3），`SYS_PUTS`/`SYS_WRITE`/`SYS_GETPID`/`SYS_EXIT`/`SYS_FORK`/`SYS_WAIT`，越界指针返回 `-EFAULT`（对齐 Linux errno 14）
- **优先级调度器**：参考 Linux 2.6.18 O(1) 调度器实现（反向优先级约定、按优先级缩放时间片、active/expired 双集轮换、交互性加成防饿死），实测 CPU 份额与优先级成正比
- **每进程地址空间**：独立页目录 + CR3 切换，两个 Ring3 用户进程在同一虚拟地址读到不同值（实测隔离）
- **存储栈**：ATA PIO（LBA28）块设备驱动 + FAT12 文件系统，读取磁盘上的 `HELLO.TXT` 并校验簇链（实测 PASS）
- **ELF 加载 / exec**：解析 ELF32、加载 `PT_LOAD` 段到 `0x08048000`，建立独立用户地址空间后 `iret` 进 Ring3 执行磁盘上的程序（实测输出 `Hello from an ELF loaded off disk!`）
- **Higher-half 内核（可选）**：`-HighHalf` 开关将内核链接到 `0xC0000000`，通过 `V2P/P2V` 转换与 PDE[768] 高半映射实现（实测在 high-half 下存储 + ELF exec 仍通过）
- **fork / wait / exit 进程管理（v0.8.0）**：参考 Linux 0.11 `copy_process`/`do_exit`/`sys_waitpid`——子进程复制父的私有页 + 用户栈页，从 `int 0x80` 返回点以 `eax=0` 继续；父 `wait` 回收 ZOMBIE 子进程取退出码。`-Fork` 演示实测：子 `exit(42)` → 父 `wait` 得 status=42，子进程改数据槽不影响父（地址空间隔离 PASS），high-half 下同样通过
- **交互式内核 Shell（v0.9.0）**：`-Shell` 开关启用，PS/2 键盘输入命令、VGA + 串口输出，命令集 `help/ver/mem/time/ps/echo/cls/about`，可直接查询内存、uptime 与调度器统计。QEMU 实测 `help`/`ps` 命令全链路通过（`tools/verify_shell.py`）

## 快速开始

### 环境要求

| 组件 | 说明 |
|------|------|
| 交叉编译器 | `i686-elf-gcc`（Makefile 默认路径）**或** LLVM/clang（本机已验证可用） |
| 汇编器 | `i686-elf-as` 或 clang 集成汇编器 |
| 模拟器 | QEMU（已验证 11.1.0）或任意 Multiboot 引导器 |

### 编译

**方式一：LLVM 工具链（无需下载，本机已验证）**

本机装有 LLVM（含 clang + lld）时，直接运行 PowerShell 脚本：

```powershell
powershell -ExecutionPolicy Bypass -File build-llvm.ps1
```

生成 `build-llvm/aster-kernel.elf`。参数加 `-Run` 可构建后直接启动 QEMU。其余开关：

| 开关 | 作用 |
|------|------|
| `-Run` | 构建后启动 QEMU |
| `-Storage` | 生成 FAT12 镜像并挂载为 IDE 硬盘，运行 ATA+FAT12 自检 |
| `-Exec` | 含 `-Storage`，把 `USER.ELF` 放进镜像并演示从磁盘加载 ELF 到 Ring3 执行 |
| `-HighHalf` | 用 `linker_high.ld` 链接到 `0xC0000000` 的 higher-half 内核 |
| `-Ring3` / `-Coop` | 切回单用户态 / 协作式调度演示 |
| `-Fork` | fork/wait/exit 进程管理演示（子进程复制地址空间、`exit(42)`、父 `wait` 回收并校验隔离） |
| `-HighHalf -Fork` | 高半内核下的 fork 演示（同时验证高半用户代码页权限修复） |
| `-Shell` | 交互式内核 Shell（键盘输入命令，独占主循环，与调度演示互斥） |

存储/ELF 演示示例：

```powershell
powershell -ExecutionPolicy Bypass -File build-llvm.ps1 -Storage -Exec -Run
powershell -ExecutionPolicy Bypass -File build-llvm.ps1 -HighHalf -Exec -Run
```

**方式二：i686-elf-gcc（标准交叉工具链）**

下载 lordmilko/i686-elf-tools 7.1.0 的 Win32 包，解压到 `C:/toolchains/i686-elf-tools/`，然后：

```bash
make
```

如位置不同用 `TOOLCHAIN` 覆盖：`make TOOLCHAIN=D:/path/i686-elf-tools/bin`。生成 `aster-kernel.bin`（ELF32 i386）。

### 运行

```bash
make run
```

等效命令：

```bash
qemu-system-i386 -kernel aster-kernel.bin -serial stdio -no-reboot
```

启动后屏幕显示 Aster 徽标与初始化日志，右上角为运行计时，按键会在屏幕上回显。

## 项目结构

```
aster-kernel/
├── boot/boot.S          Multiboot 头 + 引导栈 + 调用 kmain
├── kernel/              kmain、printk、异常处理
├── arch/                GDT、IDT、ISR 存根、PIC、PIT（x86 相关）
├── drivers/             VGA、串口、键盘、ATA（PIO LBA28）
├── fs/                  FAT12 文件系统、ELF32 加载器
├── tools/               镜像生成器、ELF 演示程序、GPL 同步脚本
├── include/             公共头文件与类型定义
├── docs/                架构、构建、参考资料文档
├── linker.ld            链接脚本（1MB 加载地址）
├── linker_high.ld       higher-half 链接脚本（0xC0000000）
└── Makefile             构建系统
```

## 文档

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — 内核架构与启动流程
- [docs/BUILD.md](docs/BUILD.md) — 详细构建与运行指南
- [docs/REFERENCES.md](docs/REFERENCES.md) — 技术规范来源与精确数值（重要数值均标注出处）
- [docs/LINUX-REFERENCES.md](docs/LINUX-REFERENCES.md) — 参考 Linux 做内核的资料地图与避坑指南（2026-12-15 查证，抄思想不抄代码）
- [docs/ROADMAP.md](docs/ROADMAP.md) — 开发路线图

## 许可证

MIT License，详见 [LICENSE](LICENSE)。

## 致谢

技术实现参考 OSDev Wiki 的公开规范文档（见 `docs/REFERENCES.md`）。本项目为独立实现，不复制任何现有内核的源代码。
