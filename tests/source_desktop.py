"""Native multi-sheet identity, export and removal on a private desktop (openpyxl)."""
import csv
import ctypes as C
from ctypes import wintypes as W
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from openpyxl import Workbook, load_workbook
from fit_desktop import client_pixels, run_private, search_at_top
from session_lifecycle import (api, B, H, U, k, u, click, drop, find, owned_picker, owner, pick_path, post, private_copy,
                               rect, send, size_client, title, visible, wait, window)


def exercise(root, binary):
    exe, env = private_copy(root, binary)
    report = root / 'report'
    report.mkdir()

    def rows(factor):
        yield ['VG [V]', 'ID [A]', 'IG [A]', 'VD [V]']
        for j in range(-12, 21):
            t = j / 2
            yield [-t, -factor * 1e-7 * (10**(t-1) if t < 1 else t*t), 1e-14, -20]

    book = Workbook()
    book.remove(book.active)
    for name, factor in [('Blue', 2), ('Gold', 3)]:
        sheet = book.create_sheet(name)
        for row in rows(factor):
            sheet.append(row)
    book.save(root / 'pair.xlsx')
    for name, factor in [('anchor.csv', 1), ('keep.csv', 7)]:
        with (root / name).open('w', newline='') as f:
            csv.writer(f).writerows(rows(factor))
    shutil.copyfile(root / 'keep.csv', report / 'anchor.csv')
    sources = [root / name for name in ('anchor.csv', 'keep.csv', 'pair.xlsx')]
    digest = lambda p: hashlib.sha256(p.read_bytes()).digest()
    hashes = [digest(p) for p in sources]
    devices = [dict(name=device, files=[dict(path=p, family='Transfer') for p in paths])
               for device, paths in [('D:α', ['anchor.csv', 'pair.xlsx']), ('Keep', ['keep.csv'])]]
    session = root / 'sample.paramex'
    session.write_text(json.dumps(dict(version=2, cohorts=[dict(name='A', geometry=dict(widthUm=200, lengthUm=20, ci=60),
                                   substrates=[dict(name='S', devices=devices)])])))

    def replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'private Studio')
        wait(lambda: session.name in title(h), 'session opened')
        scale, _ = size_client(h, 1024, 800)

        def context(y, header, action=None, excluded=False):
            if y is None:
                assert post(h, 0x100, 0x5d, 0) and post(h, 0x101, 0x5d, 0)  # Menu key
            else:
                pt = W.POINT(round(400*scale), round(y*scale))
                assert api(u, 'ClientToScreen', B, H, C.POINTER(W.POINT))(h, C.byref(pt))
                assert post(h, 0x7b, h, pt.x | (pt.y << 16))
            popup = wait(lambda: window(pid, '#32768'), 'native context menu')
            menu = H()
            assert send(popup, 0x1e1, 0, 0, 2, 1000, C.byref(menu)) and menu.value  # MN_GETHMENU
            labels = []
            for i in range(api(u, 'GetMenuItemCount', C.c_int, H)(menu)):
                buf = C.create_unicode_buffer(1024)
                api(u, 'GetMenuStringW', C.c_int, H, U, W.LPWSTR, C.c_int, U)(menu, i, buf, len(buf), 0x400)
                labels.append(buf.value)
            assert labels == [header, '', 'Show in File Explorer', 'Copy file path', '',
                              'Include in Overall' if excluded else 'Exclude from Overall', 'Remove from session'], labels
            if action:
                state = api(u, 'GetMenuState', U, H, U, U)
                for index in range(len(labels) - 1, labels.index(action) - 1, -1):
                    assert post(h, 0x100, 0x26, 0)  # Up wraps to the final item.
                    wait(lambda: state(menu, index, 0x400) & 0x80, labels[index] + ' highlighted')
                assert post(h, 0x100, 13, 0)
            else:
                assert post(h, 0x100, 27, 0)
            wait(lambda: not visible(popup), 'menu dismissed')

        assert send(h, 0x100, ord('2'), 1, 2, 1000, None)
        wait(lambda: search_at_top(h), 'FET-only navigator after pressing 2')
        context(None, 'D:α · anchor.csv')
        # Share only this private desktop's input queue so GetKeyState sees Ctrl.
        thread = api(k, 'GetCurrentThreadId', U)()
        attach = api(u, 'AttachThreadInput', B, U, U, B)
        keyboard = api(u, 'SetKeyboardState', B, C.POINTER(C.c_ubyte))
        keys = (C.c_ubyte * 256)()
        keys[0x11] = 0x80

        def caret_visible():
            # Empty filter, 10 DIP rail inset and 26 DIP icon slot. Read the accent bar in COLORREF order.
            c = W.RECT()
            assert rect(h, C.byref(c))
            with client_pixels(h, (c.right, c.bottom)) as pixel:
                return pixel(round(36 * scale), round(66 * scale)) == 0xcb5c31

        for key in ('F', 'K', None):
            if key:
                assert send(h, 0x100, 0xdb, 1, 2, 1000, None)  # Collapse the navigator.
                assert attach(thread, owner(h, None), True)
                try:
                    assert keyboard(keys)
                    assert send(h, 0x100, ord(key), 1, 2, 1000, None)
                finally:
                    assert attach(thread, owner(h, None), False)
            else:
                click(h, 774, 22)  # Compact inspector
                def inspector_ready():
                    c = W.RECT()
                    assert rect(h, C.byref(c))
                    with client_pixels(h, (c.right, c.bottom)) as pixel:
                        return pixel(round(868 * scale), round(93 * scale)) == 0xfcfbfa
                wait(inspector_ready, 'inspector overlay')
                click(h, 880, 100)
                editor = wait(lambda: find(h, None, 'Edit', None), 'Inspector width editor')
                draft = C.create_unicode_buffer('invalid')
                assert send(editor, 0xC, 0, C.addressof(draft), 2, 1000, None)
                click(h, 100, 66)  # One rail click must dismiss the invalid draft and focus the filter.
                wait(lambda: not find(h, None, 'Edit', None), 'Inspector dismissed')
                assert not title(h).startswith('• ')
                wait(caret_visible, 'focused filter caret')
                blink = api(u, 'GetCaretBlinkTime', U)()
                if 0 < blink < 0xffffffff:
                    wait(lambda: not caret_visible(), 'caret blink off')
                    wait(caret_visible, 'caret blink on')
                assert attach(thread, owner(h, None), True)
                try:
                    focus = api(u, 'SetFocus', H, H)
                    assert focus(None) == h
                    wait(lambda: not caret_visible(), 'caret hidden on focus loss')
                    focus(h)
                    wait(caret_visible, 'caret restored on focus entry')
                finally:
                    assert attach(thread, owner(h, None), False)
                print(f'PASS: filter caret follows Windows blink setting ({blink} ms) and window focus')
            wait(lambda: search_at_top(h), 'navigator reopened')
            for letter in 'keep':
                assert post(h, 0x102, ord(letter), 1)
            click(h, 100, 152)  # First visible row after live filtering.
            context(None, 'Keep · keep.csv')
            click(h, 100, 66)
            assert post(h, 0x100, 27, 1)
            click(h, 100, 152)
            context(None, 'D:α · anchor.csv')
        print('PASS: rail click dismissed an invalid Inspector edit, Ctrl+F and Ctrl+K reopened, filtered and cleared')
        context(714, 'D:α · pair.xlsx · Blue')
        context(None, 'D:α · pair.xlsx · Blue')  # The Menu key now targets the right-clicked sheet.
        assert not title(h).startswith('• ')

        def choose_export(index):
            click(h, 835, 22)
            click(h, 425, 298 + index * 36)

        def export(index, ext):
            choose_export(index)
            path = wait(lambda: next((root / 'ParamEx exports').glob('*.' + ext), None), 'exported ' + ext)
            assert re.fullmatch(r'D_α-\d{8}-\d{6}', path.stem), path
            assert send(h, 0, 0, 0, 2, 2000, None) and not window(pid, '#32770')
            return path

        png = export(0, 'png').read_bytes()
        assert struct.unpack_from('>IIB', png, png.index(b'pHYs') + 4) == (11811, 11811, 1)
        svg = ET.parse(export(1, 'svg')).getroot()
        assert svg.tag == '{http://www.w3.org/2000/svg}svg' and svg.findall('.//{*}path')
        assert 'Ion/Ioff' in export(3, 'tsv').read_text(encoding='utf-8')
        snapshot = export(4, 'paramex')
        subprocess.run([exe, '--extract', snapshot, '--out', root / 'replay'], timeout=20, check=True)
        assert not list(snapshot.parent.glob('*.json'))
        table = export(7, 'csv')
        choose_export(6)
        pick_path(owned_picker(pid, h, 'Export Excel Workbook'), report / 'report.xlsx')
        wait((report / 'report.xlsx').is_file, 'exported XLSX')
        with table.open(encoding='utf-8', newline='') as f:
            detail = list(csv.DictReader(f))
        assert table.read_bytes() == (root / 'replay/Results.csv').read_bytes()
        wb = load_workbook(report / 'report.xlsx', read_only=True)
        try:
            cells = wb['Results'].values
            header = next(cells)
            excel = [dict(zip(header, row)) for row in cells]
        finally:
            wb.close()
        for exported, base in [(detail, table.parent), (excel, report)]:
            ions = [(r['Sweep'], float(r['Value']), (base / r['Source']).resolve())
                    for r in exported if r['Metric'] == 'Ion' and r['Unit'] == 'µA']
            assert ions == [('anchor.csv', 10, sources[0]), ('Blue', 20, sources[2]),
                            ('Gold', 30, sources[2]), ('keep.csv', 70, sources[1])], ions
        context(714, 'D:α · pair.xlsx · Blue', action='Exclude from Overall')
        wait(lambda: title(h).startswith('• '), 'exclusion dirtied document')
        context(746, 'D:α · pair.xlsx · Gold', action='Include in Overall', excluded=True)
        wait(lambda: not title(h).startswith('• '), 're-inclusion restored the document')
        context(746, 'D:α · pair.xlsx · Gold', action='Remove from session')
        wait(lambda: title(h).startswith('• '), 'removal dirtied document')
        click(h, 195, 23)
        click(h, 190, 55)
        wait(lambda: not title(h).startswith('• '), 'saved')
        drop(h, snapshot)
        wait(lambda: snapshot.name in title(h), 'reopened exported session')
        context(714, 'D:α · ../pair.xlsx · Blue')
        print('PASS: 300 DPI PNG, SVG, TSV and direct Studio and CLI replay of exported .paramex')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean exit')

    run_private(exe, session, env, replay, int(os.environ['QA_DAEMON_PID']))
    subprocess.run([exe, '--extract', session, '--out', root / 'reopened'], timeout=20, check=True)
    with (root / 'reopened/Results.csv').open(encoding='utf-8', newline='') as f:
        assert [(r['Device'], r['Source'], float(r['Value'])) for r in csv.DictReader(f) if r['Metric'] == 'Ion'] == [
            ('D:α', '../anchor.csv', 10), ('Keep', '../keep.csv', 70)]
    assert [digest(p) for p in sources] == hashes
    print('PASS: native sweep menus, immediate workbook removal, CSV/Excel sources, source hashes and saved survivors')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ParamEx workbook ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
