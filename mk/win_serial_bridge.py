## win_serial_bridge.py
## last updated: 30/11/2026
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


def pfp() -> int:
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


def main() -> int:
    args = sys.argv[1:]
    force_tty = False
    if args and args[0] == "--tty":
        force_tty = True
        args = args[1:]
    if len(args) < 1:
        sys.stderr.write("usage: win_serial_bridge.py [--tty] <qemu-cmd> [args...]\n")
        return 2
    port = pfp()
    cmd = prepare_qemu_args(args, port)
    is_tty = force_tty or (HAS_TERMIOS and os.isatty(0))
    saved_term = None
    if HAS_TERMIOS and os.isatty(0):
        try:
            saved_term = termios.tcgetattr(0)
            tty.setraw(0)
        except termios.error:
            saved_term = None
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
                    view = memoryview(data)
                    off = 0
                    while off < len(view):
                        n = os.write(1, view[off:])
                        if n <= 0:
                            break
                        off += n
            except OSError:
                pass
            finally:
                stop_evt.set()

        def stdin_to_sock():
            saw_ctrl_a = False
            try:
                while not stop_evt.is_set():
                    data = os.read(0, 4096)
                    if not data:
                        if is_tty:
                            stop_evt.set()
                            try:
                                proc.terminate()
                            except Exception:
                                pass
                        break
                    if not is_tty:
                        sock.sendall(data)
                        continue
                    out = bytearray()
                    for b in data:
                        if saw_ctrl_a:
                            saw_ctrl_a = False
                            if b in (ord("x"), ord("X")):
                                if out:
                                    sock.sendall(bytes(out))
                                stop_evt.set()
                                try:
                                    proc.terminate()
                                except Exception:
                                    pass
                                return
                            if b == 0x01:
                                out.append(0x01)
                            else:
                                out.append(0x01)
                                out.append(b)
                        elif b == 0x01:
                            saw_ctrl_a = True
                        else:
                            out.append(b)
                    if out:
                        sock.sendall(bytes(out))
            except OSError:
                pass

        t_out = threading.Thread(target=sock_to_stdout, daemon=True)
        t_in = threading.Thread(target=stdin_to_sock, daemon=True)
        t_out.start()
        t_in.start()
        while not stop_evt.is_set():
            rc = proc.poll()
            if rc is not None:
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


if __name__ == "__main__":
    raise SystemExit(main())

## end
