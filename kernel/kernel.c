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

extern void userland_start(void);

/* 默认运行多任务轮转演示（v0.3.3）。定义 ASTER_RING3_DEMO 可切回
 * 单用户程序 Ring3 + int 0x80 演示（v0.3.0-0.3.2），两者已在 QEMU 分别实测。 */
#ifdef ASTER_RING3_DEMO
#define RUN_DEMO_RING3
#else
#define RUN_DEMO_SCHED
#endif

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

    printk("\nAster Kernel v0.1.0 - built from scratch\n");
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
    sched_demo();                /* 单向切入任务栈，不返回 */
#endif

    printk("\nSystem ready. Type to echo. Time shown top-right.\n\n");

    /* 主循环：开中断后等待事件 */
    __asm__ volatile ("sti");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
