#!/usr/bin/env python3
## win_serial_bridge.py
## last updated: 01/12/2026
##
## bridges host terminal <-> Windows qemu-system-x86_64.exe TCP serial chardev
## - on WSL: Linux python3 (--wsl-relay <win_py> <bridge_win_path>) owns the
##   POSIX PTY in raw mode (so ANSI escapes, CPR probes, hidden passwords and
##   keystrokes are never mangled by Win32 console translation) and talks to
##   Windows python.exe (--pipe) over binary pipes
## - on Windows (direct or --pipe): Windows python.exe sets binary fd modes
##   (and Win32 VT / raw console modes when attached directly to a Windows console)
##   and bridges stdio <-> QEMU's Winsock TCP serial port, avoiding QEMU's
##   Windows stdio chardev paste drop bug
import os
import signal
import socket
import subprocess
import sys
import threading
import time

try:
    import termios
    import tty

    HAS_TERMIOS = True
except ImportError:
    HAS_TERMIOS = False

if sys.platform == "win32":
    import ctypes
    import msvcrt


def pick_free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def prepare_qemu_args(qemu_args, port: int):
    serial_opt = f"tcp:127.0.0.1:{port},server=on,wait=on,nodelay=on"
    out = []
    replaced_serial = False
    has_monitor = False
    i = 0
    while i < len(qemu_args):
        if qemu_args[i] == "-serial" and i + 1 < len(qemu_args):
            out.extend(["-serial", serial_opt])
            replaced_serial = True
            i += 2
            continue
        if qemu_args[i] == "-monitor":
            has_monitor = True
        out.append(qemu_args[i])
        i += 1
    if not replaced_serial:
        out.extend(["-serial", serial_opt])
    if not has_monitor:
        out.extend(["-monitor", "none"])
    return out


def setup_win32_console():
    if sys.platform != "win32":
        return None
    kernel32 = ctypes.windll.kernel32
    STD_INPUT_HANDLE = -10
    STD_OUTPUT_HANDLE = -11
    hin = kernel32.GetStdHandle(STD_INPUT_HANDLE)
    hout = kernel32.GetStdHandle(STD_OUTPUT_HANDLE)
    in_mode = ctypes.c_uint32(0)
    out_mode = ctypes.c_uint32(0)
    has_in = bool(kernel32.GetConsoleMode(hin, ctypes.byref(in_mode)))
    has_out = bool(kernel32.GetConsoleMode(hout, ctypes.byref(out_mode)))
    saved = (
        hin,
        in_mode.value if has_in else None,
        hout,
        out_mode.value if has_out else None,
    )
    if has_in:
        new_in = (in_mode.value & ~0x0007) | 0x0200
        kernel32.SetConsoleMode(hin, new_in)
    if has_out:
        new_out = out_mode.value | 0x0001 | 0x0004
        kernel32.SetConsoleMode(hout, new_out)
    return saved


def restore_win32_console(saved):
    if sys.platform != "win32" or not saved:
        return
    kernel32 = ctypes.windll.kernel32
    hin, old_in, hout, old_out = saved
    if old_in is not None:
        kernel32.SetConsoleMode(hin, old_in)
    if old_out is not None:
        kernel32.SetConsoleMode(hout, old_out)


def read_win32_console(hin) -> bytes:
    kernel32 = ctypes.windll.kernel32
    wbuf = ctypes.create_unicode_buffer(1024)
    nread = ctypes.c_uint32(0)
    ok = kernel32.ReadConsoleW(hin, wbuf, 1024, ctypes.byref(nread), None)
    if not ok:
        raise OSError("ReadConsoleW failed")
    if nread.value == 0:
        return b""
    return wbuf[: nread.value].encode("utf-8", errors="replace")


def filter_ctrl_a(data: bytes, saw_ctrl_a: bool, on_exit):
    out = bytearray()
    for b in data:
        if saw_ctrl_a:
            saw_ctrl_a = False
            if b in (ord("x"), ord("X")):
                on_exit(bytes(out))
                return bytes(), saw_ctrl_a, True
            if b == 0x01:
                out.append(0x01)
            else:
                out.append(0x01)
                out.append(b)
        elif b == 0x01:
            saw_ctrl_a = True
        else:
            out.append(b)
    return bytes(out), saw_ctrl_a, False


