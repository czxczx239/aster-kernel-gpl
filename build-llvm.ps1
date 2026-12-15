# Aster Kernel - 基于 LLVM (clang + lld) 的备用构建脚本
# 当没有 i686-elf-gcc 时，用本机 LLVM 工具链构建 freestanding i386 ELF 内核
# 用法: powershell -ExecutionPolicy Bypass -File build-llvm.ps1 [-Run]

param([switch]$Run, [switch]$Ring3, [switch]$Coop)

if ($Ring3) { $CFLAGS_DEMO = @("-DASTER_RING3_DEMO") }
elseif ($Coop) { $CFLAGS_DEMO = @("-DASTER_COOP", "-DASTER_USERPROC") }
else { $CFLAGS_DEMO = @("-DASTER_USERPROC") }

$ErrorActionPreference = "Stop"
$Root  = $PSScriptRoot
$LLVM  = "C:\Program Files\LLVM\bin"
$CLANG = "$LLVM\clang.exe"
$LLD   = "$LLVM\ld.lld.exe"
$QEMU  = "C:\Program Files\QEMU\qemu-system-i386.exe"
$Out   = Join-Path $Root "build-llvm"
New-Item -ItemType Directory -Force -Path $Out | Out-Null

$CFLAGS = @(
  "-target","i686-elf", "-m32", "-ffreestanding", "-fno-builtin",
  "-fno-stack-protector", "-fno-pic", "-fno-pie", "-mno-sse", "-mno-mmx",
  "-Wall", "-Wextra", "-O2",
  "-I$Root\include","-I$Root\drivers","-I$Root\kernel","-I$Root\arch","-I$Root\lib"
)

$Sources = @(
  "boot\boot.S","arch\gdt.S","arch\isr.S","arch\user.S","arch\switch.S",
  "kernel\kernel.c","kernel\printk.c","kernel\exception.c",
  "drivers\vga.c","drivers\serial.c","drivers\keyboard.c",
  "arch\gdt.c","arch\idt.c","arch\pic.c","arch\pit.c",
  "kernel\memory.c","kernel\userland.c","kernel\sched.c"
)

$Objects = @()
foreach ($src in $Sources) {
  $obj = Join-Path $Out (($src -replace '[\\/]','_' -replace '\.(c|S)$','') + "_" + ($src -replace '.*\.','') + ".o")
  Write-Host "  CC  $src"
  & $CLANG @CFLAGS @CFLAGS_DEMO -c (Join-Path $Root $src) -o $obj
  if ($LASTEXITCODE -ne 0) { throw "编译失败: $src" }
  $Objects += $obj
}

Write-Host "  LD  aster-kernel.elf"
$ElfPath = Join-Path $Out "aster-kernel.elf"
$LDFlags = @(
  "-target","i686-elf","-m32","-ffreestanding","-nostdlib","-fuse-ld=lld",
  "-Wl,-T,$Root\linker.ld", "-Wl,-z,max-page-size=0x1000",
  "-o", $ElfPath
)
& $CLANG @LDFlags @Objects
if ($LASTEXITCODE -ne 0) { throw "链接失败" }

$Elf = Join-Path $Out "aster-kernel.elf"
Write-Host "  产物: $Elf"

# 检查 Multiboot 头
Write-Host "=== Multiboot 头校验 ==="
& "$LLVM\llvm-readobj.exe" --sections $Elf | Select-String -Pattern "multiboot" | ForEach-Object { Write-Host $_.Line }

if ($Run) {
  Write-Host "=== QEMU 启动 ==="
  & $QEMU -kernel $Elf -serial stdio -no-reboot
}
