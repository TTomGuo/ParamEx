"""Replay Save, Save As and import on a private desktop; setup as for fit_capture.py."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from fit_desktop import run_private
from session_lifecycle import click, dpi, pick_path, position, post, rect, title, visible, wait, window, window_rect


def exercise(root, binary):
    exe = root / 'ParamEx.exe'
    shutil.copyfile(binary, exe)
    (root / 'ParamEx.exe.update-lock').touch()
    session = root / 'empty.paramex'
    seed = '{ "version": 2, "cohorts": [] }'
    session.write_text(seed)
    result = subprocess.run([exe, '--extract', session, '--out', root / 'bundle'], capture_output=True, timeout=20)
    assert result.returncode == 2 and result.stderr.strip() == b'No measurements in this session.'
    copy = root / 'empty copy.paramex'
    csv = root / 'Transfer.csv'
    csv.write_text('VG,ID\n0,1e-10\n1,2e-9\n2,4e-8\n3,8e-7\n')
    env = dict(os.environ, LOCALAPPDATA=str(root / 'local'), APPDATA=str(root / 'profile'), TEMP=str(root), TMP=str(root))

    def replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'owned Studio on private desktop')
        wait(lambda: session.name in title(h), 'empty document opened')
        r, c = W.RECT(), W.RECT()
        assert window_rect(h, C.byref(r)) and rect(h, C.byref(c))
        scale = dpi(h) / 96
        assert position(h, None, 8, 8, round(1024*scale)+r.right-r.left-c.right,
                        round(680*scale)+r.bottom-r.top-c.bottom, 0x14)
        click(h, 876, 24)
        wait(lambda: session.read_text() != seed, 'ordinary Save did not rewrite the empty named session')
        assert not json.loads(session.read_text())['cohorts'] and not window(pid, '#32770')
        print('PASS: Save rewrote the empty named document without a picker')
        click(h, 812, 23)
        click(h, 825, 109)
        pick_path(wait(lambda: window(pid, '#32770'), 'Save As picker'), copy)
        wait(lambda: copy.name in title(h), 'empty copy became current')
        assert copy.read_bytes() == session.read_bytes()
        click(h, 70, 116)
        pick_path(wait(lambda: window(pid, '#32770'), 'empty-state import picker'), csv)
        wait(lambda: '*' in title(h), 'import dirtied the empty copy')
        assert post(h, 0x10, 0, 0)
        decision = wait(lambda: window(pid, '#32770'), 'unsaved Close decision')
        assert post(decision, 0x111, 2, 0)  # IDCANCEL
        wait(lambda: not visible(decision), 'Cancel dismissed the decision')
        assert '*' in title(h) and copy.read_bytes() == session.read_bytes()
        click(h, 876, 24)
        wait(lambda: '*' not in title(h), 'appended document saved')
        device, = json.loads(copy.read_text())['cohorts'][0]['substrates'][0]['devices']
        assert device['files'][0]['path'] == csv.name and not json.loads(session.read_text())['cohorts']
        print('PASS: Save As made an empty copy; empty-state picker imported a measurement into that copy only')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean exit')

    run_private(exe, session, env, replay, int(os.environ['QA_DAEMON_PID']))


if __name__ == '__main__':
    if not __debug__:
        sys.exit('Assertions required')
    with tempfile.TemporaryDirectory(prefix='ParamEx empty ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
