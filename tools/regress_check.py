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

"""Regression: build each config and run QEMU, check serial markers.

Usage: python tools/regress_check.py
"""
import os
import re
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ELF = os.path.join(ROOT, "build-llvm", "aster-kernel.elf")
QEMU = r"C:\Program Files\QEMU\qemu-system-i386.exe"
PS = r"powershell.exe"
BUILD = os.path.join(ROOT, "build-llvm.ps1")

CONFIGS = [
    ("default", [], ["ISOLATED OK", "PASS"]),
    ("fork", ["-Fork"], ["child fork=0 exit42", "status=42"]),
]

def build(switches):
    cmd = [PS, "-ExecutionPolicy", "Bypass", "-File", BUILD] + switches
    r = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=120)
    log = r.stdout.decode("utf-8", "replace") if r.stdout else ""
    return r.returncode == 0 and os.path.exists(ELF), log[-500:]

def run_and_check(markers, port):
    cmd = [QEMU, "-kernel", ELF, "-m", "256", "-serial", "stdio",
           "-no-reboot", "-display", "none",
           "-monitor", "tcp:127.0.0.1:%d,server=on,wait=off" % port]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    buf = [""]
    def reader():
        while True:
            chunk = p.stdout.read(4096)
            if not chunk:
                break
            buf[0] += chunk.decode("utf-8", "replace")
    threading.Thread(target=reader, daemon=True).start()
    time.sleep(4)
    try:
        import socket
        s = socket.create_connection(("127.0.0.1", port), timeout=1)
        s.sendall(b"quit\n")
        s.close()
    except OSError:
        pass
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill()
    time.sleep(0.3)
    out = buf[0]
    return {m: (m in out) for m in markers}

def main():
    ok = True
    for i, (name, switches, markers) in enumerate(CONFIGS):
        built, log = build(switches)
        print("[%s] build %s" % ("PASS" if built else "FAIL", name))
        if not built:
            print(log)
            ok = False
            continue
        res = run_and_check(markers, 44700 + i)
        for m, hit in res.items():
            print("  [%s] %s: %s" % ("PASS" if hit else "FAIL", name, m))
            if not hit:
                ok = False
    return 0 if ok else 1

if __name__ == "__main__":
    sys.exit(main())
