#!/usr/bin/env python3
## run_check.py
## last updated: 20/12/2026
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")
PROMPT = r"C:/Users/Common> "

SUITES = [
    ("test_edge_vfs.elf", "EDGE_VFS_ALL_PASSED", 60.0),
    ("test_edge_proc_mm.elf", "EDGE_PROC_MM_ALL_PASSED", 60.0),
    ("test_edge_ipc.elf", "EDGE_IPC_ALL_PASSED", 60.0),
    ("test_sec_cve.elf", "ALL CVE SECURITY TESTS PASSED", 45.0),
    ("test_fork.elf", "All COW fork()", 45.0),
    ("test_pthread.elf", "Detached thread & cleanup OK", 45.0),
    ("test_links.elf", "PASS", 45.0),
    ("test_net_ipc.elf", "NET_IPC_ALL_OK", 60.0),
    ("test_posix.elf", "ALL POSIX TESTS PASSED", 60.0),
]


def is_wsl():
    if os.name == "nt":
        return False
    try:
        with open("/proc/version", "r", encoding="utf-8", errors="ignore") as f:
            return "microsoft" in f.read().lower()
    except OSError:
        return False


def to_wsl_path(p):
    p = os.path.abspath(p).replace("\\", "/")
    if len(p) >= 2 and p[1] == ":":
        return "/mnt/" + p[0].lower() + p[2:]
    return p


def debugfs_cmd(rootfs, cmd_str):
    if os.name == "nt":
        return subprocess.run(
            ["wsl", "debugfs", "-w", "-R", cmd_str, to_wsl_path(rootfs)],
            capture_output=True,
        )
    return subprocess.run(
        ["debugfs", "-w", "-R", cmd_str, rootfs],
        capture_output=True,
    )


def fq_nt():
    cands = [
        r"C:\Tools\MYSYS2\ucrt64\bin\qemu-system-x86_64.exe",
        r"C:\Program Files\qemu\qemu-system-x86_64.exe",
    ]
    for c in cands:
        if os.path.isfile(c):
            return c
    return shutil.which("qemu-system-x86_64.exe") or "qemu-system-x86_64.exe"