def write_all_fd(fd: int, data: bytes):
    view = memoryview(data)
    off = 0
    while off < len(view):
        n = os.write(fd, view[off:])
        if n <= 0:
            break
        off += n


def run_wsl_relay(win_py: str, bridge_win_path: str, qemu_args) -> int:
    is_tty = HAS_TERMIOS and os.isatty(0)
    saved_term = None
    if is_tty:
        try:
            saved_term = termios.tcgetattr(0)
            tty.setraw(0)
        except termios.error:
            saved_term = None
            is_tty = False

    relay_cmd = [win_py, bridge_win_path, "--pipe", *qemu_args]
    proc = subprocess.Popen(
        relay_cmd,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        bufsize=0,
    )

    stop_evt = threading.Event()

    def handle_sig(_signum, _frame):
        stop_evt.set()
        try:
            if proc.stdin:
                proc.stdin.close()
        except Exception:
            pass
        try:
            proc.terminate()
        except Exception:
            pass

    signal.signal(signal.SIGTERM, handle_sig)
    if hasattr(signal, "SIGHUP"):
        signal.signal(signal.SIGHUP, handle_sig)

    try:
        out_fd = proc.stdout.fileno()
        in_fd = proc.stdin.fileno()

        def relay_to_stdout():
            try:
                while not stop_evt.is_set():
                    data = os.read(out_fd, 4096)
                    if not data:
                        break
                    write_all_fd(1, data)
            except OSError:
                pass
            finally:
                stop_evt.set()

        def stdin_to_relay():
            saw_ctrl_a = False

            def trigger_exit(pending: bytes):
                if pending:
                    try:
                        write_all_fd(in_fd, pending)
                    except OSError:
                        pass
                stop_evt.set()
                try:
                    proc.stdin.close()
                except Exception:
                    pass
                try:
                    proc.terminate()
                except Exception:
                    pass

            try:
                while not stop_evt.is_set():
                    data = os.read(0, 4096)
                    if not data:
                        if is_tty:
                            trigger_exit(b"")
                        else:
                            try:
                                proc.stdin.close()
                            except Exception:
                                pass
                        break
                    if not is_tty:
                        write_all_fd(in_fd, data)
                        continue
                    chunk, saw_ctrl_a, exited = filter_ctrl_a(
                        data, saw_ctrl_a, trigger_exit
                    )
                    if exited:
                        return
                    if chunk:
                        write_all_fd(in_fd, chunk)
            except OSError:
                pass

        t_out = threading.Thread(target=relay_to_stdout, daemon=True)
        t_in = threading.Thread(target=stdin_to_relay, daemon=True)
        t_out.start()
        t_in.start()

        while not stop_evt.is_set():
            if proc.poll() is not None:
                break
            time.sleep(0.05)

        t_out.join(timeout=0.5)
        try:
            if proc.stdin and not proc.stdin.closed:
                proc.stdin.close()
        except Exception:
            pass
        return proc.wait()
    finally:
        if proc.poll() is None:
            try:
                if proc.stdin and not proc.stdin.closed:
                    proc.stdin.close()
            except Exception:
                pass
            try:
                proc.wait(timeout=1.5)
            except Exception:
                try:
                    proc.terminate()
                    proc.wait(timeout=1.5)
                except Exception:
                    try:
                        proc.kill()
                        proc.wait()
                    except Exception:
                        pass
        if saved_term is not None:
            try:
                termios.tcsetattr(0, termios.TCSADRAIN, saved_term)
            except termios.error:
                pass


