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
from session_lifecycle import (api, click, dpi, drop, find, owner, pick_path, position, post, rect, send, title,
                               u, visible, wait, window, window_rect)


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
    session.write_text('{"version":2,"cohorts":[{"name":"C","geometry":{"ciSource":"Stack","epsilonR":3.9,"thicknessNm":100},"substrates":[{"name":"S","devices":[{"name":"D","files":[{"path":"transfer.csv"}]}]}]}]}')
    env = dict(os.environ, LOCALAPPDATA=str(root / 'local'), APPDATA=str(root / 'profile'), TEMP=str(root), TMP=str(root))

    def replay(pid, exited, invalid_close=False):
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

        width_center = 588  # First grid row center at 680 DIP, calculator collapsed.

        def open_cell(x=21):
            click(h, x, width_center)
            return wait(editor, 'parameter cell did not open a native EDIT')

        def write_draft(child, value):
            buf = C.create_unicode_buffer(value)
            assert send(child, 0xC, 0, C.addressof(buf), 2, 1000, None)

        def close():
            assert post(h, 0x112, 0xF060, 0)  # SC_CLOSE, same command as the caption X.
            wait(exited, 'caption Close did not exit')

        if invalid_close:
            write_draft(open_cell(), 'abc')
            close()
            print('PASS: caption Close reverted an invalid W draft and exited without a save prompt')
            return

        # Theme and focus are presentation state. Exercise both before measuring the handles.
        for key in ('T', 'T', 'Z', 'Z'):
            assert send(h, 0x100, ord(key), 1, 2, 1000, None)
        pointer(0x201, 634, 422)
        pointer(0x200, 634, 470)
        pointer(0x202, 634, 470, False)
        pointer(0x203, 634, 470)  # Double-click restores the default split.
        pointer(0x202, 634, 470, False)
        assert '*' not in title(h)
        base = wait(fit, 'no two readable original endpoints on private desktop')
        print(f'private PID={pid} DPI={dpi(h)} client={client} original={base}', flush=True)
        # Compact VT frame starts at 244 (rail) + 24 (stage and card padding) + 68 (axis strips).
        assert 335 <= base[0] < base[1] <= 608, base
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

        def pan():
            start = round(sum(base)/2)
            shift = 34  # Two volts on the compact 271 DIP frame (16 V span).
            end = start + shift
            pointer(0x201, start, 254)
            pointer(0x200, end, 254)

            def observed():
                live = fit()
                if live and all(abs(new - old - shift) < 6 for old, new in zip(base, live)):
                    assert abs((live[1] - live[0]) - (base[1] - base[0])) < 2, (base, live)
                    return live

            live = wait(observed, 'both VT limits did not move by the same amount')
            assert gui().capture == h and not editor()
            return end, live

        for i in (1, 0):
            drag(i)
            assert send(h, 0x100, 27, 1, 2, 1000, None)
            assert gui().capture is None, 'Escape retained native capture before button-up'
            wait(lambda: fit() == base, 'original fit before button-up')
            pointer(0x200, target+20, 254)
            pointer(0x202, target+20, 720, False)
            assert not editor() and fit() == base and '*' not in title(h)
        print('PASS: Escape released capture before up; delayed move/up preserved both limits')
        end, _ = pan()
        assert '*' not in title(h)
        assert send(h, 0x100, 27, 1, 2, 1000, None)
        assert gui().capture is None
        pointer(0x202, end, 720, False)
        wait(lambda: fit() == base, 'Escape did not restore a panned range')
        assert '*' not in title(h)
        print('PASS: Escape restored both panned VT limits without marking the session dirty')
        for i, y in enumerate((448, 720)):  # Below the plot, then outside the client.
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

        def save_override():
            click(h, 900, 23)
            click(h, 850, 57)

            def saved():
                assert not window(pid, '#32770'), 'Save opened a picker for an existing session'
                return '*' not in title(h)

            wait(saved, 'Save did not update the opened session in place')
            device = json.loads(session.read_text())['cohorts'][0]['substrates'][0]['devices'][0]
            override, = device['overrides']
            assert (override['metric'], override['branch']) == ('VT', 'Forward'), override
            return override

        trimmed = save_override()
        end, panned = pan()
        pointer(0x202, end, 720, False)
        assert gui().capture is None and not editor()
        wait(lambda: '*' in title(h) and fit() == panned, 'outside release did not commit the panned VT range')
        print(f'PASS: outside release applied both VT limits {base} -> {panned}')
        override = save_override()
        assert 'reason' not in override and override['xMin'] < override['xMax'], override
        assert all(override[k] == trimmed[k] + 2 for k in ('xMin', 'xMax')), (trimmed, override)
        print(f'PASS: saved exact VT bounds {override["xMin"]} .. {override["xMax"]} in place, no reason')
        original = session.read_bytes()
        copy = root / 'fit copy.paramex'
        click(h, 900, 23)  # Save menu
        click(h, 850, 82)  # Save As
        picker = wait(lambda: window(pid, '#32770'), 'Save As picker')
        pick_path(picker, copy)
        wait(lambda: copy.name in title(h) and '*' not in title(h), 'Save As did not switch to the new filename')
        assert copy.read_bytes() == original == session.read_bytes()
        print('PASS: Save As made a separate copy and switched the current session')

        def read_draft(child):
            buf = C.create_unicode_buffer(256)
            assert send(child, 0xD, len(buf), C.addressof(buf), 2, 1000, None)
            return buf.value

        def cancel(child):
            assert post(child, 0x100, 27, 1)
            wait(lambda: not editor(), 'Escape did not close the editor')

        def click_length(old):
            click(h, 141, width_center)
            child = wait(lambda: child if (child := editor()) != old else None, 'click-away did not open L')
            assert read_draft(child) == '' and '*' not in title(h)
            return child

        # Add a view-only row beneath the inherited dielectric. Neither blank field may trap focus.
        click(h, 186, 654)  # Collapsed disclosure
        click(h, 40, 656)   # Add layer
        for x in (55, 148):
            click(h, x, 628)
            child = wait(editor, 'second dielectric layer did not open')
            assert read_draft(child) == ''
            click(h, 30, 462)  # Parameters heading row, away from the native editor
            wait(lambda: not editor(), 'blank layer trapped focus')
            assert '*' not in title(h) and copy.read_bytes() == original
        click(h, 214, 628)  # Remove the blank second layer
        click(h, 186, 594)  # Collapse the one-layer calculator
        assert '*' not in title(h)
        print('PASS: adding, leaving and removing a blank inherited-stack row kept the session clean')

        child = open_cell()
        assert read_draft(child) == ''
        cancel(click_length(child))
        for key, draft in ((13, ''), (9, '   ')):
            child = open_cell()
            assert read_draft(child) == ''
            write_draft(child, draft)
            assert post(child, 0x100, key, 1)
            wait(lambda: not editor(), 'explicit empty commit did not close the editor')
            assert '*' not in title(h) and copy.read_bytes() == original
        print('PASS: unset W dismissed cleanly by click-away, Enter, and whitespace-only Tab')

        # The W label opens the editor but remains outside the native child.
        get_style = api(u, 'GetWindowLongW', W.LONG, W.HWND, C.c_int)
        to_client = api(u, 'MapWindowPoints', C.c_int, W.HWND, W.HWND, C.POINTER(W.RECT), W.UINT)
        for key, value in ((27, '999'), (13, '125'), (9, '150')):
            child = open_cell()
            style = get_style(child, -16)
            assert not style & 0x800000 and style & 3 == 2, 'expected borderless ES_RIGHT'
            bounds = W.RECT()
            assert window_rect(child, C.byref(bounds))
            to_client(None, h, C.byref(bounds), 2)
            assert 30*scale < bounds.left < bounds.right < 119*scale, bounds.left
            assert (width_center-16)*scale < bounds.top < bounds.bottom < (width_center+16)*scale, bounds.top
            assert abs((bounds.top+bounds.bottom)/2 - width_center*scale) <= 1, 'W editor not centered'
            write_draft(child, value)
            assert post(child, 0x100, key, 1)
            wait(lambda: not editor(), 'editor remained open after keyboard action')
            if key == 27:
                assert '*' not in title(h), 'Escape committed the pending width'
            else:
                click(h, 900, 23)
                click(h, 850, 57)
                wait(lambda: '*' not in title(h), 'edited width did not save')
                device = json.loads(copy.read_text())['cohorts'][0]['substrates'][0]['devices'][0]
                assert device['geometry']['widthUm'] == float(value), device
        print('PASS: centered, right-aligned native W editor; Escape cancelled, Enter and Tab committed')
        for key, draft in ((13, 'abc'), (9, '-5'), (13, '')):
            child = open_cell()
            assert read_draft(child) == '150'
            write_draft(child, draft)
            # Queue a character after the invalid commit to prove that the same EDIT remains usable.
            assert post(child, 0x100, key, 1)
            assert post(child, 0xB1, len(draft), len(draft))  # EM_SETSEL at end
            assert post(child, 0x102, ord('x'), 1)
            wait(lambda: editor() == child and read_draft(child) == draft + 'x', 'invalid commit closed the EDIT')
            assert gui().focus == child and '*' not in title(h), gui().focus
            write_draft(child, draft)
            cancel(click_length(child))
        print('PASS: invalid Enter/Tab kept the draft editable; click-away reverted it and opened L')

        child = open_cell()
        assert read_draft(child) == '150'
        write_draft(child, 'abc')
        bounds = W.RECT()
        assert window_rect(child, C.byref(bounds))
        client_to_screen = api(u, 'ClientToScreen', W.BOOL, W.HWND, C.POINTER(W.POINT))

        def context(target, x, y):
            assert post(target, 0x7B, target, (x & 65535) | ((y & 65535) << 16))
            return wait(lambda: window(pid, '#32768'), 'context menu did not open')

        menu = context(child, bounds.left + 1, bounds.top + 1)
        assert editor() == child and read_draft(child) == 'abc'
        assert post(child, 0x100, 27, 0)
        wait(lambda: not visible(menu), 'native EDIT menu did not dismiss')
        row = W.POINT(round(70 * scale), round(150 * scale))
        assert client_to_screen(h, C.byref(row))
        menu = context(h, row.x, row.y)
        assert not editor() and '*' not in title(h)
        assert post(h, 0x100, 27, 0)
        wait(lambda: not visible(menu), 'measurement menu did not dismiss')
        print('PASS: right-click inside EDIT preserved the draft; outside reverted it and opened the row menu')

        child = open_cell()
        assert read_draft(child) == '150'
        write_draft(child, '-5')
        reopened = root / 'reopened.paramex'
        reopened.write_bytes(copy.read_bytes())
        drop(h, reopened)
        wait(lambda: reopened.name in title(h), 'drop did not open the session while editing')
        assert not editor() and '*' not in title(h) and not window(pid, '#32770')
        print('PASS: session drop reverted the invalid width and proceeded without a save prompt')

        click(h, 186, 654)  # Open the inherited layer grid.
        for previous, label in [('', 'HfO₂−δ'), ('HfO₂−δ', '')]:
            click(h, 35, 628)
            child = wait(editor, 'layer label editor')
            assert read_draft(child) == previous
            write_draft(child, label)
            click(h, 30, 460)
            wait(lambda: not editor(), 'leaving a layer label trapped focus')
            click(h, 900, 23)
            click(h, 850, 57)
            wait(lambda: '*' not in title(h), 'label edit not saved')
            device = json.loads(reopened.read_text(encoding='utf-8'))['cohorts'][0]['substrates'][0]['devices'][0]
            layer, = device['geometry']['layers']
            assert (layer.get('label', ''), layer['epsilonR'], layer['thicknessNm']) == (label, 3.9, 100)
        print('PASS: native UTF-8 layer label committed on blur, cleared and saved without changing dielectric values')
        click(h, 186, 594)
        child = open_cell(141)
        assert read_draft(child) == ''
        close()
        print('PASS: caption Close with unset L exited without a save prompt')

    run_private(exe, session, env, replay, protected_pid)
    run_private(exe, session, env, lambda pid, exited: replay(pid, exited, invalid_close=True), protected_pid)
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
