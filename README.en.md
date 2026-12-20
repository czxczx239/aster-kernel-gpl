# Aster Kernel (GPL Edition)
# Copyright (C) 2026 Aster Kernel contributors
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; version 2 of the License.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, see <https://www.gnu.org/licenses/>.

# Aster Kernel

[简体中文](README.md) | **English**

An operating system kernel written **entirely from scratch** — a 32-bit x86 kernel for education and OS development practice. No existing kernel code is reused; all boot, memory, interrupt, and driver code is original to this project.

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
- **Ring3 user mode + system calls**: `int 0x80` gate (DPL=3) with `SYS_PUTS`/`SYS_WRITE`/`SYS_GETPID`/`SYS_EXIT`/`SYS_FORK`/`SYS_WAIT`; out-of-range pointers return `-EFAULT` (Linux errno 14 semantics)
- **Priority scheduler**: modelled on the Linux 2.6.18 O(1) scheduler — inverted priority values, time slices scaled by priority, active/expired dual-queue rotation, and an interactivity bonus that prevents starvation. Measured CPU shares are proportional to priority
- **Per-process address space**: independent page directories with CR3 switching — two Ring3 processes read different values at the same virtual address (verified isolation)
- **Storage stack**: ATA PIO (LBA28) block driver + FAT12 filesystem — reads `HELLO.TXT` from disk and verifies the cluster chain (verified PASS)
- **ELF loading / exec**: parses ELF32, loads `PT_LOAD` segments at `0x08048000`, builds an independent user address space, then `iret`s into Ring3 to execute a program read from disk (verified output `Hello from an ELF loaded off disk!`)
- **Higher-half kernel (optional)**: `-HighHalf` links the kernel at `0xC0000000`, using `V2P/P2V` translation and PDE[768] high mapping (verified: storage + ELF exec still pass in high-half mode)
- **fork / wait / exit process management (v0.8.0)**: after Linux 0.11 `copy_process`/`do_exit`/`sys_waitpid` — the child copies the parent's private + user-stack pages and resumes at the `int 0x80` return point with `eax=0`; the parent `wait`s to reap the ZOMBIE child and get its exit code. `-Fork` demo verified: child `exit(42)` → parent `wait` gets status=42, child's data-slot changes don't affect the parent (address-space isolation PASS), also passes in high-half mode
- **Interactive kernel shell (v0.9.0)**: enabled by `-Shell`, reads commands from the PS/2 keyboard and prints to VGA + serial. Commands: `help/ver/mem/time/ps/echo/cls/about`, querying memory, uptime and scheduler stats directly. QEMU verified `help`/`ps` end-to-end (`tools/verify_shell.py`)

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
| `-Fork` | fork/wait/exit demo (child copies address space, `exit(42)`, parent `wait`s and verifies isolation) |
| `-HighHalf -Fork` | fork demo in high-half mode (also verifies the high-half user-code-page permission fix) |
| `-Shell` | interactive kernel shell (keyboard input, owns the main loop, exclusive with scheduling demos) |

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
- [docs/LINUX-REFERENCES.md](docs/LINUX-REFERENCES.md) — reference map and pitfalls for kernel development with Linux (verified 2026-12-15; learn the ideas, don't copy the code)
- [docs/ROADMAP.md](docs/ROADMAP.md) — development roadmap

## License

MIT License — see [LICENSE](LICENSE).

## Acknowledgments

Technical implementation references the public specification documents on OSDev Wiki (see `docs/REFERENCES.md`). This project is an independent implementation and copies no source code from any existing kernel.
