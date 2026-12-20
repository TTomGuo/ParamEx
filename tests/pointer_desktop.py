"""Exercise the real Studio cursor and non-client hit tests on a private desktop."""
import ctypes as C
from ctypes import wintypes as W
import json
import os
from pathlib import Path
import sys
import tempfile

from fit_capture import GuiThreadInfo
from fit_desktop import fit_limits, run_private
from session_lifecycle import (B, H, U, api, find, k, owner, position, post, private_copy, rect, send,
                               size_client, title, u, wait, window)


def exercise(root, binary):
    exe, env = private_copy(root, binary)
    rows = ['VDS,-20', 'VG,ID,IG']
    for i in range(-12, 21):
        t = i / 2
        rows.append(f'{-t},{-1e-7 * (10**(t-1) if t < 1 else t*t)},1e-12')
    (root / 'transfer.csv').write_text('\n'.join(rows))
    output = ['SetupTitle,Output', 'DataName,VG [V],VD [V],ID [A]']
    for g in (-10, -5, 0):
        for j in range(21):
            output.append(f'DataValue,{g},{-j/2},{-(1-g)*j*1e-7}')
    (root / 'output.csv').write_text('\n'.join(output))
    (root / 'single.csv').write_text('\n'.join(output[:23]))
    many = output[:2]
    for g in range(101):
        for j in range(12):
            many.append(f'DataValue,{g},{j/20},{(1+g)*j*1e-7}')
    (root / 'many.csv').write_text('\n'.join(many))
    (root / 'empty.csv').write_text('SetupTitle,Output\nDataName,VG [V],VD [V]\nDataValue,0,1\n')
    names = ('transfer.csv', 'output.csv', 'single.csv', 'many.csv', 'empty.csv')
    session = root / 'pointer.paramex'
    device = {'name': 'D', 'files': [{'path': name} for name in names]}
    device['files'][-1]['family'] = 'Output'
    groups = []
    for length in (10, 20, 40):
        name = f'L{length}.csv'
        rows = ['SetupTitle,Gated TLM', 'Measurement.Bias,VDS,0.1', 'DataName,VG [V],ID [A]']
        for gate in range(1, 4):
            rows.append(f'DataValue,{gate},{0.1 / (1600 + length * 900 / gate)}')
        (root / name).write_text('\n'.join(rows))
        groups.append({'name': name, 'files': [{'path': name, 'family': 'TLM', 'lengthUm': length}]})
    session.write_text(json.dumps({'version': 2, 'cohorts': [{'name': 'C', 'geometry': {'widthUm': 200},
        'substrates': [{'name': 'S', 'devices': [device]}, {'name': 'Array', 'devices': groups}]}]}))

    def replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'private Studio')
        wait(lambda: session.name in title(h), 'open pointer fixture')
        scale, client = size_client(h, 1280, 680)
        edges = wait(lambda: fit_limits(h, scale, client), 'plotted VT rails')
        tid = owner(h, None)
        current = api(k, 'GetCurrentThreadId', U)()
        attach = api(u, 'AttachThreadInput', B, U, U, B)
        get_cursor = api(u, 'GetCursor', H)
        load = api(u, 'LoadCursorW', H, H, C.c_void_p)
        client_to_screen = api(u, 'ClientToScreen', B, H, C.POINTER(W.POINT))
        info = api(u, 'GetGUIThreadInfo', B, U, C.POINTER(GuiThreadInfo))

        def capture():
            state = GuiThreadInfo(C.sizeof(GuiThreadInfo))
            assert info(tid, C.byref(state))
            return state.capture

        def message(msg, wp, lp):
            result = C.c_size_t()
            assert send(h, msg, wp, lp, 2, 2000, C.byref(result)), (msg, C.get_last_error())
            return result.value

        def point(x, y, screen=False):
            p = W.POINT(round(x * scale), round(y * scale))
            if screen:
                assert client_to_screen(h, C.byref(p))
            return (p.x & 65535) | ((p.y & 65535) << 16)

        def hit(x, y=22, expected=1):
            actual = message(0x84, 0, point(x, y, True))
            assert actual == expected, ('WM_NCHITTEST', x, y, actual, expected)

        def cursor(x, y, expected):
            message(0x200, int(bool(capture())), point(x, y))
            handle = get_cursor()
            assert handle and handle == load(None, expected), (x, y, handle, expected, load(None, expected))

        def click(x, y):
            message(0x201, 1, point(x, y))
            message(0x202, 0, point(x, y))

        # Read the actual cursor of this private GUI queue. Never switch input
        # desktops or move the operator's pointer.
        assert attach(current, tid, True), C.get_last_error()
        try:
            arrow, ibeam, cross, size_we, size_ns, move = 32512, 32513, 32515, 32644, 32645, 32646
            cursor(1140, 100, ibeam)
            cursor(588, 350, cross)
            cursor(edges[0], 254, size_we)
            cursor(sum(edges)/2, 254, move)
            cursor(620, 512, size_ns)
            cursor(760, 22, arrow)
            print(f'PASS {scale*96:g} DPI, actual I-beam, cross, rail, move, split and arrow', flush=True)
            hit(80, expected=2)
            for x in (435, 660, 760, 774, 870):
                hit(x)
                message(0x201, 1, point(x, 22))
                assert not capture(), ('inert caption control took capture', x)
                message(0x202, 0, point(x, 22))
            print('PASS blank brand HTCAPTION, track padding, disabled Backward, Dual and Compare HTCLIENT')
            hit(1258, expected=20)  # HTCLOSE
            message(0xA1, 20, point(1258, 22, True))  # WM_NCLBUTTONDOWN
            assert capture() == h
            message(6, 0, 0)  # WM_ACTIVATE, WA_INACTIVE
            assert not capture(), 'inactive caption retained capture'
            message(0x202, 0, point(1258, 22))
            message(6, 1, 0)
            assert session.name in title(h)
            print('PASS deactivation cancels the Close press and ignores the late release')
            for x, y, shape in ((edges[0], 254, size_we), (sum(edges)/2, 254, move), (620, 512, size_ns)):
                message(0x201, 1, point(x, y))
                for key in (16, 17, 18):
                    message(0x104 if key == 18 else 0x100, key, 1)
                    message(0x105 if key == 18 else 0x101, key, 0xC0000001)
                    assert capture() == h
                    cursor(1140, 100, shape)
                message(0x100, 27, 1)
                assert not capture()
                message(0x202, 0, point(x, y))
            message(0x201, 1, point(edges[0], 254))
            message(0x1F, 0, 0)  # WM_CANCELMODE
            assert not capture()
            # Take capture from the application's drag on the same private input queue.
            create = api(u, 'CreateWindowExW', H, U, W.LPCWSTR, W.LPCWSTR, U, C.c_int, C.c_int,
                         C.c_int, C.c_int, H, H, H, C.c_void_p)
            other = create(0, 'STATIC', '', 0, 0, 0, 1, 1, None, None, None, None)
            assert other
            try:
                message(0x201, 1, point(edges[0], 254))
                message(0x200, 1, point(sum(edges)/2, 254))
                assert api(u, 'SetCapture', H, H)(other) == h and capture() == other
                message(0x202, 0, point(sum(edges)/2, 254))
                assert capture() == other and not title(h).startswith('• ')
                assert api(u, 'ReleaseCapture', B)()
            finally:
                assert api(u, 'DestroyWindow', B, H)(other)
            print('PASS stolen capture cancels draft, leaves successor and session intact')
            message(0x201, 1, point(edges[0], 254))
            message(0x100, ord('T'), 1)
            assert not capture()
            message(0x100, ord('T'), 1)
            message(0x201, 1, point(edges[0], 254))
            assert capture() == h
            size_client(h, 1281, 680)
            wait(lambda: not capture(), 'resize releases capture')
            size_client(h, 1280, 680)
            print('PASS modifiers keep capture and cursor. Escape, command and resize release capture')
            click(530, 22)
            for x in (578, 595, 660, 730, 741):
                hit(x)
                cursor(x, 22, arrow)
            message(0x201, 1, point(595, 22))
            assert not capture()
            message(0x202, 0, point(595, 22))
            click(660, 22)
            message(0x100, 35, 1)
            message(0x100, 13, 1)
            hit(740)
            cursor(740, 22, arrow)
            print('PASS Output picker HTCLIENT and arrow at both ends and center')
            click(86, 238)  # Companion single-gate source under the device.
            for x in (578, 595, 660, 730, 741):
                hit(x)
                cursor(x, 22, arrow)
                message(0x201, 1, point(x, 22))
                assert not capture(), ('static badge took capture', x)
                message(0x202, 0, point(x, 22))
            print('PASS single-gate readout HTCLIENT and arrow with no capture')
            click(86, 288)
            click(660, 22)
            for _ in range(8):
                message(0x100, 34, 1)  # 8 pages of 12 steps, then 4 steps to the final branch.
            for _ in range(4):
                message(0x100, 40, 1)
            message(0x100, 13, 1)
            message(0x201, 1, point(730, 22))
            assert not capture()
            message(0x202, 0, point(730, 22))
            message(0x20A, 120 << 16, point(660, 22, True))
            message(0x201, 1, point(730, 22))
            assert capture() == h
            message(0x202, 0, point(730, 22))
            click(86, 338)
            for x in (578, 595, 660, 730, 741):
                hit(x, expected=2)
            print('PASS 101 branches with paging and wheel, zero branches leave blank caption space')
            message(0x100, ord('2'), 1)
            for x in (578, 595, 660, 730, 741):
                hit(x)
                cursor(x, 22, arrow)
            click(730, 22)
            click(1140, 100)
            child = wait(lambda: find(h, None, 'Edit', None), 'TLM gate editor')
            text = C.create_unicode_buffer(16)
            assert send(child, 0xD, 16, C.addressof(text), 2, 1000, None)
            assert text.value == '2', text.value
            assert post(child, 0x100, 27, 1)
            wait(lambda: not find(h, None, 'Edit', None), 'gate editor closed')
            print('PASS same TLM slot, arrow, HTCLIENT and Inspector value after step')
            message(0x100, ord('1'), 1)
            click(458, 22)
            # The first amount in the left plot chip is the first editable hit on its row.
            bound = None
            for y in range(93, 164, 4):
                for x in range(258, 600, 10):
                    message(0x200, 0, point(x, y))
                    if get_cursor() == load(None, ibeam):
                        bound = (x, y)
                        break
                if bound:
                    break
            assert bound
            click(*bound)
            wait(lambda: find(h, None, 'Edit', None), 'plot bound opens native editor')
            # SWP_NOSENDCHANGING simulates a work area below the nominal tracking limit.
            assert position(h, None, 0, 0, round(416*scale), round(180*scale), 0x416)
            area = W.RECT()
            assert rect(h, C.byref(area)) and area.bottom <= round(180*scale), area.bottom
            wait(lambda: not find(h, None, 'Edit', None), 'no orphan editor after plot disappears')
            assert not title(h).startswith('• ')
            print('PASS plot amount I-beam, native editor destroyed after frame loss without review')
        finally:
            assert attach(current, tid, False)
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean close')

    run_private(exe, session, env, replay, int(os.environ['QA_DAEMON_PID']))


if __name__ == '__main__':
    if not __debug__:
        sys.exit('Assertions required')
    with tempfile.TemporaryDirectory(prefix='ParamEx pointer ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