def main():
    if is_wsl() and shutil.which("python.exe") and shutil.which("wslpath"):
        win_script = subprocess.check_output(
            ["wslpath", "-w", os.path.abspath(__file__)], text=True
        ).strip()
        rc = subprocess.call(["python.exe", win_script] + sys.argv[1:])
        sys.exit(rc)
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    tests_dir = os.path.join(repo, "binary_files", "tests")
    for name in ("os.bin", "rootfs.ext4", "fat32.img"):
        p = os.path.join(repo, name)
        if not os.path.isfile(p):
            print(f"err: missing image {p}; run 'make all tests' first")
            sys.exit(1)
    selected = SUITES
    if len(sys.argv) > 1:
        want = set(sys.argv[1:])
        selected = [
            s for s in SUITES if s[0] in want or s[0].replace(".elf", "") in want
        ]
        if not selected:
            print(f"err: no matching suites for {sys.argv[1:]}")
            sys.exit(1)
    tmp = tempfile.mkdtemp(prefix="triesta_check_")
    proc = None
    try:
        for fn in ("os.bin", "rootfs.ext4", "fat32.img"):
            shutil.copy2(os.path.join(repo, fn), os.path.join(tmp, fn))
        rootfs = os.path.join(tmp, "rootfs.ext4")
        for elf_name, _, _ in selected:
            src = os.path.join(tests_dir, elf_name)
            if not os.path.isfile(src):
                print(f"err: missing test binary {src}; run 'make tests'")
                sys.exit(1)
            dst = f"/Users/Common/{elf_name}"
            src_arg = to_wsl_path(src) if os.name == "nt" else src
            r = debugfs_cmd(rootfs, f"write {src_arg} {dst}")
            if r.returncode != 0:
                print(
                    f"err: debugfs write failed for {elf_name}: {r.stderr.decode(errors='replace')}"
                )
                sys.exit(1)
            debugfs_cmd(rootfs, f"sif {dst} mode 0100755")
            debugfs_cmd(rootfs, f"sif {dst} uid 1000")
            if elf_name == "test_posix.elf":
                sys_dst = "/System/Commands/test_posix.elf"
                debugfs_cmd(rootfs, f"write {src_arg} {sys_dst}")
                debugfs_cmd(rootfs, f"sif {sys_dst} mode 0100755")
        os_bin = os.path.join(tmp, "os.bin")
        fat32 = os.path.join(tmp, "fat32.img")
        if os.name == "nt":
            qemu = fq_nt()
            cmd = [
                sys.executable,
                os.path.join(repo, "mk", "win_serial_bridge.py"),
                "--pipe",
                qemu,
                "-accel",
                "whpx",
                "-nographic",
                "-m",
                "512M",
                "-smp",
                "2",
                "-drive",
                f"format=raw,file={os_bin}",
                "-drive",
                f"format=raw,file={rootfs},if=none,id=vd0",
                "-device",
                "virtio-blk-pci,drive=vd0",
                "-drive",
                f"format=raw,file={fat32},if=none,id=vd1",
                "-device",
                "virtio-blk-pci,drive=vd1",
                "-no-reboot",
                "-serial",
                "mon:stdio",
                "-device",
                "virtio-rng-pci",
            ]
        else:
            accel = (
                ["-accel", "kvm", "-cpu", "host"]
                if os.access("/dev/kvm", os.R_OK)
                else ["-accel", "tcg,thread=multi"]
            )
            cmd = [
                os.environ.get("QEMU_BIN", "qemu-system-x86_64"),
                *accel,
                "-nographic",
                "-m",
                "512M",
                "-smp",
                "2",
                "-drive",
                f"format=raw,file={os_bin}",
                "-drive",
                f"format=raw,file={rootfs},if=none,id=vd0",
                "-device",
                "virtio-blk-pci,drive=vd0",
                "-drive",
                f"format=raw,file={fat32},if=none,id=vd1",
                "-device",
                "virtio-blk-pci,drive=vd1",
                "-no-reboot",
                "-serial",
                "mon:stdio",
                "-device",
                "virtio-rng-pci",
            ]
        proc = subprocess.Popen(
            cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=0,
        )
        buf = bytearray()
        lock = threading.Lock()

        def reader():
            while True:
                ch = proc.stdout.read(256)
                if not ch:
                    break
                with lock:
                    buf.extend(ch)

        threading.Thread(target=reader, daemon=True).start()

        def text(start=0):
            with lock:
                return ANSI.sub("", buf[start:].decode("utf-8", errors="replace"))

        def wait_for(pat, timeout=60.0, start=0):
            t0 = time.time()
            while time.time() - t0 < timeout:
                t = text(start)
                if re.search(pat, t):
                    return t
                if proc.poll() is not None:
                    raise RuntimeError(
                        f"err: QEMU exited early ({proc.returncode}):\n{t[-1500:]}"
                    )
                time.sleep(0.05)
            raise TimeoutError(
                f"err: timeout waiting for {pat!r}:\n{text(start)[-1500:]}"
            )

        def run_cmd(c, timeout=60.0):
            with lock:
                pos = len(buf)
            proc.stdin.write((c + "\r").encode())
            proc.stdin.flush()
            return wait_for(PROMPT, timeout, pos)

        print("Booting TriestaOS headless QEMU SMP for regression check...")
        wait_for(PROMPT, timeout=60.0)
        passed = 0
        failed = 0
        for elf_name, marker, timeout in selected:
            t0 = time.time()
            out = run_cmd(f"./{elf_name}", timeout=timeout)
            dt = time.time() - t0
            has_fail = (
                ("[FAIL]" in out) or ("FAIL:" in out) or ("command not found" in out)
            )
            has_marker = marker in out
            if has_marker and not has_fail:
                print(f"[PASS] {elf_name} ({dt:.2f}s)")
                passed += 1
            else:
                print(f"[FAIL] {elf_name} ({dt:.2f}s)")
                print(out.strip())
                failed += 1
        print(
            f"\n=== make check summary: {passed}/{len(selected)} suites passed, {failed} failed ==="
        )
        if failed > 0:
            sys.exit(1)
    finally:
        if proc and proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except Exception:
                proc.kill()
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()

## end
