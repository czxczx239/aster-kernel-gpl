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

#include <types.h>
#include <string.h>
#include <multiboot.h>
#include <printk.h>
#include <vga.h>
#include <serial.h>
#include <gdt.h>
#include <idt.h>
#include <pic.h>
#include <pit.h>
#include <keyboard.h>
#include <memory.h>
#include <userland.h>
#include <sched.h>
#include <ata.h>
#include <fat12.h>
#include <elf32.h>
#include <shell.h>

extern void userland_start(void);
extern void jump_to_user(uint32_t code, uint32_t stack);
extern uint32_t _stack_top;


/* 存储栈测试：ATA PIO + FAT12 读文件，验证通过串口打印内容。
 * 定义 ASTER_STORAGE_TEST 时，在进调度前跑一次存储自检（不替代调度演示）。
 * 由 build-llvm.ps1 -Storage 开关打开。 */
#ifdef ASTER_STORAGE_TEST
static void storage_selftest(void)
{
    printk("\n[STORAGE] === ATA + FAT12 test ===\n");
    if (!ata_init()) {
        printk("[STORAGE] FAIL: no ATA hard disk detected\n");
        return;
    }
    printk("[STORAGE] ATA primary master detected\n");
    int fr = fat12_init();
    if (fr != 0) {
        printk("[STORAGE] FAIL: FAT12 mount failed (err=%d)\n", fr);
        return;
    }
    fat12_dump_info();

    fat12_file_t f;
    if (fat12_find("HELLO   TXT", &f) != 0) {
        printk("[STORAGE] FAIL: HELLO.TXT not found\n");
        return;
    }
    printk("[STORAGE] found HELLO.TXT size=%d cluster=%d\n", f.size, f.first_cluster);

    char buf[256];
    int n = fat12_read(&f, buf, sizeof(buf) - 1);
    if (n < 0) {
        printk("[STORAGE] FAIL: read error %d\n", n);
        return;
    }
    buf[n] = '\0';
    printk("[STORAGE] read %d bytes:\n", n);
    serial_write("[STORAGE] ----\n");
    serial_write(buf);
    serial_write("\n[STORAGE] ----\n");
    /* 内容校验：必须以 "Hello from FAT12" 开头 */
    if (n > 16 && memcmp(buf, "Hello from FAT12", 16) == 0)
        printk("[STORAGE] PASS: ATA PIO + FAT12 chain read verified\n");
    else
        printk("[STORAGE] FAIL: content mismatch\n");
}
#endif

/* 默认运行多任务轮转演示（v0.3.3）。定义 ASTER_RING3_DEMO 可切回
 * 单用户程序 Ring3 + int 0x80 演示（v0.3.0-0.3.2），两者已在 QEMU 分别实测。 */
#ifdef ASTER_RING3_DEMO
#define RUN_DEMO_RING3
#else
#define RUN_DEMO_SCHED
#endif

/* ELF exec 演示：从 FAT12 读 USER.ELF，加载到 0x08048000，建独立用户
 * 地址空间，iret 进 Ring3 执行。前瞻性地验证"真正的 ELF 加载"。
 * 定义 ASTER_ELF_TEST 时启用，需在 -Storage 构建的镜像里放 USER.ELF。 */
