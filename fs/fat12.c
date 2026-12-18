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

/* Aster Kernel - FAT12 只读文件系统（从零实现）
 * 依据 OSDev Wiki <FAT> Programming Guide (FAT12/FAT16)。
 * 只按 LBA0 起的一个 FAT12 卷处理（QEMU 挂 raw 镜像，无分区表）。 */
#include <fat12.h>
#include <ata.h>
#include <printk.h>
#include <string.h>

/* BPB 字段（小端） */
static uint16_t g_bytes_per_sector;
static uint8_t  g_sectors_per_cluster;
static uint16_t g_reserved_sectors;
static uint8_t  g_num_fats;
static uint16_t g_root_entries;
static uint16_t g_sectors_per_fat;
static uint32_t g_fat_lba;          /* 第一个 FAT 起始 LBA = reserved */
static uint32_t g_root_dir_lba;     /* 根目录起始 LBA = reserved + numFATs*sectorsPerFAT */
static uint32_t g_data_lba;         /* 数据区起始 LBA = root_dir_lba + rootDirSectors */
static int      g_mounted = 0;

/* 512 字节扇区缓冲（栈上 512B 可接受），FAT 表缓冲按需要读取 */
static uint8_t sector_buf[512];
static uint8_t fat_buf[512];        /* 假设 sectorsPerFAT<=1 的测试卷；越界时按需扩展见下 */
static uint32_t fat_buf_lba = 0xFFFFFFFFu;

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int fat12_init(void)
{
    if (!ata_is_present()) return -1;
    if (ata_read_sectors(0, 1, sector_buf) != 0) return -2;

    g_bytes_per_sector  = rd16(sector_buf + 11);
    g_sectors_per_cluster = sector_buf[13];
    g_reserved_sectors  = rd16(sector_buf + 14);
    g_num_fats          = sector_buf[16];
    g_root_entries      = rd16(sector_buf + 17);
    g_sectors_per_fat   = rd16(sector_buf + 22);

    if (g_bytes_per_sector != 512) return -3;   /* 本驱动只支持 512B 扇区 */
    if (!g_sectors_per_cluster || !g_sectors_per_fat || !g_root_entries) return -4;

    /* FAT12 判定：簇数 < 4085 */
    uint16_t total16 = rd16(sector_buf + 19);
    uint32_t total_sectors = total16 ? total16 : rd32(sector_buf + 32);
    uint32_t root_dir_sectors = ((uint32_t)g_root_entries * 32 + g_bytes_per_sector - 1)
                                / g_bytes_per_sector;
    uint32_t data_sectors = total_sectors -
        (g_reserved_sectors + (uint32_t)g_num_fats * g_sectors_per_fat + root_dir_sectors);
    uint32_t total_clusters = data_sectors / g_sectors_per_cluster;
    if (total_clusters >= 4085) return -5;      /* 不是 FAT12 */

    g_fat_lba          = g_reserved_sectors;
    g_root_dir_lba     = g_reserved_sectors + (uint32_t)g_num_fats * g_sectors_per_fat;
    g_data_lba         = g_root_dir_lba + root_dir_sectors;
    fat_buf_lba        = 0xFFFFFFFFu;           /* 使 FAT 缓冲失效 */
    g_mounted = 1;
    return 0;
}

/* 读取 FAT 表第 fat_lba 扇区到 fat_buf（带 LBA 缓存） */
static int fat_load_sector(uint32_t fat_lba)
{
    if (fat_buf_lba == fat_lba) return 0;
    if (ata_read_sectors(fat_lba, 1, fat_buf) != 0) return -1;
    fat_buf_lba = fat_lba;
    return 0;
}

