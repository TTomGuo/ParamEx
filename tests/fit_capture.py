"""Windows desktop regression: python tests/fit_capture.py ParamEx.exe (Python 3.11+)."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile

from fit_desktop import fit_limits, run_private
from session_lifecycle import api, click, dpi, find, owner, pick_path, position, post, rect, send, title, u, wait, window, window_rect


class GuiThreadInfo(C.Structure):
    _fields_ = [('size', W.DWORD), ('flags', W.DWORD)] + [
        (name, W.HWND) for name in ('active', 'focus', 'capture', 'menu', 'move', 'caret')
    ] + [('caretRect', W.RECT)]


def exercise(root, binary, protected_pid):
    exe = root / 'ParamEx.exe'
    shutil.copyfile(binary, exe)
    (root / 'ParamEx.exe.update-lock').touch()
    # A transfer curve with a known square-law region and a clean, saved document.
    rows = ['VDS,-20', 'VG,ID,IG']
    for i in range(-12, 21):
        t = i / 2
        rows.append(f'{-t},{-1e-7 * (10**(t-1) if t < 1 else t*t)},1e-12')
    (root / 'transfer.csv').write_text('\n'.join(rows))
    session = root / 'fit.paramex'
    session.write_text('{"version":2,"cohorts":[{"name":"C","substrates":[{"name":"S","devices":[{"name":"D","files":[{"path":"transfer.csv"}]}]}]}]}')
    env = dict(os.environ, LOCALAPPDATA=str(root / 'local'), APPDATA=str(root / 'profile'), TEMP=str(root), TMP=str(root))

    def replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'owned Studio on private desktop')
        wait(lambda: session.name in title(h), 'session opened')
        scale = dpi(h) / 96
        r, c = W.RECT(), W.RECT()
        assert window_rect(h, C.byref(r)) and rect(h, C.byref(c))
        client = round(1024*scale), round(680*scale)
        assert position(h, None, 8, 8, client[0]+r.right-r.left-c.right, client[1]+r.bottom-r.top-c.bottom, 0x14)
        assert rect(h, C.byref(c)) and (c.right, c.bottom) == client, 'compact client unavailable'
        info = api(u, 'GetGUIThreadInfo', W.BOOL, W.DWORD, C.POINTER(GuiThreadInfo))

        def gui():
            state = GuiThreadInfo(C.sizeof(GuiThreadInfo))
            assert info(owner(h, None), C.byref(state))
            return state

        def fit():
            return fit_limits(h, scale, client)

        def pointer(msg, x, y, held=True):
            pt = (round(x*scale) & 65535) | ((round(y*scale) & 65535) << 16)
            assert send(h, msg, int(held), pt, 2, 1000, None)

        def editor():
            return find(h, None, 'Edit', None)

        base = wait(fit, 'no two readable original endpoints on private desktop')
        print(f'private PID={pid} DPI={dpi(h)} client={client} original={base}', flush=True)
        target = round(sum(base)/2)
        assert base[0]+5 < target < base[1]-5 and gui().capture is None

        def drag(i):
            pointer(0x201, base[i], 254)
            pointer(0x200, target, 254)
            def observed():
                live = fit()
                return live if live and live[1-i] == base[1-i] and abs(live[i]-target) < 6 else None
            live = wait(observed, f'endpoint {i} did not reach {target} with other limit fixed')
            assert gui().capture == h and not editor()
            print(f'held endpoint={i} target={target} live={live}', flush=True)

        for i in (1, 0):
            drag(i)
            assert send(h, 0x100, 27, 1, 2, 1000, None)
            assert gui().capture is None, 'Escape retained native capture before button-up'
            wait(lambda: fit() == base, 'original fit before button-up')
            pointer(0x200, target+20, 254)
            pointer(0x202, target+20, 720, False)
            assert not editor() and fit() == base and '*' not in title(h)
        print('PASS: Escape released capture before up; delayed move/up preserved both limits')
        for i, y in enumerate((412, 720)):  # Below the plot, then outside the client.
            drag(i)
            pointer(0x202, target, y, False)
            assert not editor(), 'VT release opened a reason editor'
            assert gui().capture is None, 'VT release retained capture'
            wait(lambda: '*' in title(h), 'VT release did not mark session dirty')
            limits = wait(fit, 'committed VT limits')
            assert abs(limits[i]-target) < 6 and abs(limits[1-i]-base[1-i]) < 2, (base, limits)
            base = limits
            target = round(sum(base)/2)
        print('PASS: each outside release applied one VT limit without opening an editor')
        pointer(0x201, 876, 24)
        pointer(0x202, 876, 24, False)
        def saved():
            assert not window(pid, '#32770'), 'Save opened a picker for an existing session'
            return '*' not in title(h)
        wait(saved, 'Save did not update the opened session in place')
        device = json.loads(session.read_text())['cohorts'][0]['substrates'][0]['devices'][0]
        override, = device['overrides']
        assert (override['metric'], override['branch']) == ('VT', 'Forward'), override
        assert 'reason' not in override and override['xMin'] < override['xMax'], override
        print(f'PASS: saved exact VT bounds {override["xMin"]} .. {override["xMax"]} in place, no reason')
        original = session.read_bytes()
        copy = root / 'fit copy.paramex'
        click(h, 812, 23)  # File
        click(h, 825, 109)  # Save As
        picker = wait(lambda: window(pid, '#32770'), 'Save As picker')
        pick_path(picker, copy)
        wait(lambda: copy.name in title(h) and '*' not in title(h), 'Save As did not switch to the new filename')
        assert copy.read_bytes() == original == session.read_bytes()
        print('PASS: File → Save As made a separate copy and switched the current session')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean Close timed out')

    run_private(exe, session, env, replay, protected_pid)
    print('PASS: clean shutdown, exit 0')


if __name__ == '__main__':
    if not __debug__:
        sys.exit('Assertions required; do not use optimized Python')
    if 'QA_DAEMON_PID' not in os.environ:
        sys.exit('Set QA_DAEMON_PID to the host daemon PID (0 only on an unmanaged host)')
    pid = int(os.environ['QA_DAEMON_PID'])
    if pid < 0:
        sys.exit('QA_DAEMON_PID must not be negative')
    directory = Path(tempfile.mkdtemp(prefix='ParamEx fit '))
    try:
        exercise(directory, Path(sys.argv[1]).resolve(), pid)
    except BaseException as original:
        try:
            shutil.rmtree(directory)
        except OSError as cleanup:
            original.add_note(f'Temp cleanup failed at {directory}: {cleanup}')
        raise
    else:
        shutil.rmtree(directory)
