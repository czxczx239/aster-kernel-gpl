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

/* Aster Kernel - ELF32 加载器（静态可执行，抄思想不抄代码）
 * 依据 OSDev Wiki <ELF>：校验 magic/class/data/type/machine，
 * 遍历 program header，把 PT_LOAD 段复制到 p_vaddr，.bss 清零，返回 e_entry。
 * 本内核简化：只支持单个静态链接的 PT_LOAD 段映射到用户区固定地址，
 * 用户页的物理映射由 memory.c 的 paging_map_user_page() 提供。 */
#include <elf32.h>
#include <string.h>
#include <printk.h>
#include <memory.h>

#define ELF_MAGIC0 0x7F
#define ET_EXEC    2
#define EM_386     3
#define PT_LOAD    1

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int elf32_validate(const uint8_t *buf, uint32_t size)
{
    if (!buf || size < 52) return 0;
    if (buf[0] != ELF_MAGIC0 || buf[1] != 'E' || buf[2] != 'L' || buf[3] != 'F') return 0;
    if (buf[4] != 1) return 0;                 /* ELFCLASS32 */
    if (buf[5] != 1) return 0;                 /* ELFDATA2LSB */
    if (rd16(buf + 16) != ET_EXEC) return 0;   /* 只加载可执行文件 */
    if (rd16(buf + 18) != EM_386) return 0;    /* i386 */
    return 1;
}

uint32_t elf32_load(const uint8_t *buf, uint32_t size)
{
    if (!elf32_validate(buf, size)) {
        printk("[ELF] invalid header\n");
        return 0;
    }

    uint32_t phoff     = rd32(buf + 28);
    uint16_t phentsize = rd16(buf + 42);
    uint16_t phnum     = rd16(buf + 44);
    uint32_t entry     = rd32(buf + 24);

    if (phentsize < 32 || phnum == 0 || phoff + (uint32_t)phentsize * phnum > size) {
        printk("[ELF] bad program header table\n");
        return 0;
    }

    for (uint16_t i = 0; i < phnum; i++) {
        const uint8_t *ph = buf + phoff + (uint32_t)i * phentsize;
        uint32_t p_type   = rd32(ph + 0);
        uint32_t p_offset = rd32(ph + 4);
        uint32_t p_vaddr  = rd32(ph + 8);
        uint32_t p_filesz = rd32(ph + 16);
        uint32_t p_memsz  = rd32(ph + 20);

        if (p_type != PT_LOAD) continue;
        if (p_offset + p_filesz > size) {
            printk("[ELF] segment %d out of file bounds\n", i);
            return 0;
        }
        /* 段必须落在用户加载区（由调用方保证已映射该虚拟页） */
        if (!is_elf_load_range(p_vaddr, p_memsz)) {
            printk("[ELF] segment %d vaddr %x len %d outside user load area\n",
                   i, p_vaddr, p_memsz);
            return 0;
        }

        /* 从文件复制 p_filesz 字节到目标虚拟地址 */
        memcpy((void *)(uintptr_t)p_vaddr, buf + p_offset, p_filesz);
        /* .bss：p_memsz > p_filesz 的部分清零 */
        if (p_memsz > p_filesz)
            memset((void *)(uintptr_t)(p_vaddr + p_filesz), 0, p_memsz - p_filesz);

        printk("[ELF] LOAD seg%d: vaddr=%x filesz=%d memsz=%d\n",
               i, p_vaddr, p_filesz, p_memsz);
    }

    if (!is_elf_load_range(entry, 1)) {
        printk("[ELF] entry %x outside user load area\n", entry);
        return 0;
    }
    printk("[ELF] loaded, entry=%x\n", entry);
    return entry;
}
