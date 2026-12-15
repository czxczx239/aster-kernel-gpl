/* Aster Kernel - 32 位 Multiboot 内核链接脚本
 * .multiboot 头必须位于输出文件前 8KB，且在 .text 开头 */
ENTRY(_start)
OUTPUT_FORMAT(elf32-i386)

SECTIONS
{
    . = 1M;                         /* 内核加载到 1MB 处 */

    .text : ALIGN(4K)
    {
        KEEP(*(.multiboot))         /* 保证引导头不被 GC 掉 */
        *(.text .text.*)
    }

    .rodata : ALIGN(4K)
    {
        *(.rodata .rodata.*)
    }

    .data : ALIGN(4K)
    {
        *(.data .data.*)
    }

    /* 用户态测试程序独占一个 4KB 页，便于分页时单独设为 User 权限 */
    .user : ALIGN(4K)
    {
        _user_start = .;
        *(.user .user.*)
        _user_end = .;
    }

    .bss : ALIGN(4K)
    {
        *(COMMON)
        *(.bss .bss.*)
        _kernel_end = .;            /* 内核数据结束 */
        . += 16384;                 /* 在内核数据之后预留 16KB 栈空间 */
        _stack_top = .;             /* 栈顶在预留区顶部，向下增长不会踩踏数据 */
    }

    /DISCARD/ :
    {
        *(.comment)
        *(.note .note.*)
    }
}
