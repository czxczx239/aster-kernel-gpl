# Aster Kernel (GPL Edition)

[简体中文](README.md) | **English**

A 32-bit x86 operating system kernel for education and OS development practice.

> **License note**: This repository uses **GPL-2.0 only** (the same license as the Linux kernel), so it may reference and draw on the design and code of early Linux versions (0.11 / 1.0, etc.) in a compliant manner. The current source baseline is copied from the MIT edition of `aster-kernel` and re-licensed under GPLv2 by this project's contributors.
>
> - **MIT original**: `D:\Projects\aster-kernel` (maintains the "entirely from scratch, no reuse" positioning)
> - **GPL branch**: this repository (for the evolution path that draws on mature kernel implementations)
>
> See [LICENSE](LICENSE) and [docs/LICENSE-NOTE.md](docs/LICENSE-NOTE.md).

```
  ___    ____  _____ ____ ____
 / _ \  / ___|| ____/ ___/ ___|
| | | | \___ \|  _|| |   \___ \
| |_| |  ___) | |__| |___ ___) |
 \___/  |____/|_____\____|____/
```

## Features

- **Multiboot v1** boot protocol — can be loaded directly by GRUB / QEMU `-kernel`
- **GDT** flat memory model (4 GiB code/data segments, including user-mode descriptors)
- **IDT** 256 interrupt gates + 8259 PIC remapping (IRQ → INT 0x20–0x2F)
- **Exception handling**: CPU exceptions 0–31 captured with Kernel Panic diagnostics
- **PIT timer**: 100 Hz system clock, live count in the top-right of the screen
- **VGA text mode** driver (80×25, cursor control, scrolling, color output)
- **Serial COM1** debug output (capture logs via QEMU `-serial stdio`)
- **PS/2 keyboard** driver (IRQ1, scan code set 1)
- **Custom `printk`**: `%s %d %i %u %x %X %c %%` formatting with `-` left-align and field-width modifiers, with no libc dependency
- **Memory management**: physical page frame allocator (PMM) + 32-bit paging + `kmalloc`/`kfree` fixed-block heap
- **User/kernel isolation**: the `.user` section and user stack are mapped User while kernel pages stay Supervisor — hardware-enforced `#PF` protection
- **Ring3 user mode + system calls**: `int 0x80` gate (DPL=3) with `SYS_PUTS`/`SYS_WRITE`/`SYS_GETPID`/`SYS_EXIT`; out-of-range pointers return `-EFAULT` (Linux errno 14 semantics)
- **Priority scheduler**: modelled on the Linux 2.6.18 O(1) scheduler — inverted priority values, time slices scaled by priority, active/expired dual-queue rotation, and an interactivity bonus that prevents starvation. Measured CPU shares are proportional to priority
- **Per-process address space**: independent page directories with CR3 switching — two Ring3 processes read different values at the same virtual address (verified isolation)
- **Storage stack**: ATA PIO (LBA28) block driver + FAT12 filesystem — reads `HELLO.TXT` from disk and verifies the cluster chain (verified PASS)
- **ELF loading / exec**: parses ELF32, loads `PT_LOAD` segments at `0x08048000`, builds an independent user address space, then `iret`s into Ring3 to execute a program read from disk (verified output `Hello from an ELF loaded off disk!`)
- **Higher-half kernel (optional)**: `-HighHalf` links the kernel at `0xC0000000`, using `V2P/P2V` translation and PDE[768] high mapping (verified: storage + ELF exec still pass in high-half mode)

## Quick Start

### Requirements

| Component | Notes |
|---|---|
| Cross compiler | `i686-elf-gcc` (Makefile default) **or** LLVM/clang (verified on this machine) |
| Assembler | `i686-elf-as` or clang's integrated assembler |
| Emulator | QEMU (verified 11.1.0) or any Multiboot bootloader |

### Building

**Option 1: LLVM toolchain (no download needed, verified on this machine)**

With LLVM (clang + lld) installed, run the PowerShell script:

```powershell
powershell -ExecutionPolicy Bypass -File build-llvm.ps1
```

Produces `build-llvm/aster-kernel.elf`. Add `-Run` to launch QEMU immediately after building. Other switches:

| Switch | Effect |
|--------|--------|
| `-Run` | Launch QEMU after building |
| `-Storage` | Generate a FAT12 image, mount it as an IDE disk, run the ATA+FAT12 self-test |
| `-Exec` | Includes `-Storage`, places `USER.ELF` in the image, and demonstrates loading an ELF from disk into Ring3 |
| `-HighHalf` | Link with `linker_high.ld` at `0xC0000000` (higher-half kernel) |
| `-Ring3` / `-Coop` | Fall back to the single-user-mode / cooperative-scheduling demo |

Storage / ELF demo examples:

```powershell
powershell -ExecutionPolicy Bypass -File build-llvm.ps1 -Storage -Exec -Run
powershell -ExecutionPolicy Bypass -File build-llvm.ps1 -HighHalf -Exec -Run
```

**Option 2: i686-elf-gcc (standard cross toolchain)**

Download the lordmilko/i686-elf-tools 7.1.0 Win32 package, extract to `C:/toolchains/i686-elf-tools/`, then:

```bash
make
```

If installed elsewhere, override with `TOOLCHAIN`: `make TOOLCHAIN=D:/path/i686-elf-tools/bin`. Produces `aster-kernel.bin` (ELF32 i386).

### Running

```bash
make run
```

Equivalent command:

```bash
qemu-system-i386 -kernel aster-kernel.bin -serial stdio -no-reboot
```

On boot, the screen shows the Aster logo and initialization logs, with the running timer in the top-right and keystrokes echoed to the screen.

## Project Structure

```
aster-kernel/
├── boot/boot.S          Multiboot header + boot stack + call to kmain
├── kernel/              kmain, printk, exception handling
├── arch/                GDT, IDT, ISR stubs, PIC, PIT (x86-specific)
├── drivers/             VGA, serial, keyboard, ATA (PIO LBA28)
├── fs/                  FAT12 filesystem, ELF32 loader
├── tools/               image builder, ELF demo program, GPL sync script
├── include/             common headers and type definitions
├── docs/                architecture, build, and reference docs
├── linker.ld            linker script (1 MB load address)
├── linker_high.ld       higher-half linker script (0xC0000000)
└── Makefile             build system
```

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — kernel architecture and boot flow
- [docs/BUILD.md](docs/BUILD.md) — detailed build and run guide
- [docs/REFERENCES.md](docs/REFERENCES.md) — technical spec sources and exact values (all important values cited)
- [docs/LINUX-REFERENCES.md](docs/LINUX-REFERENCES.md) — reference map and pitfalls for kernel development with Linux (verified 2026-12-15; even under GPL, learn the ideas rather than copying the code)
- [docs/ROADMAP.md](docs/ROADMAP.md) — development roadmap

## License

**GNU General Public License v2 only** (GPL-2.0, the same license as the Linux kernel) — see [LICENSE](LICENSE) and [docs/LICENSE-NOTE.md](docs/LICENSE-NOTE.md).

This repository may reference the design and implementation of early Linux versions (0.11 / 1.0, etc., GPL-2.0 code) in a compliant manner; any derivative work that is distributed must remain GPL-2.0 as a whole and include its source code.

## Acknowledgments

Technical implementation references the public specification documents on OSDev Wiki (see `docs/REFERENCES.md`). This project is an independent implementation and copies no source code from any existing kernel.
