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

/* Aster Kernel - ATA PIO 模式驱动（LBA28 读扇区）
 * 完全从零实现，轮询方式（不依赖 IRQ14），依据 OSDev Wiki <ATA_PIO_Mode>。
 * 端口/位定义见 drivers/ata.h。仅用于 QEMU/真机 IDE 硬盘读取。 */
#include <ata.h>
#include <io.h>
#include <printk.h>

/* Primary bus 端口 */
#define ATA_DATA       0x1F0u
#define ATA_SECCOUNT   0x1F2u
#define ATA_LBA_LO     0x1F3u
#define ATA_LBA_MID    0x1F4u
#define ATA_LBA_HI     0x1F5u
#define ATA_DRIVE      0x1F6u
#define ATA_STATUS     0x1F7u
#define ATA_COMMAND    0x1F7u
#define ATA_ALTSTATUS  0x3F6u
#define ATA_DEVCTRL    0x3F6u

/* 状态位 */
#define ATA_SR_ERR  0x01u
#define ATA_SR_DRQ  0x08u
#define ATA_SR_DF   0x20u
#define ATA_SR_RDY  0x40u
#define ATA_SR_BSY  0x80u

/* 命令 */
#define ATA_CMD_IDENTIFY   0xECu
#define ATA_CMD_READ_PIO   0x20u   /* READ SECTORS, LBA28 */

static int ata_present = 0;

/* 400ns 延迟：选盘后读 Alternate Status 15 次（OSDev 推荐），只用最后一次 */
static uint8_t ata_poll_delay(void)
{
    uint8_t s = 0;
    for (int i = 0; i < 15; i++) s = inb(ATA_ALTSTATUS);
    return s;
}

/* 等待 BSY 清除，然后等 DRQ 置位（或 ERR/DF）。0=就绪，负=错误 */
static int ata_wait_drq(void)
{
    uint8_t s;
    uint32_t guard = 0;

    /* BSY 必须在读其它位前清除（BSY=1 时其它位无意义） */
    do {
        s = inb(ATA_STATUS);
        if (++guard > 50000000u) return -1;
    } while (s & ATA_SR_BSY);

    /* 等 DRQ；ERR/DF 立即返回错误 */
    guard = 0;
    while (!(s & ATA_SR_DRQ)) {
        if (s & (ATA_SR_ERR | ATA_SR_DF)) return -2;
        s = inb(ATA_STATUS);
        if (++guard > 50000000u) return -3;
    }
    return 0;
}

int ata_init(void)
{
    uint8_t s;

    /* Device Control: 清 nIEN/SRST/HOB，正常模式（OSDev：boot 时清一次） */
    outb(ATA_DEVCTRL, 0x00);
    io_wait();

    /* 选择 master，LBA 模式关（IDENTIFY 前 Drive/Head=0xA0 或 0xE0） */
    outb(ATA_DRIVE, 0xE0);
    uint8_t st = ata_poll_delay();

    /* 无盘检测：状态全 0 说明没有设备 */
    if (st == 0) {
        ata_present = 0;
        return 0;
    }

    /* 发 IDENTIFY：SecCount/LBA 各寄存器写 0，命令 0xEC */
    outb(ATA_SECCOUNT, 0);
    outb(ATA_LBA_LO, 0);
    outb(ATA_LBA_MID, 0);
    outb(ATA_LBA_HI, 0);
    outb(ATA_COMMAND, ATA_CMD_IDENTIFY);

    s = inb(ATA_STATUS);
    if (s == 0) { ata_present = 0; return 0; }

    /* 等 BSY 清 */
    uint32_t guard = 0;
    while (s & ATA_SR_BSY) {
        s = inb(ATA_STATUS);
        if (++guard > 50000000u) { ata_present = 0; return 0; }
    }

    /* ATAPI 检测：LBAmid 或 LBAhi 非 0 表示是 ATAPI 设备，不是 ATA 硬盘 */
    if (inb(ATA_LBA_MID) != 0 || inb(ATA_LBA_HI) != 0) {
        ata_present = 0;
        return 0;
    }

    /* 等 DRQ；ERR 时视为无 ATA 硬盘 */
    if (ata_wait_drq() < 0) { ata_present = 0; return 0; }

    /* 读 256 个 word 的 IDENTIFY 数据，丢弃（只用于确认是 ATA 硬盘） */
    for (int i = 0; i < 256; i++) (void)inw(ATA_DATA);

    ata_present = 1;
    return 1;
}

int ata_read_sectors(uint32_t lba, uint8_t count, void *buf)
{
    if (!ata_present) return -10;
    if (count == 0 || !buf) return -11;
    /* LBA28 上限 28 位 */
    if (lba > 0x0FFFFFFFu) return -12;

    /* Drive/Head: 0xE0 = bit7|bit6(LBA)|bit5, drive=master, LBA[27:24] */
    outb(ATA_DRIVE, 0xE0u | ((lba >> 24) & 0x0Fu));
    (void)ata_poll_delay();   /* 选盘后 400ns 延迟 */

    outb(ATA_SECCOUNT, count);
    outb(ATA_LBA_LO,  (uint8_t)(lba & 0xFFu));
    outb(ATA_LBA_MID, (uint8_t)((lba >> 8) & 0xFFu));
    outb(ATA_LBA_HI,  (uint8_t)((lba >> 16) & 0xFFu));
    outb(ATA_COMMAND, ATA_CMD_READ_PIO);

    uint16_t *dst = (uint16_t *)buf;
    for (uint8_t sec = 0; sec < count; sec++) {
        if (ata_wait_drq() < 0) return -20 - (int)sec;
        /* 每扇区 256 个 16-bit word */
        for (int i = 0; i < 256; i++) dst[i] = inw(ATA_DATA);
        dst += 256;
    }
    return 0;
}

int ata_is_present(void) { return ata_present; }
