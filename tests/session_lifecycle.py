"""Replay the session lifecycle on a private desktop; setup as for fit_capture.py."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import time

u = C.WinDLL('user32', use_last_error=True)
k = C.WinDLL('kernel32', use_last_error=True)


def api(dll, name, result, *args):
    fn = getattr(dll, name)
    fn.restype, fn.argtypes = result, args
    return fn


H, U, B = W.HWND, W.UINT, W.BOOL
post = api(u, 'PostMessageW', B, H, U, W.WPARAM, W.LPARAM)
send = api(u, 'SendMessageTimeoutW', W.LPARAM, H, U, W.WPARAM, W.LPARAM, U, U, C.c_void_p)
find = api(u, 'FindWindowExW', H, H, H, W.LPCWSTR, W.LPCWSTR)
owner = api(u, 'GetWindowThreadProcessId', U, H, C.POINTER(U))
text = api(u, 'GetWindowTextW', C.c_int, H, W.LPWSTR, C.c_int)
visible = api(u, 'IsWindowVisible', B, H)
dpi = api(u, 'GetDpiForWindow', U, H)
rect = api(u, 'GetClientRect', B, H, C.POINTER(W.RECT))
window_rect = api(u, 'GetWindowRect', B, H, C.POINTER(W.RECT))
position = api(u, 'SetWindowPos', B, H, H, C.c_int, C.c_int, C.c_int, C.c_int, U)
api(u, 'SetProcessDpiAwarenessContext', B, C.c_void_p)(-4)


def wait(check, label):
    until = time.monotonic() + 8
    while time.monotonic() < until:
        if value := check():
            return value
        time.sleep(.025)
    raise AssertionError(label)


def window(pid, cls):
    h = None
    while h := find(None, h, cls, None):
        p = U()
        owner(h, C.byref(p))
        if p.value == pid and visible(h):
            return h


def title(h):
    buf = C.create_unicode_buffer(1024)
    text(h, buf, len(buf))
    return buf.value


def click(h, x, y):
    scale = dpi(h) / 96
    pt = round(x * scale) | (round(y * scale) << 16)
    assert post(h, 0x201, 1, pt) and post(h, 0x202, 0, pt)


def owned_picker(pid, studio, caption):
    dialog = wait(lambda: window(pid, '#32770'), caption)
    assert title(dialog) == caption, title(dialog)
    assert api(u, 'GetWindow', H, H, U)(dialog, 4) == studio  # GW_OWNER
    assert not api(u, 'IsWindowEnabled', B, H)(studio)
    bounds = W.RECT()
    assert window_rect(dialog, C.byref(bounds))
    width, height = bounds.right - bounds.left, bounds.bottom - bounds.top
    assert width > 0 and height > 0
    print(f'PASS: owned {caption} at {dpi(dialog)} DPI, {width} x {height} px')
    return dialog


def pick_path(dialog, path):
    descendants = C.WINFUNCTYPE(B, H, W.LPARAM)
    fields = []

    @descendants
    def collect(widget, _):
        name = C.create_unicode_buffer(64)
        u.GetClassNameW(H(widget), name, len(name))
        if name.value == 'Edit' and visible(widget) and u.GetDlgCtrlID(H(widget)) in (1001, 1148, 1152):
            fields.append(widget)
        return True

    api(u, 'EnumChildWindows', B, H, descendants, W.LPARAM)(dialog, collect, 0)
    filename = C.create_unicode_buffer(str(path))
    assert fields and send(fields[0], 0xC, 0, C.addressof(filename), 2, 1000, None)
    assert post(dialog, 0x111, 1, 0)
    wait(lambda: not visible(dialog), 'picker did not accept filename')


def drop(h, *paths):
    assert paths
    payload = struct.pack('<IiiII', 20, 0, 0, 0, 1) + ('\0'.join(map(str, paths)) + '\0\0').encode('utf-16-le')
    block = api(k, 'GlobalAlloc', H, U, C.c_size_t)(0x42, len(payload))
    ptr = api(k, 'GlobalLock', C.c_void_p, H)(block)
    assert ptr
    C.memmove(ptr, payload, len(payload))
    api(k, 'GlobalUnlock', B, H)(block)
    assert post(h, 0x233, block, 0)


def private_copy(root, binary):
    exe = root / 'ParamEx.exe'
    shutil.copyfile(binary, exe)
    (root / 'ParamEx.exe.update-lock').touch()
    env = dict(os.environ, LOCALAPPDATA=str(root / 'local'), APPDATA=str(root / 'profile'),
               TEMP=str(root), TMP=str(root), PARAMEX_TEST_MODE='1')
    return exe, env


def size_client(hwnd, width, height, *, move=True):
    # Convert DIPs to pixels and retain the current non-client frame.
    outer, client = W.RECT(), W.RECT()
    assert window_rect(hwnd, C.byref(outer)) and rect(hwnd, C.byref(client))
    scale = dpi(hwnd) / 96
    w, h = round(width * scale), round(height * scale)
    assert position(hwnd, None, 8, 8, w + outer.right - outer.left - client.right,
                    h + outer.bottom - outer.top - client.bottom, 0x14 if move else 0x16)
    return scale, (w, h)


def exercise(root, binary):
    from fit_desktop import run_private, save_prompt_visible, search_at_top

    exe, env = private_copy(root, binary)
    csv = root / 'Transfer.csv'
    csv.write_text('VG,ID\n0,1e-10\n1,2e-9\n2,4e-8\n3,8e-7\n')
    device = {'name': 'D', 'geometry': {'widthUm': 200}, 'files': [{'path': csv.name}]}
    first = root / 'first.paramex'
    first.write_text(json.dumps({'version': 2, 'cohorts': [{'name': 'C', 'substrates': [
        {'name': 'S', 'devices': [device]}]}]}))
    second = root / 'second.paramex'
    shutil.copyfile(first, second)
    bad = root / 'invalid.paramex'
    bad.write_text('{incomplete')

    def replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'private Studio')
        def named(path, dirty=False):
            wait(lambda: title(h) == ('• ' if dirty else '') + path.name + ' — ParamEx', f'title: {path.name}, dirty={dirty}')
        named(first)
        size_client(h, 1024, 680, move=False)

        wait(lambda: search_at_top(h), 'saved FET document opened with search at the top')

        def clear_lot():
            click(h, 85, 656)
            click(h, 85, 624)

        def width(value=None):
            # The inspector is an overlay at the minimum client width.
            assert post(h, 0x100, 0xdd, 1)  # ]
            def open_editor():
                e = find(h, None, 'Edit', None)
                if not e:
                    click(h, 880, 100)  # The worker may still have the workspace read-only.
                return e
            e = wait(open_editor, 'geometry editor')
            buf = C.create_unicode_buffer(256)
            assert send(e, 0xD, len(buf), C.addressof(buf), 2, 1000, None)
            if value is not None:
                new = C.create_unicode_buffer(str(value))
                assert send(e, 0xC, 0, C.addressof(new), 2, 1000, None)
            assert post(e, 0x100, 13 if value is not None else 27, 1)
            wait(lambda: not find(h, None, 'Edit', None), 'editor dismissed')
            assert post(h, 0x100, 0xdd, 1)
            return float(buf.value)

        def answer(choice, close_while_saving=False):
            wait(lambda: save_prompt_visible(h), f'save card appeared before {choice}')
            assert not window(pid, '#32770'), 'unexpected native dialog for save confirmation'
            if choice in ('escape', 'enter'):
                assert post(h, 0x100, 27 if choice == 'escape' else 13, 1)
            else:
                click(h, {'backdrop': 40, 'discard': 563, 'save': 650}[choice], 377)
            if close_while_saving:
                assert post(h, 0x10, 0, 0)
            wait(lambda: not save_prompt_visible(h), f'{choice} dismissed the card')

        # Opening even a noncanonical saved document is clean. No prompt.
        drop(h, second)
        named(second)
        assert width(321.5) == 200
        named(second, True)
        assert width(200) == 321.5
        named(second)
        assert width(321.5) == 200
        named(second, True)
        print('PASS: edited width marks the saved session; restoring the original width clears the mark')
        drop(h, bad)
        assert width() == 321.5
        named(second, True)
        # The actual Open picker uses the same replacement gate as drop.
        unsupported = root / 'future.paramex'
        unsupported.write_text('{"version":99,"cohorts":[]}')
        click(h, 85, 656)
        click(h, 85, 575)
        dlg = owned_picker(pid, h, 'Open Measurement Files')
        pick_path(dlg, unsupported)
        assert width() == 321.5
        named(second, True)
        print('PASS: malformed drop and unsupported Open preserve second.paramex and W=321.5')
        # Cancel each destructive command, including validated replacement.
        for request, choice in ((lambda: clear_lot(), 'escape'), (lambda: post(h, 0x10, 0, 0), 'backdrop'),
                                (lambda: drop(h, first), 'escape')):
            request()
            answer(choice)
            named(second, True)
            assert width() == 321.5
        print('PASS: Escape and backdrop veto Clear, Close and validated replacement')
        # The existing document is locked against replacement: a failed save must veto Clear.
        with second.open('rb'):
            clear_lot()
            answer('save', close_while_saving=True)
            assert width() == 321.5
        named(second, True)
        print('PASS: failed locked-file Save vetoes Clear and a concurrent Close')
        drop(h, first)
        answer('enter')
        named(first)
        assert json.loads(second.read_text())['cohorts'][0]['substrates'][0]['devices'][0]['geometry']['widthUm'] == 321.5
        print('PASS: save-then-replace writes W=321.5 to second.paramex before opening first.paramex')
        # Start an append and request Close before the worker completes.
        more = root / 'extra.csv'
        shutil.copyfile(csv, more)
        drop(h, more)
        assert post(h, 0x10, 0, 0)
        named(first, True)
        assert post(h, 0x100, 27, 1)  # Cancel if Close arrived after the append completed.
        clear_lot()
        answer('discard')
        wait(lambda: title(h) == 'ParamEx', 'discard applied Clear')
        print('PASS: Close during append does not lose the import; Discard then clears it')
        # A new import has no save destination. Cancelling its Save picker vetoes Close.
        drop(h, csv)
        wait(lambda: title(h) == '• Unsaved — ParamEx', 'new import is unsaved')
        assert post(h, 0x10, 0, 0)
        answer('enter')
        picker = owned_picker(pid, h, 'Save ParamEx Session')
        assert post(picker, 0x111, 2, 0)
        wait(lambda: not visible(picker), 'picker cancelled')
        assert title(h).startswith('• ') and not exited()
        drop(h, second)
        answer('discard')
        named(second)
        assert width(432.5) == 321.5
        named(second, True)
        drop(h, second)
        answer('enter')
        named(second)
        assert width() == 432.5  # The validated pre-save snapshot must not replace the just-saved data.
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean Close')
        print('PASS: cancelled Save picker keeps unsaved import; Discard replaces; Save to the same path retains edits')

    run_private(exe, first, env, replay, int(os.environ['QA_DAEMON_PID']))


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ParamEx lifecycle ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
    print('PASS: Studio session lifecycle')
