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

#ifndef ASTER_ATA_H
#define ASTER_ATA_H

#include <types.h>

/* Aster Kernel - ATA PIO 模式驱动（LBA28 读扇区）
 * 依据 OSDev Wiki <ATA_PIO_Mode>：
 *   Primary bus I/O base 0x1F0..0x1F7, control 0x3F6
 *   Data=+0, SecCount=+2, LBAlo=+3, LBAmid=+4, LBAhi=+5,
 *   Drive/Head=+6, Status=+7(读)/Command=+7(写)
 *   LBA28: Drive/Head = 0xE0 | (drive<<4) | ((lba>>24)&0x0F)
 *   READ SECTORS 命令 = 0x20；状态位 BSY=0x80 DRQ=0x08 ERR=0x01 DF=0x20
 *   每扇区 256 个 16-bit word = 512 字节 */

/* 检测并初始化 Primary master。返回 1=检测到 ATA 硬盘，0=无盘/是 ATAPI */
int  ata_init(void);

/* LBA28 读 count 个扇区（count<=255）到 buf。返回 0=成功，负=失败 */
int  ata_read_sectors(uint32_t lba, uint8_t count, void *buf);

/* 是否已检测到 ATA 硬盘 */
int  ata_is_present(void);

#endif
