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

#include <idt.h>
#include <printk.h>
#include <vga.h>

/* CPU 异常名称表，依据 Intel SDM 与 OSDev Wiki Exceptions */
static const char *exception_messages[32] = {
    "Division By Zero",
    "Debug",
    "Non Maskable Interrupt",
    "Breakpoint",
    "Into Overflow",
    "Out Of Bounds",
    "Invalid Opcode",
    "Device Not Available",
    "Double Fault",
    "Coprocessor Segment Overrun",
    "Invalid TSS",
    "Segment Not Present",
    "Stack-Segment Fault",
    "General Protection Fault",
    "Page Fault",
    "Reserved",
    "Floating Point Exception",
    "Alignment Check",
    "Machine Check",
    "SIMD Floating Point Exception",
    "Virtualization Exception",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved",
    "Reserved"
};

/* 由 isr.S 的 isr_common_stub 调用 */
void exception_dispatch(registers_t *regs)
{
    printk_set_color(VGA_WHITE, VGA_RED);
    printk("\n[KERNEL PANIC] Exception %d (0x%x): %s\n",
           regs->int_no, regs->int_no,
           regs->int_no < 32 ? exception_messages[regs->int_no] : "Unknown");
    printk("  EIP=0x%x  CS=0x%x  EFLAGS=0x%x  ERR=0x%x\n",
           regs->eip, regs->cs, regs->eflags, regs->err_code);
    if (regs->int_no == 14) {
        uint32_t cr2;
        __asm__ volatile ("mov %%cr2, %0" : "=r"(cr2));
        printk("  #PF fault address (CR2)=0x%x\n", cr2);
    }
    printk_set_color(VGA_LIGHT_GRAY, VGA_BLACK);

    /* 内核异常不可恢复，停机 */
    __asm__ volatile ("cli");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
