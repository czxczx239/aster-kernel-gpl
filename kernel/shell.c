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

/* Aster Kernel — 交互式内核 Shell（v0.9.0）
 *
 * 从 PS/2 键盘读一行命令，解析后调用内核现有接口，结果经 printk 输出到
 * VGA 文本模式 + COM1 串口。不依赖 libc（字符串比较/数字格式化本地实现）。
 *
 * 命令集：
 *   help              列出命令
 *   ver               内核版本
 *   mem               物理内存与堆状态
 *   time              系统运行时间（基于 PIT tick）
 *   ps                调度器任务统计（调用 sched_print_stats）
 *   echo <text>       回显文本
 *   cls               清屏（VGA）
 *   about             关于本项目
 */
#include <shell.h>
#include <keyboard.h>
#include <printk.h>
#include <memory.h>
#include <sched.h>
#include <pit.h>
#include <vga.h>

#define SHELL_BUF 96

/* 本地字符串比较：include/string.h 无 strcmp，避免外链 libc 符号 */
static int sh_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return *a == *b;
}

static void sh_puts(const char *s)
{
    printk("%s\n", s);
}

static void sh_u32(char *dst, uint32_t v)
{
    char tmp[16];
    int m = 0, n = 0;
    if (v == 0) tmp[m++] = '0';
    while (v) { tmp[m++] = '0' + (v % 10u); v /= 10u; }
    while (m) dst[n++] = tmp[--m];
    dst[n] = 0;
}

/* 拼接 "key: value" 到缓冲区，避免 sprintf */
static int sh_cat(char *dst, const char *key, const char *val)
{
    int k = 0;
    while (*key) dst[k++] = *key++;
    while (*val) dst[k++] = *val++;
    dst[k] = 0;
    return k;
}

static void shell_exec(const char *cmd)
{
    char line[SHELL_BUF];
    int i = 0;
    while (cmd[i] && i < SHELL_BUF - 1) { line[i] = cmd[i]; i++; }
    line[i] = 0;

    /* 切成命令 token 与参数 */
    int sp = 0;
    while (line[sp] && line[sp] != ' ') sp++;
    char arg[SHELL_BUF];
    int n = 0;
    for (int j = sp; line[j] && n < SHELL_BUF - 1; j++) {
        if (line[j] == ' ' && n == 0) continue;
        arg[n++] = line[j];
    }
    arg[n] = 0;
    line[sp] = 0;

    if (!line[0]) return;

    if (sh_eq(line, "help")) {
        sh_puts("Commands: help ver mem time ps echo cls about");
    } else if (sh_eq(line, "ver")) {
        sh_puts("Aster Kernel v0.9.0 (32-bit x86, from scratch)");
    } else if (sh_eq(line, "mem")) {
        char out[SHELL_BUF], a[16], b[16];
        sh_u32(a, pmm_free_page_count());
        sh_u32(b, kmalloc_used());
        int k = sh_cat(out, "Free pages: ", a);
        sh_cat(out + k, "  heap used: ", b);
        sh_puts(out);
    } else if (sh_eq(line, "time")) {
        char out[SHELL_BUF], a[16];
        sh_u32(a, pit_get_ticks() / 100u);
        sh_cat(out, "Uptime: ", a);
        int k = 0; while (out[k]) k++;
        out[k++] = 's'; out[k] = 0;
        sh_puts(out);
    } else if (sh_eq(line, "ps")) {
        printk("\n");
        sched_print_stats();
    } else if (sh_eq(line, "echo")) {
        sh_puts(arg[0] ? arg : "(empty)");
    } else if (sh_eq(line, "cls")) {
        vga_init();
    } else if (sh_eq(line, "about")) {
        sh_puts("Aster Kernel - original x86 kernel, no code copied.");
    } else {
        char out[SHELL_BUF];
        int k = 0;
        const char *p = "Unknown command: ";
        while (*p) out[k++] = *p++;
        for (int j = 0; line[j] && k < SHELL_BUF - 2; j++) out[k++] = line[j];
        out[k] = 0;
        sh_puts(out);
    }
}

void shell_run(void)
{
    char input[SHELL_BUF];
    int len = 0;
    input[0] = 0;

    printk("\n=== Aster Shell v0.9.0 ===\n");
    sh_puts("Type 'help' for commands.");

    for (;;) {
        printk("aster> ");
        /* 读一行：回车提交，退格删除，可打印字符追加 */
        for (;;) {
            char c;
            /* 忙等按键：hlt 让 CPU 休眠，中断唤醒 */
            while (!keyboard_getc(&c)) {
                __asm__ volatile ("hlt");
            }
            if (c == '\n') {
                char line[SHELL_BUF];
                int n = 0;
                while (input[n] && n < SHELL_BUF - 1) { line[n] = input[n]; n++; }
                line[n] = 0;
                printk("\n");
                shell_exec(line);
                len = 0;
                input[0] = 0;
                break;
            } else if (c == '\b') {
                if (len > 0) { len--; input[len] = 0; printk("\b \b"); }
            } else if (c >= 0x20 && c < 0x7f && len < SHELL_BUF - 1) {
                input[len++] = c;
                input[len] = 0;
                /* 键盘 handler 已 printk 回显字符，此处不重复输出 */
            }
        }
    }
}