def run_win_tcp_bridge(qemu_args, pipe_mode: bool) -> int:
    if sys.platform == "win32":
        try:
            msvcrt.setmode(0, os.O_BINARY)
            msvcrt.setmode(1, os.O_BINARY)
        except OSError:
            pass

    port = pick_free_port()
    cmd = prepare_qemu_args(qemu_args, port)

    is_tty = (not pipe_mode) and os.isatty(0)
    saved_term = None
    saved_win = None
    if not pipe_mode:
        if HAS_TERMIOS and os.isatty(0):
            try:
                saved_term = termios.tcgetattr(0)
                tty.setraw(0)
            except termios.error:
                saved_term = None
        elif sys.platform == "win32":
            saved_win = setup_win32_console()

    proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL)

    def handle_sig(_signum, _frame):
        try:
            proc.terminate()
        except Exception:
            pass

    signal.signal(signal.SIGTERM, handle_sig)
    if hasattr(signal, "SIGHUP"):
        signal.signal(signal.SIGHUP, handle_sig)

    sock = None
    try:
        deadline = time.time() + 10.0
        while time.time() < deadline:
            if proc.poll() is not None:
                return proc.returncode or 0
            try:
                sock = socket.create_connection(("127.0.0.1", port), timeout=1.0)
                sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                sock.settimeout(None)
                break
            except OSError:
                time.sleep(0.01)

        if sock is None:
            sys.stderr.write(
                "win_serial_bridge: timed out connecting to QEMU serial port\n"
            )
            proc.terminate()
            return 1

        stop_evt = threading.Event()

        def sock_to_stdout():
            try:
                while not stop_evt.is_set():
                    data = sock.recv(4096)
                    if not data:
                        break
                    write_all_fd(1, data)
            except OSError:
                pass
            finally:
                stop_evt.set()

        def stdin_to_sock():
            saw_ctrl_a = False

            def trigger_exit(pending: bytes):
                if pending:
                    try:
                        sock.sendall(pending)
                    except OSError:
                        pass
                stop_evt.set()
                try:
                    proc.terminate()
                except Exception:
                    pass

            has_win_in = saved_win is not None and saved_win[1] is not None
            try:
                while not stop_evt.is_set():
                    data = (
                        read_win32_console(saved_win[0])
                        if has_win_in
                        else os.read(0, 4096)
                    )
                    if not data:
                        if pipe_mode or is_tty:
                            stop_evt.set()
                            try:
                                proc.terminate()
                            except Exception:
                                pass
                        break
                    if not is_tty:
                        sock.sendall(data)
                        continue
                    chunk, saw_ctrl_a, exited = filter_ctrl_a(
                        data, saw_ctrl_a, trigger_exit
                    )
                    if exited:
                        return
                    if chunk:
                        sock.sendall(chunk)
            except OSError:
                pass

        t_out = threading.Thread(target=sock_to_stdout, daemon=True)
        t_in = threading.Thread(target=stdin_to_sock, daemon=True)
        t_out.start()
        t_in.start()

        while not stop_evt.is_set():
            if proc.poll() is not None:
                break
            time.sleep(0.05)

        t_out.join(timeout=0.5)
        return proc.wait()
    finally:
        if sock is not None:
            try:
                sock.close()
            except OSError:
                pass
        if proc.poll() is None:
            try:
                proc.terminate()
                proc.wait(timeout=2.0)
            except Exception:
                try:
                    proc.kill()
                    proc.wait()
                except Exception:
                    pass
        if saved_term is not None:
            try:
                termios.tcsetattr(0, termios.TCSADRAIN, saved_term)
            except termios.error:
                pass
        if saved_win is not None:
            restore_win32_console(saved_win)


def main() -> int:
    args = sys.argv[1:]
    if len(args) >= 4 and args[0] == "--wsl-relay":
        return run_wsl_relay(args[1], args[2], args[3:])
    pipe_mode = False
    if args and args[0] == "--pipe":
        pipe_mode = True
        args = args[1:]
    if len(args) < 1:
        sys.stderr.write(
            "usage: win_serial_bridge.py [--pipe | --wsl-relay <win_py> <bridge_win>] <qemu-cmd> [args...]\n"
        )
        return 2
    return run_win_tcp_bridge(args, pipe_mode)


if __name__ == "__main__":
    raise SystemExit(main())
## this linter always adds a newline at the end for whatever
## reason?
