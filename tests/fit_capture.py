"""Windows desktop regression: python tests/fit_capture.py ParamEx.exe (Python 3.11+)."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile

from fit_desktop import client_pixels, fit_limits, run_private
from session_lifecycle import (api, click, dpi, drop, find, owner, pick_path, post, private_copy, rect, send,
                               size_client, title, u, visible, wait, window, window_rect)


class GuiThreadInfo(C.Structure):
    _fields_ = [('size', W.DWORD), ('flags', W.DWORD)] + [
        (name, W.HWND) for name in ('active', 'focus', 'capture', 'menu', 'move', 'caret')
    ] + [('caretRect', W.RECT)]


def exercise(root, binary, protected_pid):
    exe, env = private_copy(root, binary)
    # A transfer curve with a known square-law region and a clean, saved document.
    rows = ['VDS,-20', 'VG,ID,IG']
    for i in range(-12, 21):
        t = i / 2
        rows.append(f'{-t},{-1e-7 * (10**(t-1) if t < 1 else t*t)},1e-12')
    (root / 'transfer.csv').write_text('\n'.join(rows))
    session = root / 'fit.paramex'
    session.write_text('{"version":2,"cohorts":[{"name":"C","geometry":{"ciSource":"Stack","layers":[{"epsilonR":3.9,"thicknessNm":100}]},"substrates":[{"name":"S","devices":[{"name":"D","files":[{"path":"transfer.csv"}]}]}]}]}')

    def replay(pid, exited, invalid_close=False):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'owned Studio on private desktop')
        wait(lambda: session.name in title(h), 'session opened')
        scale, client = size_client(h, 1280, 680)
        c = W.RECT()
        assert rect(h, C.byref(c)) and (c.right, c.bottom) == client, 'compact client unavailable'
        info = api(u, 'GetGUIThreadInfo', W.BOOL, W.DWORD, C.POINTER(GuiThreadInfo))

        def gui():
            state = GuiThreadInfo(C.sizeof(GuiThreadInfo))
            assert info(owner(h, None), C.byref(state))
            return state

        def fit():
            return fit_limits(h, scale, client)

        # A 1.2–2 DIP animated stroke can cross the blue threshold on one edge
        # pixel, moving its sampled center by half a physical pixel.
        def same_position(a, b):
            return abs(a - b) * scale <= .5

        def same_fit(expected):
            live = fit()
            return live and all(same_position(a, b) for a, b in zip(live, expected))

        def pointer(msg, x, y, held=True):
            pt = (round(x*scale) & 65535) | ((round(y*scale) & 65535) << 16)
            assert send(h, msg, int(held), pt, 2, 1000, None)

        def editor():
            return find(h, None, 'Edit', None)

        width_center = 100  # Inline geometry rows have a 35 DIP pitch.

        def open_cell(x=1140, y=width_center):
            click(h, x, y)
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
        pointer(0x201, 634, 512)
        pointer(0x200, 634, 470)
        pointer(0x202, 634, 470, False)
        pointer(0x203, 634, 470)  # Double-click restores the default split.
        pointer(0x202, 634, 470, False)
        assert not title(h).startswith('• ')
        base = wait(fit, 'no two readable original endpoints on private desktop')
        print(f'private PID={pid} DPI={dpi(h)} client={client} original={base}', flush=True)
        # Compact VT frame starts at 244 (rail) + 12 (stage padding) + 68 (axis strips).
        assert 323 <= base[0] < base[1] <= 608, base
        target = round(sum(base)/2)
        assert base[0]+5 < target < base[1]-5 and gui().capture is None

        def drag(i):
            pointer(0x201, base[i], 254)
            pointer(0x200, target, 254)
            def observed():
                live = fit()
                return live if live and same_position(live[1-i], base[1-i]) and abs(live[i]-target) < 6 else None
            live = wait(observed, f'endpoint {i} did not reach {target} with other limit fixed')
            assert gui().capture == h and not editor()
            print(f'held endpoint={i} target={target} live={live}', flush=True)

        def pan():
            start = round(sum(base)/2)
            shift = round(282 * 2 / 16)  # Two volts on the 282 DIP frame.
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
            wait(lambda: same_fit(base), 'original fit before button-up')
            pointer(0x200, target+20, 254)
            pointer(0x202, target+20, 720, False)
            assert not editor() and same_fit(base) and not title(h).startswith('• ')
        print('PASS: Escape released capture before up; delayed move/up preserved both limits')
        end, _ = pan()
        assert not title(h).startswith('• ')
        assert send(h, 0x100, 27, 1, 2, 1000, None)
        assert gui().capture is None
        pointer(0x202, end, 720, False)
        wait(lambda: same_fit(base), 'Escape did not restore a panned range')
        assert not title(h).startswith('• ')
        print('PASS: Escape restored both panned VT limits without marking the session dirty')
        for i, y in enumerate((448, 720)):  # Below the plot, then outside the client.
            drag(i)
            pointer(0x202, target, y, False)
            assert not editor(), 'VT release opened an editor'
            assert gui().capture is None, 'VT release retained capture'
            wait(lambda: title(h).startswith('• '), 'VT release did not mark session dirty')
            limits = wait(fit, 'committed VT limits')
            assert abs(limits[i]-target) < 6 and abs(limits[1-i]-base[1-i]) < 2, (base, limits)
            base = limits
            target = round(sum(base)/2)
        print('PASS: each outside release applied one VT limit without opening an editor')

        def save_override():
            click(h, 195, 23)
            click(h, 300, 55)

            def saved():
                assert not window(pid, '#32770'), 'Save opened a picker for an existing session'
                return not title(h).startswith('• ')

            wait(saved, 'Save did not update the opened session in place')
            device = json.loads(session.read_text())['cohorts'][0]['substrates'][0]['devices'][0]
            override, = device['overrides']
            assert (override['metric'], override['branch']) == ('VT', 'Forward'), override
            return override

        trimmed = save_override()
        end, panned = pan()
        pointer(0x202, end, 720, False)
        assert gui().capture is None and not editor()
        wait(lambda: title(h).startswith('• ') and same_fit(panned), 'outside release did not commit the panned VT range')
        print(f'PASS: outside release applied both VT limits {base} -> {panned}')
        override = save_override()
        assert set(override) == {'source', 'sweep', 'metric', 'branch', 'xMin', 'xMax'}
        assert override['xMin'] < override['xMax'], override
        assert all(override[k] == trimmed[k] + 2 for k in ('xMin', 'xMax')), (trimmed, override)
        print(f'PASS: saved exact VT bounds {override["xMin"]} .. {override["xMax"]} in place')
        original = session.read_bytes()
        copy = root / 'fit copy.paramex'
        click(h, 195, 23)  # Save menu
        click(h, 300, 81)  # Save As
        picker = wait(lambda: window(pid, '#32770'), 'Save As picker')
        pick_path(picker, copy)
        wait(lambda: copy.name in title(h) and not title(h).startswith('• '), 'Save As did not switch to the new filename')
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
            click(h, 1190, width_center + 35)
            child = wait(lambda: child if (child := editor()) != old else None, 'click-away did not open L')
            assert read_draft(child) == '' and not title(h).startswith('• ')
            return child

        to_client = api(u, 'MapWindowPoints', C.c_int, W.HWND, W.HWND, C.POINTER(W.RECT), W.UINT)

        def check_editor(left, center, width):
            child = open_cell(left + width // 2, center)
            bounds = W.RECT()
            assert window_rect(child, C.byref(bounds))
            to_client(None, h, C.byref(bounds), 2)
            assert left*scale < bounds.left < bounds.right < (left+width)*scale, (left, bounds.left, bounds.right)
            assert (center-14)*scale < bounds.top < bounds.bottom < (center+14)*scale, (center, bounds.top, bounds.bottom)
            assert abs((bounds.top+bounds.bottom)/2 - center*scale) <= 1
            cancel(child)

        for center in (100, 135, 170):
            check_editor(1110, center, 156)
        for center in (346, 381):
            for left in (1110, 1198):
                check_editor(left, center, 68)

        # Add a view-only row beneath the inherited dielectric. Neither blank field may trap focus.
        def open_calculator():
            click(h, 1221, 205)
            # The moving fit heading can cross a single probe. Require both
            # edges of Add layer and the divider below the expanded stack.
            def expanded():
                with client_pixels(h, client) as pixel:
                    x = round(1050 * scale)
                    return all(any(pixel(x, round(y * scale) + dy) != 0xffffff for dy in (-1, 0, 1))
                               for y in (260, 284, 320))
            wait(expanded, 'calculator expanded')

        open_calculator()
        for left, width in ((1026, 48), (1078, 92), (1174, 92)):
            check_editor(left, 240, width)
        print('PASS: native EDIT centered inside three geometry, four fit and three dielectric cells')
        click(h, 1132, 272)   # Add layer
        for x in (1110, 1191):
            click(h, x, 272)
            child = wait(editor, 'second dielectric layer did not open')
            assert read_draft(child) == ''
            click(h, 1052, 65)  # Device Geometry heading row, away from the native editor
            wait(lambda: not editor(), 'blank layer trapped focus')
            assert not title(h).startswith('• ') and copy.read_bytes() == original
        click(h, 1252, 272)  # Remove the blank second layer
        click(h, 1221, 205)  # Collapse the one-layer calculator
        assert not title(h).startswith('• ')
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
            assert not title(h).startswith('• ') and copy.read_bytes() == original
        print('PASS: unset W dismissed cleanly by click-away, Enter, and whitespace-only Tab')

        # A populated W keeps its unit outside the native child, even when clicked on the unit.
        get_style = api(u, 'GetWindowLongW', W.LONG, W.HWND, C.c_int)
        for key, value in ((27, '999'), (13, '125'), (9, '150')):
            child = open_cell(1251 if key == 9 else 1140)
            state = gui()
            assert state.caret == child and state.caretRect.bottom > state.caretRect.top, 'missing native input caret'
            style = get_style(child, -16)
            assert not style & 0x800000 and style & 3 == 0, 'expected borderless ES_LEFT'
            bounds = W.RECT()
            assert window_rect(child, C.byref(bounds))
            to_client(None, h, C.byref(bounds), 2)
            assert bounds.left == round(1120*scale) and bounds.left < bounds.right <= 1262*scale, bounds.left
            if key == 9:
                assert read_draft(child) == '125' and bounds.right < 1251*scale, bounds.right
            assert (width_center-14)*scale < bounds.top < bounds.bottom < (width_center+14)*scale, bounds.top
            assert abs((bounds.top+bounds.bottom)/2 - width_center*scale) <= 1, 'W editor not centered'
            write_draft(child, value)
            assert post(child, 0x100, key, 1)
            wait(lambda: not editor(), 'editor remained open after keyboard action')
            if key == 27:
                assert not title(h).startswith('• '), 'Escape committed the pending width'
            else:
                click(h, 195, 23)
                click(h, 300, 55)
                wait(lambda: not title(h).startswith('• '), 'edited width did not save')
                device = json.loads(copy.read_text())['cohorts'][0]['substrates'][0]['devices'][0]
                assert device['geometry']['widthUm'] == float(value), device
        print('PASS: left-aligned native W editor excludes the unit, Escape cancelled, Enter and Tab committed')
        for key, draft in ((13, 'abc'), (9, '-5'), (13, '')):
            child = open_cell()
            assert read_draft(child) == '150'
            write_draft(child, draft)
            # Queue a character after the invalid commit to prove that the same EDIT remains usable.
            assert post(child, 0x100, key, 1)
            assert post(child, 0xB1, len(draft), len(draft))  # EM_SETSEL at end
            assert post(child, 0x102, ord('x'), 1)
            wait(lambda: editor() == child and read_draft(child) == draft + 'x', 'invalid commit closed the EDIT')
            assert gui().focus == child and not title(h).startswith('• '), gui().focus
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
        row = W.POINT(round(70 * scale), round(148 * scale))  # First row in a FET-only lot.
        assert client_to_screen(h, C.byref(row))
        menu = context(h, row.x, row.y)
        assert not editor() and not title(h).startswith('• ')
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
        assert not editor() and not title(h).startswith('• ') and not window(pid, '#32770')
        print('PASS: session drop reverted the invalid width and proceeded without a save prompt')

        open_calculator()
        for previous, label in [('', 'HfO₂−δ'), ('HfO₂−δ', '')]:
            click(h, 1044, 240)
            child = wait(editor, 'layer label editor')
            assert read_draft(child) == previous
            write_draft(child, label)
            click(h, 1052, 65)
            wait(lambda: not editor(), 'leaving a layer label trapped focus')
            click(h, 195, 23)
            click(h, 300, 55)
            wait(lambda: not title(h).startswith('• '), 'label edit not saved')
            device = json.loads(reopened.read_text(encoding='utf-8'))['cohorts'][0]['substrates'][0]['devices'][0]
            layer, = device['geometry']['layers']
            assert (layer.get('label', ''), layer['epsilonR'], layer['thicknessNm']) == (label, 3.9, 100)
        print('PASS: native UTF-8 layer label committed on blur, cleared and saved without changing dielectric values')
        click(h, 1221, 205)
        child = open_cell(1190, width_center + 35)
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
