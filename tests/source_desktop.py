"""Native multi-sheet identity, export and removal on a private desktop (openpyxl)."""
import csv
import ctypes as C
from ctypes import wintypes as W
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from openpyxl import Workbook, load_workbook
from fit_desktop import active_dataset, run_private
from session_lifecycle import (api, B, H, U, u, click, dpi, pick_path, position, post, rect, send,
                               title, visible, wait, window, window_rect)


def exercise(root, binary):
    exe = root / 'ParamEx.exe'
    shutil.copyfile(binary, exe)
    (root / 'ParamEx.exe.update-lock').touch()
    env = dict(os.environ, LOCALAPPDATA=str(root / 'local'), APPDATA=str(root / 'profile'), TEMP=str(root), TMP=str(root))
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
               for device, paths in [('D', ['anchor.csv', 'pair.xlsx']), ('Keep', ['keep.csv'])]]
    session = root / 'sample.paramex'
    session.write_text(json.dumps(dict(version=2, cohorts=[dict(name='A', geometry=dict(widthUm=200, lengthUm=20, ci=60),
                                   substrates=[dict(name='S', devices=devices)])])))

    def replay(pid, exited):
        h = wait(lambda: window(pid, 'ParamEx.Studio'), 'private Studio')
        wait(lambda: session.name in title(h), 'session opened')
        r, c = W.RECT(), W.RECT()
        assert window_rect(h, C.byref(r)) and rect(h, C.byref(c))
        scale = dpi(h) / 96
        assert position(h, None, 8, 8, round(1024*scale)+r.right-r.left-c.right,
                        round(800*scale)+r.bottom-r.top-c.bottom, 0x14)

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

        for key, dataset in [('2', 'TLM'), ('1', 'I–V')]:
            assert post(h, 0x100, ord(key), 1)
            wait(lambda: active_dataset(h) == dataset, 'source navigation: ' + dataset)
        context(None, 'D · anchor.csv')
        context(551, 'D · pair.xlsx · Blue')
        context(None, 'D · pair.xlsx · Blue')  # The Menu key now targets the right-clicked sheet.
        assert '*' not in title(h)
        for y, name in [(109, 'report.csv'), (82, 'report.xlsx')]:
            click(h, 950, 24)
            click(h, 850, y)
            pick_path(wait(lambda: window(pid, '#32770'), 'export picker'), report / name)
            wait((report / name).is_file, 'exported')
        with (report / 'report.csv').open(encoding='utf-8', newline='') as f:
            detail = list(csv.DictReader(f))
        wb = load_workbook(report / 'report.xlsx', read_only=True)
        try:
            cells = wb['Results'].values
            header = next(cells)
            excel = [dict(zip(header, row)) for row in cells]
        finally:
            wb.close()
        for exported in [detail, excel]:
            ions = [(r['Sweep'], float(r['Value']), (report / r['Source']).resolve())
                    for r in exported if r['Metric'] == 'Ion' and r['Unit'] == 'µA']
            assert ions == [('anchor.csv', 10, sources[0]), ('Blue', 20, sources[2]),
                            ('Gold', 30, sources[2]), ('keep.csv', 70, sources[1])], ions
        context(551, 'D · pair.xlsx · Blue', action='Exclude from Overall')
        wait(lambda: '*' in title(h), 'exclusion dirtied document')
        context(583, 'D · pair.xlsx · Gold', action='Include in Overall', excluded=True)
        wait(lambda: '*' not in title(h), 're-inclusion restored the document')
        context(583, 'D · pair.xlsx · Gold', action='Remove from session')
        wait(lambda: '*' in title(h), 'removal dirtied document')
        click(h, 876, 24)
        click(h, 850, 57)
        wait(lambda: '*' not in title(h), 'saved')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean exit')

    run_private(exe, session, env, replay, int(os.environ['QA_DAEMON_PID']))
    subprocess.run([exe, '--extract', session, '--out', root / 'reopened'], timeout=20, check=True)
    with (root / 'reopened/Results.csv').open(encoding='utf-8', newline='') as f:
        assert [(r['Device'], r['Source'], float(r['Value'])) for r in csv.DictReader(f) if r['Metric'] == 'Ion'] == [
            ('D', '../anchor.csv', 10), ('Keep', '../keep.csv', 70)]
    assert [digest(p) for p in sources] == hashes
    print('PASS: native sweep menus, immediate workbook removal, CSV/Excel sources, source hashes and saved survivors')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ParamEx workbook ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
