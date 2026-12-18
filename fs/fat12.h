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

#ifndef ASTER_FAT12_H
#define ASTER_FAT12_H

#include <types.h>

/* Aster Kernel - FAT12 只读文件系统
 * 依据 OSDev Wiki <FAT> Programming Guide：
 *   BPB 偏移：bytes/sector=11, sectors/cluster=13, reserved=14,
 *             numFATs=16, rootEntries=17, totalSectors16=19, sectorsPerFAT=22
 *   根目录项 32 字节：name=0..10, attr=11, firstClusterHi=20..21,
 *                     firstClusterLo=26..27, fileSize=28..31
 *   FAT12 项：offset = cluster + cluster/2; 偶取 value&0xFFF, 奇取 value>>4
 *   簇->LBA：dataStart + (cluster-2)*sectorsPerCluster
 *   >=0xFF8 结束链；0xFF7 坏簇 */

typedef struct {
    uint8_t  name[12];        /* 8.3 名，已转为主名.扩展名，NUL 结尾 */
    uint32_t size;            /* 文件字节数 */
    uint16_t first_cluster;
} fat12_file_t;

/* 挂载 LBA0 上的 FAT12 卷（读 BPB）。返回 0=成功，负=失败 */
int fat12_init(void);

/* 在根目录按 8.3 名查找文件（如 "HELLO   TXT"，11 字节，空格填充）。
 * 返回 0=找到，负=未找到/错误 */
int fat12_find(const char *name11, fat12_file_t *out);

/* 读整个文件到 buf（调用方保证 >= size 字节）。返回实际字节数，负=错误 */
int fat12_read(const fat12_file_t *file, void *buf, uint32_t max);

/* 打印卷信息（BPB 解析结果），用于验证 */
void fat12_dump_info(void);

#endif
