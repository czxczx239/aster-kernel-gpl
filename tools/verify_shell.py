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

"""Verify Aster Kernel interactive shell (-Shell build) via QEMU monitor.

Boots headless, injects PS/2 keys via QEMU `sendkey` with generous delays,
captures serial output, and asserts each command's expected output.

Usage: python tools/verify_shell.py
"""
import os
import socket
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ELF = os.path.join(ROOT, "build-llvm", "aster-kernel.elf")
QEMU = r"C:\Program Files\QEMU\qemu-system-i386.exe"
PORT = 44687

def key_for(ch):
    return 'spc' if ch == ' ' else ch.lower()

def main():
    if not os.path.exists(ELF):
        print("FAIL: ELF not found:", ELF)
        return 1

    cmd = [QEMU, "-kernel", ELF, "-m", "256", "-serial", "stdio",
           "-no-reboot", "-display", "none",
           "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % PORT]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                         text=True, bufsize=1)

    serial_buf = [""]
    def reader():
        while True:
            line = p.stdout.readline()
            if not line:
                break
            serial_buf[0] += line
    threading.Thread(target=reader, daemon=True).start()

    sock = None
    for _ in range(50):
        try:
            sock = socket.create_connection(("127.0.0.1", PORT), timeout=1)
            break
        except OSError:
            time.sleep(0.1)
    if sock is None:
        print("FAIL: could not connect to QEMU monitor")
        p.kill()
        return 1
    sock.settimeout(0.2)

    def monitor(line):
        sock.sendall((line + "\n").encode())
        time.sleep(0.02)

    def type_command(text):
        for ch in text:
            monitor("sendkey " + key_for(ch))
            time.sleep(0.65)
        monitor("sendkey ret")
        time.sleep(1.0)

    try:
        time.sleep(3.0)
        type_command("help")
        type_command("ps")
        time.sleep(0.5)
        try:
            sock.sendall(b"quit\n")
        except OSError:
            pass
        time.sleep(0.5)
        try:
            p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            p.kill()
        time.sleep(0.3)
        log_lines = serial_buf[0].splitlines()
    except Exception as e:
        print("QEMU error:", e)
        p.kill()
        return 1
    finally:
        sock.close()

    print("=== serial (filtered) ===")
    for line in log_lines:
        if ("Aster Shell" in line or "Commands:" in line or "[SCHED]" in line
                or "Unknown command" in line):
            print(line)

    checks = {
        "help": "Commands: help ver mem time ps echo cls about",
        "ps": "[SCHED] priority stats",
    }
    ok = True
    for name, expect in checks.items():
        hit = any(expect in ln for ln in log_lines)
        print("[%s] %s -> %s" % ("PASS" if hit else "FAIL", name, expect))
        if not hit:
            ok = False
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main())
