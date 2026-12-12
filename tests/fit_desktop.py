"""Win32 setup and readback for the fit capture regression (no desktop switch)."""
import ctypes as C
from ctypes import wintypes as W
from concurrent.futures import Future
from contextlib import contextmanager
import subprocess
from threading import Thread
import uuid

from session_lifecycle import B, H, U, api, dpi, k, rect, u


# subprocess.STARTUPINFO does not expose lpDesktop. Specify it at creation,
# before Studio can create a window on the operator's input desktop.
class StartupInfo(C.Structure):
    _fields_ = [('cb', U), ('reserved', W.LPWSTR), ('desktop', W.LPWSTR), ('title', W.LPWSTR),
                ('dimensionsAndFlags', U * 8), ('show', W.WORD), ('reservedBytes', W.WORD),
                ('reservedPtr', C.c_void_p), ('stdHandles', H * 3)]


class ProcessInfo(C.Structure):
    _fields_ = [('process', H), ('thread', H), ('pid', U), ('tid', U)]


def checked(value):
    if not value:
        raise C.WinError(C.get_last_error())
    return value


def run_private(exe, session, env, replay, protected_pid, *, portable=True):
    name = 'ParamEx-fit-' + uuid.uuid4().hex
    desk = api(u, 'CreateDesktopW', H, W.LPCWSTR, W.LPCWSTR, C.c_void_p, U, U, C.c_void_p)(
        name, None, None, 0, 0x1ff, None)
    if not desk:
        raise OSError('Private desktop unavailable') from C.WinError(C.get_last_error())
    child = ProcessInfo()
    close = api(k, 'CloseHandle', B, H)
    wait_exit = api(k, 'WaitForSingleObject', U, H, U)
    worker = None
    try:
        startup = StartupInfo(cb=C.sizeof(StartupInfo), desktop=name)
        args = [exe, '--portable', session] if portable else [exe, session]
        command = C.create_unicode_buffer(subprocess.list2cmdline(args))
        block = '\0'.join(f'{key}={env[key]}' for key in sorted(env, key=str.upper)) + '\0\0'
        checked(api(k, 'CreateProcessW', B, W.LPCWSTR, W.LPWSTR, C.c_void_p, C.c_void_p, B, U,
                    W.LPCWSTR, W.LPCWSTR, C.POINTER(StartupInfo), C.POINTER(ProcessInfo))(
            str(exe), command, None, None, False, 0x400, block, str(exe.parent), C.byref(startup), C.byref(child)))
        close(child.thread)
        result = Future()

        def on_desktop():
            try:
                checked(api(u, 'SetThreadDesktop', B, H)(desk))
                replay(child.pid, lambda: wait_exit(child.process, 0) == 0)
                code = U()
                checked(api(k, 'GetExitCodeProcess', B, H, C.POINTER(U))(child.process, C.byref(code)))
                assert code.value == 0, f'Studio exit {code.value}'
            except BaseException as error:
                result.set_exception(error)
            else:
                result.set_result(None)

        # PrintWindow is synchronous; bound even a hung paint on the owned HWND.
        worker = Thread(target=on_desktop, daemon=True)
        worker.start()
        result.result(timeout=60)
    except BaseException as original:
        if child.process and wait_exit(child.process, 0) == 258:  # WAIT_TIMEOUT: still running
            try:
                if child.pid == protected_pid:
                    raise RuntimeError('Protected PID; refusing termination')
                checked(api(k, 'TerminateProcess', B, H, U)(child.process, 1))
                assert wait_exit(child.process, 5000) == 0, 'owned child termination timed out'
            except Exception as cleanup:
                original.add_note(f'Cleanup: {cleanup}')
        raise
    finally:
        if worker and worker.is_alive():
            worker.join(timeout=1)
        if child.process:
            close(child.process)
        api(u, 'CloseDesktop', B, H)(desk)


@contextmanager
def client_pixels(h, client):
    # GetDC/screen grabs cannot read DirectComposition on a non-input desktop.
    # Print only the Studio client into a memory DC (PW_CLIENTONLY | PW_RENDERFULLCONTENT).
    g = C.WinDLL('gdi32', use_last_error=True)
    dc = checked(api(u, 'GetDC', H, H)(h))
    mem = bitmap = old = None
    try:
        mem = checked(api(g, 'CreateCompatibleDC', H, H)(dc))
        bitmap = checked(api(g, 'CreateCompatibleBitmap', H, H, C.c_int, C.c_int)(dc, *client))
        select = api(g, 'SelectObject', H, H, H)
        old = checked(select(mem, bitmap))
        checked(api(u, 'PrintWindow', B, H, H, U)(h, mem, 3))
        pixel = api(g, 'GetPixel', U, H, C.c_int, C.c_int)
        yield lambda x, y: pixel(mem, x, y)
    finally:
        if old:
            select(mem, old)
        if bitmap:
            api(g, 'DeleteObject', B, H)(bitmap)
        if mem:
            api(g, 'DeleteDC', B, H)(mem)
        api(u, 'ReleaseDC', C.c_int, H, H)(h, dc)


def active_dataset(h):
    client = W.RECT()
    assert rect(h, C.byref(client))
    scale = dpi(h) / 96
    with client_pixels(h, (client.right, client.bottom)) as pixel:
        # Sample the blue pill above its label, including the wider empty document rail.
        for dataset, x in [('I–V', 46), ('TLM', 210)]:
            if pixel(round(x * scale), round(60 * scale)) == 0xff3c00:
                return dataset


def save_prompt_visible(h):
    client = W.RECT()
    assert rect(h, C.byref(client))
    scale = dpi(h) / 96
    cx, cy = client.right / 2, client.bottom / 2
    with client_pixels(h, (client.right, client.bottom)) as pixel:
        # Sample the blank white card and the primary button above its label.
        return (pixel(round(cx - 160*scale), round(cy + 18*scale)) == 0xffffff and
                pixel(round(cx + 130*scale), round(cy + 27*scale)) in (0xff3c00, 0xa42300))


def fit_limits(h, scale, client):
    with client_pixels(h, client) as pixel:
        def blue(x, y):
            rgb = pixel(x, round(y * scale))
            b = (rgb >> 16) & 255
            return b - (rgb & 255) > 120 and b - ((rgb >> 8) & 255) > 100

        # Three 3-DIP vertical probes separated by > 61 DIP (taller than any
        # floating readout card) and clear of the center grip: a diagonal curve
        # hits 0 probes, a card border hits <= 1, and a true boundary hits >= 2.
        runs = []
        for x in range(round(334 * scale), round(610 * scale)):
            if sum(blue(x, y) and blue(x, y + 3) for y in (188, 294, 362)) >= 2:
                if runs and runs[-1][1] + 1 == x:
                    runs[-1][1] = x
                else:
                    runs.append([x, x])
        if len(runs) == 2:
            return tuple((a + b) / (2 * scale) for a, b in runs)
