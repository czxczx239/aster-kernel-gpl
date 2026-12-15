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

> 注：这是**单地址空间内的权限隔离**——内核与用户程序共用一套 identity map，靠 U/S 位分区。真正的**每进程独立地址空间**（独立页目录 + CR3 切换）尚未实现，属于多任务调度的前提，见 ROADMAP。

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
| 驱动 | drivers/*.c | VGA、串口、键盘 |

## 局限与后续方向

当前版本刻意保持精简，以下能力尚未实现（见 ROADMAP.md）：

- 分页与虚拟内存
- 动态内存分配（kmalloc）
- 进程/线程调度
- 系统调用与用户态
- 文件系统与块设备
