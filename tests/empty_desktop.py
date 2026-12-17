"""Exercise empty-session onboarding and Recent on a private desktop; setup as for fit_capture.py."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from fit_desktop import client_pixels, run_private, save_prompt_visible
from session_lifecycle import (api, click, dpi, drop, owned_picker, pick_path, post, private_copy, rect, send, size_client,
                               title, u, visible, wait, window, window_rect)


def check_frame(h, pid):
    client, outer = W.RECT(), W.RECT()
    origin = W.POINT()
    scale = dpi(h) / 96
    screen = api(u, 'ClientToScreen', W.BOOL, W.HWND, C.POINTER(W.POINT))
    zoomed = api(u, 'IsZoomed', W.BOOL, W.HWND)
    metric = api(u, 'GetSystemMetricsForDpi', C.c_int, C.c_int, W.UINT)
    border = metric(32, dpi(h)) + metric(92, dpi(h))  # SM_CXFRAME + SM_CXPADDEDBORDER

    def bounds(maximized):
        assert rect(h, C.byref(client)) and window_rect(h, C.byref(outer))
        origin.x = origin.y = 0
        assert screen(h, C.byref(origin))
        assert origin.x - outer.left == outer.right - origin.x - client.right == border
        assert outer.bottom - origin.y - client.bottom == border
        assert origin.y - outer.top == (border if maximized else 0)
        if not maximized:
            assert (client.right, client.bottom) == (round(1024*scale), round(680*scale))

    def hit(x, y, expected):
        pt = ((origin.x + x) & 65535) | (((origin.y + y) & 65535) << 16)
        result = C.c_size_t()
        assert send(h, 0x84, 0, pt, 2, 2000, C.byref(result))  # WM_NCHITTEST
        assert result.value == expected, (x, y, expected, result.value)
        return pt

    bounds(False)
    for y, row in [(1, (13, 12, 14)), (100, (10, 1, 11)), (client.bottom + 1, (16, 15, 17))]:
        for x, code in zip((-1, 500, client.right + 1), row):
            hit(x, y, code)
    cy = round(22*scale)
    hit(round(856*scale), cy, 1)  # Welcome help
    drag = hit(round(600*scale), cy, 2)
    assert post(h, 0xa4, 2, drag) and post(h, 0xa5, 2, drag)  # Right click on HTCAPTION
    popup = wait(lambda: window(pid, '#32768'), 'caption system menu')
    menu = W.HMENU()
    assert send(popup, 0x1e1, 0, 0, 2, 1000, C.byref(menu))  # MN_GETHMENU
    get_state = api(u, 'GetMenuState', W.UINT, W.HMENU, W.UINT, W.UINT)
    for command in (0xf000, 0xf010, 0xf020, 0xf030, 0xf060, 0xf120):
        assert get_state(menu, command, 0) != 0xffffffff
    assert post(h, 0x100, 27, 1)
    wait(lambda: not visible(popup), 'dismiss system menu')
    assert post(h, 0x112, 0xf100, 32)  # SC_KEYMENU, Space
    popup = wait(lambda: window(pid, '#32768'), 'keyboard system menu')
    assert post(h, 0x100, 27, 1)
    wait(lambda: not visible(popup), 'dismiss keyboard system menu')
    cx = client.right - round(115*scale)
    minimize = hit(cx, cy, 8)
    iconic = api(u, 'IsIconic', W.BOOL, W.HWND)
    assert post(h, 0xa1, 8, minimize) and post(h, 0x202, 0, cx | (cy << 16))
    wait(lambda: iconic(h), 'minimize')
    assert post(h, 0x112, 0xf120, 0)
    wait(lambda: not iconic(h), 'restore from minimized')
    assert send(h, 0, 0, 0, 2, 2000, None)
    bounds(False)
    close = hit(client.right - round(23*scale), cy, 20)
    assert post(h, 0xa1, 20, close) and post(h, 0x202, 0, 100 | (100 << 16))
    for maximize in (True, False):
        cx = client.right - round(69*scale)
        pt = hit(cx, cy, 9)
        assert post(h, 0xa1, 9, pt) and post(h, 0x202, 0, cx | (cy << 16))
        wait(lambda: bool(zoomed(h)) == maximize, 'maximize or restore')
        assert send(h, 0, 0, 0, 2, 2000, None)
        bounds(maximize)
        if maximize:
            hit(client.right - 1, 0, 20)
    for maximize in (True, False):
        assert post(h, 0xa3, 2, hit(round(600*scale), cy, 2))  # WM_NCLBUTTONDBLCLK
        wait(lambda: bool(zoomed(h)) == maximize, 'double click on caption')
        assert send(h, 0, 0, 0, 2, 2000, None)
        bounds(maximize)
    print('PASS: frame insets, eight resize hits, system menu, cancelled Close, minimize, maximize/restore and double click')
    return close


def exercise(root, binary):
    exe, env = private_copy(root, binary)
    session = root / 'empty.paramex'
    seed = '{ "version": 2, "cohorts": [] }'
    session.write_text(seed)
    recent = root / 'local' / 'ParamEx' / 'recent.json'
    recent.parent.mkdir(parents=True)
    sentinel = json.dumps([str(root / 'missing.paramex')]).encode()
    recent.write_bytes(sentinel)
    result = subprocess.run([exe, '--extract', session, '--out', root / 'bundle'], env=env, capture_output=True, timeout=20)
    assert recent.read_bytes() == sentinel, 'headless extraction touched recent sessions'
    assert result.returncode == 2 and result.stderr.strip() == b'No measurements in this session.'
    copy = root / 'empty copy.paramex'
    folder = root / 'inputs'
    folder.mkdir()
    csv = folder / 'Transfer.csv'
    csv.write_text('VG,ID\n0,1e-10\n1,2e-9\n2,4e-8\n3,8e-7\n')
    standalone = root / 'Standalone.csv'
    standalone.write_bytes(csv.read_bytes())
    ignored = root / 'Ignored.csv'
    ignored.write_bytes(csv.read_bytes())

    def replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'owned Studio on private desktop')
        wait(lambda: session.name in title(h), 'empty document opened')
        size_client(h, 1024, 680)
        close = check_frame(h, pid)
        click(h, 52, 22)
        click(h, 96, 55)
        wait(lambda: session.read_text() != seed, 'ordinary Save did not rewrite the empty named session')
        assert not json.loads(session.read_text())['cohorts'] and not window(pid, '#32770')
        print('PASS: Save rewrote the empty named document without a picker')
        click(h, 52, 22)
        click(h, 96, 81)
        pick_path(owned_picker(pid, h, 'Save ParamEx Session'), copy)
        wait(lambda: copy.name in title(h), 'empty copy became current')
        assert copy.read_bytes() == session.read_bytes()
        get_item = api(u, 'GetDlgItem', W.HWND, W.HWND, C.c_int)
        for x, files in ((752, True), (516, False), (752, True), (516, False)):
            click(h, x, 323)  # The centered action row stays fixed when history or notices change.
            picker = owned_picker(pid, h, 'Open Measurement Files' if files else 'Open Measurement Folder')
            # Only the files/session picker has a file-type combo box (cmb1).
            assert bool(get_item(picker, 1136)) == files, (x, title(picker))
            assert post(picker, 0x111, 2, 0)
            wait(lambda: not visible(picker), 'picker did not cancel')
        print('PASS: hero buttons opened distinct files/session and folder pickers in one click')
        click(h, 100, 176)  # Open the second recent session, moving it to the top.
        wait(lambda: session.name in title(h), 'recent row opened original session')
        click(h, 100, 176)
        wait(lambda: copy.name in title(h), 'recent row reopened the copy')
        assert recent.read_bytes() == sentinel
        print('PASS: recent rows reopened both sessions; portable and headless modes left recent.json unchanged')
        drop(h, folder, standalone)
        wait(lambda: title(h).startswith('• '), 'mixed file and folder import dirtied the empty copy')
        assert post(h, 0xa1, 20, close) and post(h, 0xa2, 20, close)
        prompt = lambda: save_prompt_visible(h)
        wait(prompt, 'unsaved Close card')
        assert not window(pid, '#32770'), 'save confirmation opened a native dialog'
        assert send(h, 0x10, 0, 0, 2, 1000, None) and prompt(), 'repeated Close dismissed confirmation'
        drop(h, ignored)
        click(h, 476, 377)  # Cancel on the card, rather than a native dialog command.
        wait(lambda: not prompt(), 'Cancel did not dismiss the card')
        print('PASS: in-app Close card stayed open on repeated Close and ignored a file drop')
        assert title(h).startswith('• ') and copy.read_bytes() == session.read_bytes()
        click(h, 195, 23)
        click(h, 190, 55)
        wait(lambda: not title(h).startswith('• '), 'appended document saved')
        saved_paths = [(root / source['path']).resolve() for cohort in json.loads(copy.read_text())['cohorts']
                       for substrate in cohort['substrates'] for device in substrate['devices']
                       for source in device['files']]
        assert sorted(saved_paths) == sorted([csv, standalone]) and not json.loads(session.read_text())['cohorts']
        print('PASS: Save As made an empty copy; mixed drop imported both paths into that copy only')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean exit')

    theme = recent.with_name('theme.txt')
    protected = int(os.environ['QA_DAEMON_PID'])
    run_private(exe, session, env, replay, protected)
    assert not theme.exists()

    # A temporary build tree runs non-portable without installing or registering Studio.
    (root / 'build').mkdir()
    (root / 'build' / 'build-cpp.ps1').touch()
    (root / 'dist').mkdir()
    build_exe = root / 'dist' / exe.name
    shutil.copyfile(exe, build_exe)
    (build_exe.parent / 'ParamEx.exe.update-lock').touch()
    remove = root / 'Remove me.paramex'
    stale = root / 'Moved 測定.paramex'
    for path in (remove, stale):
        path.write_text(seed)
    recent.write_text(json.dumps([str(remove), str(stale), str(root / 'missing.paramex')]), encoding='utf-8')

    def recent_is(*paths):
        try:
            actual = [Path(p) for p in json.loads(recent.read_text(encoding='utf-8'))]
        except (OSError, json.JSONDecodeError):
            return False
        return actual == list(paths)

    def recent_replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'non-portable Studio on private desktop')
        wait(lambda: session.name in title(h) and recent_is(session, remove, stale), 'startup pruned the missing path')
        scale, (width, height) = size_client(h, 1024, 680)

        def color(x, y):
            with client_pixels(h, (width, height)) as pixel:
                return pixel(round(x * scale), round(y * scale))

        x, y = 222, 176  # Remove button on the second row.
        # The workbench test verifies hover paint; this private desktop doesn't own the system cursor.
        pt = round(x * scale) | (round(y * scale) << 16)
        assert post(h, 0x200, 0, pt)
        click(h, x, y)
        wait(lambda: recent_is(session, stale), 'Recent × did not persist removal')
        assert remove.exists() and session.name in title(h) and not window(pid, '#32770')
        print('PASS: hover × removed the Recent row without opening or deleting its session')
        stale.rename(stale.with_suffix('.moved'))

        def notice_pixels():
            with client_pixels(h, (width, height)) as pixel:
                return [pixel(round(px * scale), round(py * scale))
                        for px in range(500, 770, 3) for py in (588, 590, 592)]

        wait(lambda: color(416, 590) == 0xf7f0e7, 'session-open notice below shortcuts')
        before = notice_pixels()
        click(h, 100, 176)  # The stale row is now the second of two rows.
        wait(lambda: recent_is(session), 'clicking the moved session did not prune recent.json')
        wait(lambda: color(416, 590) == 0xf7f0e7 and notice_pixels() != before,
             'missing-session notice did not replace the session-open notice')
        assert session.name in title(h) and not window(pid, '#32770')
        print('PASS: clicking a moved Unicode session pruned recent.json and displayed the empty-state notice')
        assert send(h, 0x100, ord('T'), 1, 2, 2000, None)
        assert theme.read_text() == 'dark'
        assert post(h, 0x10, 0, 0)
        wait(exited, 'non-portable Studio exited')

    run_private(build_exe, session, env, recent_replay, protected, portable=False)

    def restored(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'restored Studio')
        scale, size = size_client(h, 1024, 680)
        def dark_canvas():
            with client_pixels(h, size) as pixel:
                return pixel(round(300 * scale), round(320 * scale)) == 0x251913
        wait(dark_canvas, 'dark canvas after relaunch')
        assert send(h, 0x100, ord('T'), 1, 2, 2000, None)
        assert theme.read_text() == 'light'
        assert post(h, 0x10, 0, 0)
        wait(exited, 'restored Studio exited')
        print('PASS: theme persisted across launches and switched back to light')

    run_private(build_exe, session, env, restored, protected, portable=False)
    assert not recent.with_name('window.json').exists()


if __name__ == '__main__':
    if not __debug__:
        sys.exit('Assertions required')
    with tempfile.TemporaryDirectory(prefix='ParamEx empty ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
