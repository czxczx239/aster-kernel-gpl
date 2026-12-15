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

#include <pic.h>
#include <io.h>

/* 8259 PIC 端口与命令字（来源：OSDev Wiki 8259 PIC） */
#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1
#define PIC_EOI    0x20

#define ICW1_INIT  0x10
#define ICW1_ICW4  0x01
#define ICW4_8086  0x01

#define PIC1_OFFSET 0x20    /* IRQ0-7  -> INT 0x20-0x27 */
#define PIC2_OFFSET 0x28    /* IRQ8-15 -> INT 0x28-0x2F */

/* 把 PIC 从 BIOS 默认的 0x08/0x70 重映射到 0x20/0x28，
 * 避开 CPU 保留的 0x00-0x1F 异常向量 */
void pic_remap(void)
{
    outb(PIC1_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();
    outb(PIC2_CMD, ICW1_INIT | ICW1_ICW4);
    io_wait();

    outb(PIC1_DATA, PIC1_OFFSET);   /* ICW2: 主片向量偏移 */
    io_wait();
    outb(PIC2_DATA, PIC2_OFFSET);   /* ICW2: 从片向量偏移 */
    io_wait();

    outb(PIC1_DATA, 0x04);          /* ICW3: 从片接在主片 IRQ2 */
    io_wait();
    outb(PIC2_DATA, 0x02);          /* ICW3: 从片级联标识 = IRQ2 */
    io_wait();

    outb(PIC1_DATA, ICW4_8086);     /* ICW4: 8086 模式 */
    io_wait();
    outb(PIC2_DATA, ICW4_8086);
    io_wait();

    outb(PIC1_DATA, 0x00);          /* 取消全部屏蔽 */
    outb(PIC2_DATA, 0x00);
}

/* 中断结束：来自从片的 IRQ 需先给从片再给主片发 EOI */
void pic_send_eoi(uint8_t irq)
{
    if (irq >= 8) {
        outb(PIC2_CMD, PIC_EOI);
    }
    outb(PIC1_CMD, PIC_EOI);
}

void pic_mask_irq(uint8_t irq)
{
    uint16_t port;
    uint8_t value;
    if (irq < 8) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq -= 8;
    }
    value = inb(port) | (1 << irq);
    outb(port, value);
}

void pic_unmask_irq(uint8_t irq)
{
    uint16_t port;
    uint8_t value;
    if (irq < 8) {
        port = PIC1_DATA;
    } else {
        port = PIC2_DATA;
        irq -= 8;
    }
    value = inb(port) & ~((uint8_t)(1 << irq));
    outb(port, value);
}
