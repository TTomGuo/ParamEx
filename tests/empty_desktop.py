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

from fit_desktop import active_dataset, client_pixels, run_private, save_prompt_visible
from session_lifecycle import (api, click, dpi, drop, pick_path, position, post, rect, send, title, u, visible, wait,
                               window, window_rect)


def exercise(root, binary):
    exe = root / 'ParamEx.exe'
    shutil.copyfile(binary, exe)
    (root / 'ParamEx.exe.update-lock').touch()
    session = root / 'empty.paramex'
    seed = '{ "version": 2, "cohorts": [] }'
    session.write_text(seed)
    env = dict(os.environ, LOCALAPPDATA=str(root / 'local'), APPDATA=str(root / 'profile'), TEMP=str(root), TMP=str(root))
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
        r, c = W.RECT(), W.RECT()
        assert window_rect(h, C.byref(r)) and rect(h, C.byref(c))
        scale = dpi(h) / 96
        assert position(h, None, 8, 8, round(1024*scale)+r.right-r.left-c.right,
                        round(680*scale)+r.bottom-r.top-c.bottom, 0x14)
        wait(lambda: active_dataset(h) == 'I–V', 'empty I–V workspace')
        click(h, 554, 24)
        wait(lambda: active_dataset(h) == 'TLM', 'empty TLM workspace')
        click(h, 470, 24)
        wait(lambda: active_dataset(h) == 'I–V', 'return to empty I–V workspace')
        click(h, 876, 24)
        click(h, 850, 57)
        wait(lambda: session.read_text() != seed, 'ordinary Save did not rewrite the empty named session')
        assert not json.loads(session.read_text())['cohorts'] and not window(pid, '#32770')
        print('PASS: Save rewrote the empty named document without a picker')
        click(h, 876, 24)
        click(h, 850, 82)
        pick_path(wait(lambda: window(pid, '#32770'), 'Save As picker'), copy)
        wait(lambda: copy.name in title(h), 'empty copy became current')
        assert copy.read_bytes() == session.read_bytes()
        get_item = api(u, 'GetDlgItem', W.HWND, W.HWND, C.c_int)
        for x, files in ((455, True), (565, False)):
            click(h, x, 360)  # Two recent sessions beneath the centered card.
            picker = wait(lambda: window(pid, '#32770'), f'hero button at x={x} did not open a picker')
            # Only the files/session picker has a file-type combo box (cmb1).
            assert bool(get_item(picker, 1136)) == files, (x, title(picker))
            assert post(picker, 0x111, 2, 0)
            wait(lambda: not visible(picker), 'picker did not cancel')
        print('PASS: hero buttons opened distinct files/session and folder pickers in one click')
        click(h, 390, 480)  # Open the second recent session, moving it to the top.
        wait(lambda: session.name in title(h), 'recent row opened original session')
        click(h, 390, 480)
        wait(lambda: copy.name in title(h), 'recent row reopened the copy')
        assert recent.read_bytes() == sentinel
        print('PASS: recent rows reopened both sessions; portable and headless modes left recent.json unchanged')
        drop(h, folder, standalone)
        wait(lambda: '*' in title(h), 'mixed file and folder import dirtied the empty copy')
        assert post(h, 0x10, 0, 0)
        prompt = lambda: save_prompt_visible(h)
        wait(prompt, 'unsaved Close card')
        assert not window(pid, '#32770'), 'save confirmation opened a native dialog'
        assert send(h, 0x10, 0, 0, 2, 1000, None) and prompt(), 'repeated Close dismissed confirmation'
        drop(h, ignored)
        click(h, 476, 377)  # Cancel on the card, rather than a native dialog command.
        wait(lambda: not prompt(), 'Cancel did not dismiss the card')
        print('PASS: in-app Close card stayed open on repeated Close and ignored a file drop')
        assert '*' in title(h) and copy.read_bytes() == session.read_bytes()
        click(h, 876, 24)
        click(h, 850, 57)
        wait(lambda: '*' not in title(h), 'appended document saved')
        saved_paths = [(root / source['path']).resolve() for cohort in json.loads(copy.read_text())['cohorts']
                       for substrate in cohort['substrates'] for device in substrate['devices']
                       for source in device['files']]
        assert sorted(saved_paths) == sorted([csv, standalone]) and not json.loads(session.read_text())['cohorts']
        print('PASS: Save As made an empty copy; mixed drop imported both paths into that copy only')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean exit')

    protected = int(os.environ['QA_DAEMON_PID'])
    run_private(exe, session, env, replay, protected)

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
        r, c = W.RECT(), W.RECT()
        assert window_rect(h, C.byref(r)) and rect(h, C.byref(c))
        scale = dpi(h) / 96
        width, height = round(1024*scale), round(680*scale)
        assert position(h, None, 8, 8, width+r.right-r.left-c.right, height+r.bottom-r.top-c.bottom, 0x14)

        def color(x, y):
            with client_pixels(h, (width, height)) as pixel:
                return pixel(round(x * scale), round(y * scale))

        x, y = 724, 465  # Right-edge slot of the second of three centered rows.
        # The workbench test verifies hover paint; this private desktop doesn't own the system cursor.
        pt = round(x * scale) | (round(y * scale) << 16)
        assert post(h, 0x200, 0, pt)
        click(h, x, y)
        wait(lambda: recent_is(session, stale), 'Recent × did not persist removal')
        assert remove.exists() and session.name in title(h) and not window(pid, '#32770')
        print('PASS: hover × removed the Recent row without opening or deleting its session')
        stale.rename(stale.with_suffix('.moved'))
        assert color(298, 504) == 0xffffff, 'status sample was not blank before clicking the stale row'
        click(h, 390, 480)  # The stale row is now the second of two rows.
        wait(lambda: recent_is(session), 'clicking the moved session did not prune recent.json')
        wait(lambda: color(298, 504) == 0xf5f2ed, 'missing-session notice did not appear below Recent')
        assert session.name in title(h) and not window(pid, '#32770')
        print('PASS: clicking a moved Unicode session pruned recent.json and displayed the empty-state notice')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'non-portable Studio exited')

    run_private(build_exe, session, env, recent_replay, protected, portable=False)


if __name__ == '__main__':
    if not __debug__:
        sys.exit('Assertions required')
    with tempfile.TemporaryDirectory(prefix='ParamEx empty ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
