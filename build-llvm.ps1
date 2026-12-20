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

# Aster Kernel - 基于 LLVM (clang + lld) 的备用构建脚本
# 当没有 i686-elf-gcc 时，用本机 LLVM 工具链构建 freestanding i386 ELF 内核
# 用法: powershell -ExecutionPolicy Bypass -File build-llvm.ps1 [-Run]

param([switch]$Run, [switch]$Ring3, [switch]$Coop, [switch]$Storage, [switch]$Exec, [switch]$HighHalf, [switch]$Fork, [switch]$Shell)

# Higher Half 构建的额外编译宏
$HIGH_FLAG = @()
if ($HighHalf) { $HIGH_FLAG = @("-DASTER_HIGH_HALF") }

if ($Ring3) { $CFLAGS_DEMO = @("-DASTER_RING3_DEMO") }
elseif ($Coop) { $CFLAGS_DEMO = @("-DASTER_COOP", "-DASTER_USERPROC") }
else { $CFLAGS_DEMO = @("-DASTER_USERPROC") }

# -Exec 自动包含 -Storage（ELF 从 FAT12 磁盘读取）
if ($Exec) { $Storage = $true }
$STORAGE_FLAG = @()
if ($Storage) { $STORAGE_FLAG += "-DASTER_STORAGE_TEST" }
if ($Exec) { $STORAGE_FLAG += "-DASTER_ELF_TEST" }
# -Fork 打开 fork/wait/exit 进程管理演示（与 -Ring3/-Coop 互斥优先）
if ($Fork) { $CFLAGS_DEMO = @("-DASTER_FORK_TEST", "-DASTER_USERPROC") }
# -Shell 打开交互式内核 Shell（独占主循环，与调度演示互斥，优先级最高）
if ($Shell) { $CFLAGS_DEMO = @("-DASTER_SHELL") }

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
  "-I$Root\include","-I$Root\drivers","-I$Root\kernel","-I$Root\arch","-I$Root\lib","-I$Root\fs"
)

$BootSrc = if ($HighHalf) { "boot\boot_high.S" } else { "boot\boot.S" }
$Linker  = if ($HighHalf) { "linker_high.ld" } else { "linker.ld" }
$Sources = @(
  $BootSrc,"arch\gdt.S","arch\isr.S","arch\user.S","arch\switch.S",
  "kernel\kernel.c","kernel\printk.c","kernel\exception.c",
  "drivers\vga.c","drivers\serial.c","drivers\keyboard.c",
  "arch\gdt.c","arch\idt.c","arch\pic.c","arch\pit.c",
  "kernel\memory.c","kernel\userland.c","kernel\sched.c","kernel\shell.c",
  "drivers\ata.c","fs\fat12.c","fs\elf32.c"
)

$Objects = @()
foreach ($src in $Sources) {
  $obj = Join-Path $Out (($src -replace '[\\/]','_' -replace '\.(c|S)$','') + "_" + ($src -replace '.*\.','') + ".o")
  Write-Host "  CC  $src"
  & $CLANG @CFLAGS @CFLAGS_DEMO @STORAGE_FLAG @HIGH_FLAG -c (Join-Path $Root $src) -o $obj
  if ($LASTEXITCODE -ne 0) { throw "编译失败: $src" }
  $Objects += $obj
}

Write-Host "  LD  aster-kernel.elf"
$ElfPath = Join-Path $Out "aster-kernel.elf"
$LDFlags = @(
  "-target","i686-elf","-m32","-ffreestanding","-nostdlib","-fuse-ld=lld",
  "-Wl,-T,$Root\$Linker", "-Wl,-z,max-page-size=0x1000",
  "-o", $ElfPath
)
& $CLANG @LDFlags @Objects
if ($LASTEXITCODE -ne 0) { throw "链接失败" }

$Elf = Join-Path $Out "aster-kernel.elf"
Write-Host "  产物: $Elf"

# 检查 Multiboot 头
Write-Host "=== Multiboot 头校验 ==="
& "$LLVM\llvm-readobj.exe" --sections $Elf | Select-String -Pattern "multiboot" | ForEach-Object { Write-Host $_.Line }

# -Storage 时生成 FAT12 镜像并作为 IDE 硬盘挂载（hda，LBA0 起是 BPB）
# 探测 python：逐个实测 --version，跳过 WindowsApps 商店存根（执行返回 9009）
$Python = $null
foreach ($cand in @("python", "python3", "py", "$env:USERPROFILE\.workbuddy\binaries\python\versions\3.13.12\python.exe")) {
  $exe = $null
  if ($cand -eq "py") { $found = Get-Command py -ErrorAction SilentlyContinue; if ($found) { $exe = $found.Source } }
  elseif (Test-Path $cand) { $exe = $cand }
  else { $found = Get-Command $cand -ErrorAction SilentlyContinue; if ($found) { $exe = $found.Source } }
  if (-not $exe) { continue }
  & $exe --version *> $null
  if ($LASTEXITCODE -eq 0) { $Python = $exe; break }   # 真正可执行的 python
}
if (-not $Python) { throw "找不到可执行的 Python（WindowsApps 存根不算）" }

$QemuDrive = @()
if ($Storage) {
  $Img = Join-Path $Out "disk.img"
  $ImgArgs = @((Join-Path $Root "tools\make_image.py"), $Img)

  # -Exec 时先编译演示用户程序，再放进镜像
  if ($Exec) {
    $UserElf = Join-Path $Out "elf_user.elf"
    Write-Host "=== 编译 ELF 演示用户程序 -> $UserElf ==="
    & $CLANG "-target","i686-elf","-m32","-ffreestanding","-fno-pic","-fno-pie",`
      "-nostdlib","-mno-sse","-Os","-Wl,-T,$(Join-Path $Root 'tools\elf_user.ld')",`
      (Join-Path $Root "tools\elf_user.c"),"-o",$UserElf
    if (-not (Test-Path $UserElf)) { throw "编译 elf_user.elf 失败" }
    $ImgArgs += @("--add", "USER.ELF", $UserElf)
  }

  Write-Host "=== 生成 FAT12 镜像 (Python: $Python) ==="
  & $Python @ImgArgs
  if ($LASTEXITCODE -ne 0 -or -not (Test-Path $Img)) { throw "生成磁盘镜像失败" }
  $QemuDrive = @("-drive", "file=$Img,format=raw,if=ide,index=0,media=disk")
}

if ($Run) {
  Write-Host "=== QEMU 启动 ==="
  & $QEMU -kernel $Elf -serial stdio -no-reboot @QemuDrive
}
