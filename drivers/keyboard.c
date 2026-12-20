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

#include <keyboard.h>
#include <idt.h>
#include <pic.h>
#include <io.h>
#include <printk.h>
#include <types.h>

/* 键盘扫描码集 1：按下为 0x00-0x7F，松开为 0x80-0xFF */
static const char scancode_ascii[128] = {
    0,   0,  '1', '2', '3', '4', '5', '6',
   '7', '8', '9', '0', '-', '=', '\b','\t',
   'q', 'w', 'e', 'r', 't', 'y', 'u', 'i',
   'o', 'p', '[', ']', '\n', 0,  'a', 's',
   'd', 'f', 'g', 'h', 'j', 'k', 'l', ';',
   '\'', 0,  '`', 0,  '\\','z', 'x', 'c',
   'v', 'b', 'n', 'm', ',', '.', '/', 0,
   '*', 0,  ' ', 0,  0,  0,  0,  0,
   0,   0,  0,  0,  0,  0,  0,  0,
   0,   0,  0,  0,  0,  0,  0,  0,
   0,   0,  0,  0,  0,  0,  0,  0,
   0,   0,  0,  0,  0,  0,  0,  0,
   0,   0,  0,  0,  0,  0,  0,  0,
   0,   0,  0,  0,  0,  0,  0,  0
};

/* 输入环形缓冲：IRQ1 写、主循环读。单生产者单消费者，无需锁。
 * 供交互式 Shell（kernel/shell.c）消费；非 Shell 构建下只回显不使用。 */
#define KB_BUF_SIZE 128
static volatile char kb_buf[KB_BUF_SIZE];
static volatile uint32_t kb_head = 0;
static volatile uint32_t kb_tail = 0;

static void keyboard_handler(registers_t *regs)
{
    (void)regs;
    uint8_t scancode = inb(KEYBOARD_DATA_PORT);

    /* 只处理按键按下（最高位为 0）且为可打印/功能字符 */
    if (!(scancode & 0x80)) {
        char c = scancode_ascii[scancode & 0x7F];
        if (c) {
            uint32_t next = (kb_head + 1u) % KB_BUF_SIZE;
            if (next != kb_tail) {         /* 满则丢弃，不覆盖未读数据 */
                kb_buf[kb_head] = c;
                kb_head = next;
            }
            printk("%c", c);              /* 保留原有回显 */
        }
    }
}

int keyboard_getc(char *out)
{
    if (!out || kb_tail == kb_head) return 0;
    *out = kb_buf[kb_tail];
    kb_tail = (kb_tail + 1u) % KB_BUF_SIZE;
    return 1;
}

void keyboard_init(void)
{
    irq_register_handler(1, keyboard_handler);
    pic_unmask_irq(1);        /* PIC 重映射后 IRQ1 默认被屏蔽，必须显式使能 */
}