#ifdef ASTER_ELF_TEST
static void elf_exec_test(void)
{
    printk("\n[EXEC] === ELF32 exec test ===\n");

    /* exec 自包含：自己初始化 ATA + FAT12（不依赖 storage_selftest） */
    if (!ata_init()) { printk("[EXEC] FAIL: no ATA disk\n"); return; }
    if (fat12_init() != 0) { printk("[EXEC] FAIL: FAT12 mount failed\n"); return; }

    fat12_file_t f;
    if (fat12_find("USER    ELF", &f) != 0) {
        printk("[EXEC] FAIL: USER.ELF not found on disk\n");
        return;
    }
    printk("[EXEC] USER.ELF size=%d cluster=%d\n", f.size, f.first_cluster);

    /* ELF 映像缓冲（栈上），8KB 足够演示程序 */
    uint8_t image[8192];
    int n = fat12_read(&f, image, sizeof(image));
    if (n <= 0) { printk("[EXEC] FAIL: read ELF error %d\n", n); return; }
    printk("[EXEC] read %d bytes into image\n", n);

    if (!elf32_validate(image, (uint32_t)n)) {
        printk("[EXEC] FAIL: not a valid ELF32\n");
        return;
    }

    /* 分配 ELF 代码物理页 + 用户栈物理页 */
    void *elf_page = pmm_alloc_page();
    void *ustack   = pmm_alloc_page();
    if (!elf_page || !ustack) { printk("[EXEC] FAIL: out of memory\n"); return; }

    /* TSS + int 0x80 门：用户态系统调用与 Ring3 中断栈切换必需 */
    userland_init();

    /* 建一个只映射 ELF 段 + 用户栈的用户页目录，并切换过去 */
    uint32_t pd = paging_create_elf_task_dir(elf_page, ustack);
    if (!pd) { printk("[EXEC] FAIL: cannot create address space\n"); return; }
    tss_set_kernel_stack((uint32_t)(uintptr_t)&_stack_top);
    __asm__ volatile ("sti");
    paging_switch_dir(pd);

    /* 把 ELF 段加载进当前地址空间（此时 CR3 已映射 0x08048000） */
    uint32_t entry = elf32_load(image, (uint32_t)n);
    if (!entry) { printk("[EXEC] FAIL: ELF load failed\n"); return; }

    /* iret 进 Ring3 执行 ELF：用户栈顶留 8B 边距（伪返回地址+参数槽） */
    uint32_t ustack_top = USER_STACK_VADDR + USER_STACK_SIZE - 8;
    printk("[EXEC] jumping to entry %x (Ring3), stack %x\n", entry, ustack_top);
    jump_to_user(entry, ustack_top);
    /* 不返回 */
}
#endif   /* ASTER_ELF_TEST */

/* 定时器 IRQ0 处理器：每秒更新一次屏幕右上角时钟 */
static void timer_handler(registers_t *regs)
{
    (void)regs;
    static uint32_t last_sec = 0;
    uint32_t sec = pit_get_ticks();
    if (sec - last_sec >= 100) {
        last_sec = sec;
        /* 在屏幕首行右上角写入运行秒数 */
        volatile uint16_t *fb = VGA_ADDRESS;
        uint32_t mins = sec / 60;
        uint32_t s = sec % 60;
        uint16_t attr = ((uint16_t)(VGA_LIGHT_GREEN) << 8) | 0x30;
        fb[72] = attr | '0' + (mins / 10 % 10);
        fb[73] = attr | '0' + (mins % 10);
        fb[74] = attr | ':';
        fb[75] = attr | '0' + (s / 10 % 10);
        fb[76] = attr | '0' + (s % 10);
    }
}

/* 内核主入口：由 boot.S 的 _start 调用
 * magic 应为 MULTIBOOT_BOOTLOADER_MAGIC，mbi 为引导信息结构指针 */
