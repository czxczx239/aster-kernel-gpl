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
#include <pic.h>
#include <sched.h>   /* 抢占式调度钩子 */

/* IDT 门描述符 8 字节，位布局依据 OSDev Wiki Interrupt Descriptor Table:
 *   offset(低16) | selector(16) | reserved(8) | type_attr(8) | offset(高16)
 * type_attr = 0x8E = P(1) DPL(00) 0 GateType(1110=32位中断门) */
typedef struct {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  reserved;
    uint8_t  type_attr;
    uint16_t offset_high;
} __attribute__((packed)) idt_gate_t;

typedef struct {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed)) idt_ptr_t;

static idt_gate_t idt[IDT_ENTRIES];
static idt_ptr_t  idtp;

/* 汇编桥接函数（定义在 isr.S） */
extern void isr0(void);  extern void isr1(void);  extern void isr2(void);
extern void isr3(void);  extern void isr4(void);  extern void isr5(void);
extern void isr6(void);  extern void isr7(void);  extern void isr8(void);
extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void);
extern void isr15(void); extern void isr16(void); extern void isr17(void);
extern void isr18(void); extern void isr19(void); extern void isr20(void);
extern void isr21(void); extern void isr22(void); extern void isr23(void);
extern void isr24(void); extern void isr25(void); extern void isr26(void);
extern void isr27(void); extern void isr28(void); extern void isr29(void);
extern void isr30(void); extern void isr31(void);

extern void irq0(void);  extern void irq1(void);  extern void irq2(void);
extern void irq3(void);  extern void irq4(void);  extern void irq5(void);
extern void irq6(void);  extern void irq7(void);  extern void irq8(void);
extern void irq9(void);  extern void irq10(void); extern void irq11(void);
extern void irq12(void); extern void irq13(void); extern void irq14(void);
extern void irq15(void);

extern void idt_load(uint32_t);

static isr_t irq_handlers[16];

void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags)
{
    idt[num].offset_low  = (uint16_t)(base & 0xFFFF);
    idt[num].selector    = sel;
    idt[num].reserved    = 0;
    idt[num].type_attr   = flags;
    idt[num].offset_high = (uint16_t)((base >> 16) & 0xFFFF);
}

void idt_init(void)
{
    idtp.limit = (uint16_t)(sizeof(idt) - 1);
    idtp.base  = (uint32_t)&idt;

    for (int i = 0; i < IDT_ENTRIES; i++) {
        idt_set_gate((uint8_t)i, 0, 0, 0);
    }

    /* CPU 异常 0-31，全部指向内核代码段 0x08，中断门 0x8E */
    void *isrs[32] = {
        isr0,  isr1,  isr2,  isr3,  isr4,  isr5,  isr6,  isr7,
        isr8,  isr9,  isr10, isr11, isr12, isr13, isr14, isr15,
        isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23,
        isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
    };
    for (int i = 0; i < 32; i++) {
        idt_set_gate((uint8_t)i, (uint32_t)isrs[i], 0x08, 0x8E);
    }

    /* IRQ 0-15 -> IDT 0x20-0x2F */
    void *irqs[16] = {
        irq0,  irq1,  irq2,  irq3,  irq4,  irq5,  irq6,  irq7,
        irq8,  irq9,  irq10, irq11, irq12, irq13, irq14, irq15
    };
    for (int i = 0; i < 16; i++) {
        idt_set_gate((uint8_t)(IRQ0 + i), (uint32_t)irqs[i], 0x08, 0x8E);
    }

    for (int i = 0; i < 16; i++) irq_handlers[i] = 0;

    pic_remap();
    idt_load((uint32_t)&idtp);
}

void irq_register_handler(uint8_t irq, isr_t handler)
{
    if (irq < 16) irq_handlers[irq] = handler;
}

/* 由 isr.S 的 irq_common_stub 调用 */
void irq_dispatch(registers_t *regs)
{
    uint8_t irq = (uint8_t)(regs->int_no - IRQ0);
    if (irq < 16 && irq_handlers[irq]) {
        irq_handlers[irq](regs);
    }
    pic_send_eoi(irq);

    /* 抢占式调度：IRQ0 (timer) 的 EOI 已发出，在这里切到下一任务。
     * 切换点处于 ISR 栈内，switch_to 保存当前 ESP；被切回时从该 ESP 恢复，
     * ret 回到 irq_dispatch，正常返回 isr_common_stub 完成 iret。 */
    if (irq == 0) sched_on_timer_irq();
}
