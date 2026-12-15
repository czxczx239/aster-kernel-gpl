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

#include <gdt.h>

/* GDT 条目（8 字节），位布局依据 OSDev Wiki Global Descriptor Table:
 *   limit 20 位 | base 32 位 | access 字节 | granularity 字节
 * access: 0x9A = P(1) DPL(00) S(1) E(1 代码) RW(1) = 内核代码段
 *         0x92 = P(1) DPL(00) S(1) E(0 数据) RW(1) = 内核数据段
 * granularity: 0xCF = Granularity(4K) + 32bit + limit 高 4 位(0xF)
 * 因此 limit=0xFFFFF 且 4K 粒度 = 覆盖完整 4GiB 空间 */
typedef struct {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t  base_middle;
    uint8_t  access;
    uint8_t  granularity;
    uint8_t  base_high;
} __attribute__((packed)) gdt_entry_t;

typedef struct {
    uint16_t limit;         /* 表大小 - 1 */
    uint32_t base;          /* GDT 线性地址 */
} __attribute__((packed)) gdt_ptr_t;

/* 16 字节对齐：防止编译器用 movaps(SSE) 优化结构体拷贝时因未对齐触发 #GP */
static gdt_entry_t gdt[6] __attribute__((aligned(16)));   /* 6 项：含 TSS */

/* TSS 结构在 userland.c 定义；这里只取其地址填入 GDT */
extern void *aster_tss_ptr;
static gdt_ptr_t   gdtp __attribute__((aligned(16)));

static void gdt_set_gate(int num, uint32_t base, uint32_t limit, uint8_t access, uint8_t gran)
{
    gdt[num].limit_low   = (uint16_t)(limit & 0xFFFF);
    gdt[num].base_low    = (uint16_t)(base & 0xFFFF);
    gdt[num].base_middle = (uint8_t)((base >> 16) & 0xFF);
    gdt[num].access      = access;
    gdt[num].granularity = (uint8_t)((gran | ((limit >> 16) & 0x0F)) & 0xFF);
    gdt[num].base_high   = (uint8_t)((base >> 24) & 0xFF);
}

void gdt_init(void)
{
    gdtp.limit = (uint16_t)(sizeof(gdt) - 1);
    gdtp.base  = (uint32_t)&gdt;

    /* 条目 0 必须为 null */
    gdt_set_gate(0, 0, 0, 0, 0);
    /* 内核代码段：4GiB, 4K 粒度, 32 位 */
    gdt_set_gate(1, 0, 0xFFFFFFFF, 0x9A, 0xCF);
    /* 内核数据段 */
    gdt_set_gate(2, 0, 0xFFFFFFFF, 0x92, 0xCF);
    /* 用户代码段：DPL=3 -> 0xFA */
    gdt_set_gate(3, 0, 0xFFFFFFFF, 0xFA, 0xCF);
    /* 用户数据段：DPL=3 -> 0xF2 */
    gdt_set_gate(4, 0, 0xFFFFFFFF, 0xF2, 0xCF);
    /* TSS 描述符：base=TSS 地址, limit=104(0x68), access=0x89(P|EXEC|ACCESSED), gran=0x40(32bit) */
    gdt_set_gate(5, (uint32_t)(uintptr_t)aster_tss_ptr, 0x68, 0x89, 0x40);

    gdt_flush((uint32_t)&gdtp);
}