void kmain(uint32_t magic, multiboot_info_t *mbi)
{
    serial_init();

    if (magic != MULTIBOOT_BOOTLOADER_MAGIC) {
        /* VGA 尚未初始化，仅通过串口报错 */
        serial_write("Aster: Invalid multiboot magic!\n");
        for (;;) { __asm__ volatile ("hlt"); }
    }

    vga_init();

    printk_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
    printk("\n");
    printk("  ___    ____  _____ ____ ____  \n");
    printk(" / _ \\  / ___|| ____/ ___/ ___| \n");
    printk("| | | | \\___ \\|  _|| |   \\___ \\ \n");
    printk("| |_| |  ___) | |__| |___ ___) |\n");
    printk(" \\___/  |____/|_____\\____|____/  \n");
    printk_set_color(VGA_LIGHT_GRAY, VGA_BLACK);

    printk("\nAster Kernel v0.9.0 - built from scratch\n");
    printk("Cross-compiled with i686-elf toolchain\n\n");

    /* 1. 全局描述符表 */
    gdt_init();
    printk("[OK] GDT initialized (4GiB flat segments)\n");

    /* 2. 中断描述符表 + PIC 重映射 */
    idt_init();
    printk("[OK] IDT initialized (256 entries)\n");
    printk("[OK] PIC remapped to INT 0x20-0x2F\n");

    /* 3. 显示 Multiboot 提供的内存信息 */
    if (mbi->flags & MULTIBOOT_INFO_MEMORY) {
        printk("[MEM] Lower: %d KB, Upper: %d KB\n",
               mbi->mem_lower, mbi->mem_upper);
    }

    /* 4. 内存管理：物理页帧 + 分页 + 内核堆 */
    pmm_init(mbi);
    printk("[OK] PMM ready: %d free pages (%d KB)\n",
           pmm_free_page_count(), pmm_free_page_count() * 4);
    paging_init();
    void *test = kmalloc(64);
    if (test) {
        printk("[OK] Heap ready: kmalloc(64) = %x, used %d B\n",
               (uint32_t)(uintptr_t)test, kmalloc_used());
        kfree(test);
        printk("[OK] kfree() returned block to pool (used %d B)\n",
               kmalloc_used());
    } else {
        printk("[WARN] Heap allocation failed\n");
    }
    kmalloc_selftest();

    /* 5. PIT 定时器 100Hz (IRQ0) */
    pit_init(100);
    irq_register_handler(0, timer_handler);
    printk("[OK] PIT timer @ 100Hz (IRQ0)\n");

    /* 6. 键盘 (IRQ1) */
    keyboard_init();
    printk("[OK] Keyboard driver ready (IRQ1)\n");

#ifdef ASTER_STORAGE_TEST
    /* 6b. 存储栈自检（ATA PIO + FAT12） */
    storage_selftest();
#endif

#ifdef ASTER_ELF_TEST
    /* 6c. ELF exec 演示：依赖存储栈已初始化，进 Ring3 执行后不返回 */
    elf_exec_test();
    /* 若 ELF 执行失败返回（不该发生），停机 */
    for (;;) { __asm__ volatile ("hlt"); }
#endif

#ifdef ASTER_SHELL
    /* 7s. 交互式内核 Shell（-Shell）：独占主循环，从键盘读命令。
     * 键盘 IRQ1 已在 keyboard_init 中显式 unmask，PIT 提供 uptime。 */
    __asm__ volatile ("sti");   /* 开中断：键盘 IRQ1 才能把按键送入缓冲 */
    shell_run();                /* 不返回 */
#else
#ifdef RUN_DEMO_RING3
    /* 7a. 用户态 + 系统调用（Ring3 测试程序） */
    userland_init();
    __asm__ volatile ("sti");   /* 开中断后再进 Ring3，系统调用才能工作 */

    userland_start();           /* 进入 Ring3，测试程序结束后返回点之后不可达 */
#else
    /* 7b. 多任务调度器：2 个 Ring0 内核任务 + 2 个 Ring3 用户进程
     * 每个任务独立页目录(CR3) + 独立内核栈；用户进程另有独立用户栈页。 */
    userland_init();             /* TSS + int 0x80 门（用户进程需要系统调用） */
    __asm__ volatile ("sti");
#ifdef ASTER_FORK_TEST
    sched_fork_demo();           /* fork/wait/exit 演示（v0.8.0） */
#else
    sched_demo();                /* 单向切入任务栈，不返回 */
#endif
#endif
#endif   /* ASTER_SHELL */

    printk("\nSystem ready. Type to echo. Time shown top-right.\n\n");

    /* 主循环：开中断后等待事件 */
    __asm__ volatile ("sti");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