/* 取簇 cluster 的下一簇。返回下一簇号，0xFF8+=链尾，负=错误 */
static int fat12_next(uint16_t cluster)
{
    uint32_t fat_offset = cluster + (cluster / 2);          /* *1.5 */
    uint32_t fat_sector = g_fat_lba + fat_offset / g_bytes_per_sector;
    uint32_t ent_offset = fat_offset % g_bytes_per_sector;

    /* 12 位项可能跨扇区边界，读两个扇区拼接 */
    uint8_t pair[2];
    if (ent_offset + 1 < g_bytes_per_sector) {
        if (fat_load_sector(fat_sector) != 0) return -1;
        pair[0] = fat_buf[ent_offset];
        pair[1] = fat_buf[ent_offset + 1];
    } else {
        if (fat_load_sector(fat_sector) != 0) return -1;
        pair[0] = fat_buf[ent_offset];
        if (fat_load_sector(fat_sector + 1) != 0) return -1;
        pair[1] = fat_buf[0];
    }
    uint16_t value = (uint16_t)(pair[0] | ((uint16_t)pair[1] << 8));
    uint16_t next = (cluster & 1) ? (value >> 4) : (value & 0x0FFFu);
    return (int)next;
}

/* 把目录项 11 字节名转成 "主名.扩展名"（去尾部空格） */
static void fmt_name(const uint8_t *raw, uint8_t *out)
{
    int i, n = 0;
    for (i = 0; i < 8 && raw[i] != ' '; i++) out[n++] = (char)raw[i];
    if (raw[8] != ' ') {
        out[n++] = '.';
        for (i = 8; i < 11 && raw[i] != ' '; i++) out[n++] = (char)raw[i];
    }
    out[n] = '\0';
}

int fat12_find(const char *name11, fat12_file_t *out)
{
    if (!g_mounted || !name11 || !out) return -1;

    uint32_t entries_per_sector = g_bytes_per_sector / 32;
    uint32_t total_entries = g_root_entries;
    uint32_t done = 0;

    while (done < total_entries) {
        uint32_t lba = g_root_dir_lba + done / entries_per_sector;
        if (ata_read_sectors(lba, 1, sector_buf) != 0) return -2;

        uint32_t in_sec = done % entries_per_sector;
        for (uint32_t j = in_sec; j < entries_per_sector && done < total_entries; j++, done++) {
            const uint8_t *e = sector_buf + j * 32;
            if (e[0] == 0x00) return -3;        /* 目录结束 */
            if (e[0] == 0xE5) continue;         /* 已删除 */
            if (e[11] & 0x08) continue;         /* 卷标 */
            if (memcmp((const char *)e, name11, 11) == 0) {
                fmt_name(e, out->name);
                out->size = rd32(e + 28);
                /* FAT12: first cluster = low16 (high16 通常 0) */
                out->first_cluster = rd16(e + 26);
                return 0;
            }
        }
    }
    return -4;   /* 未找到 */
}

int fat12_read(const fat12_file_t *file, void *buf, uint32_t max)
{
    if (!g_mounted || !file || !buf) return -1;
    uint32_t want = file->size < max ? file->size : max;
    uint8_t *dst = (uint8_t *)buf;
    uint32_t written = 0;
    uint16_t cluster = file->first_cluster;
    uint32_t guard = 0;

    while (written < want && cluster >= 2 && cluster < 0xFF8u) {
        uint32_t lba = g_data_lba + (uint32_t)(cluster - 2) * g_sectors_per_cluster;
        uint32_t chunk = g_sectors_per_cluster * g_bytes_per_sector;
        if (chunk > want - written) chunk = want - written;

        /* 每簇按扇区读（簇可能多扇区） */
        uint32_t sec = 0;
        uint32_t remain = chunk;
        while (remain > 0) {
            if (ata_read_sectors(lba + sec, 1, sector_buf) != 0) return -2;
            uint32_t c = remain < g_bytes_per_sector ? remain : g_bytes_per_sector;
            memcpy(dst + written, sector_buf, c);
            written += c;
            remain -= c;
            sec++;
        }

        int next = fat12_next(cluster);
        if (next < 0) return -3;
        cluster = (uint16_t)next;
        if (++guard > 100000u) return -4;   /* 防环形 FAT */
    }
    return (int)written;
}

void fat12_dump_info(void)
{
    if (!g_mounted) { printk("[FAT12] not mounted\n"); return; }
    printk("[FAT12] mounted: bps=%d spc=%d reserved=%d fats=%d rootentries=%d spfat=%d\n",
           g_bytes_per_sector, g_sectors_per_cluster, g_reserved_sectors,
           g_num_fats, g_root_entries, g_sectors_per_fat);
    printk("[FAT12] fat_lba=%d root_lba=%d data_lba=%d\n",
           g_fat_lba, g_root_dir_lba, g_data_lba);
}
