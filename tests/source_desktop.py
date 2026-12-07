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
from fit_desktop import run_private
from session_lifecycle import (api, B, H, u, click, dpi, find, pick_path, position, post, rect, send,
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

        def dialog(name):
            dlg = wait(lambda: window(pid, '#32770'), name)
            assert title(dlg) == name
            body = []
            ch = None
            while ch := find(dlg, ch, 'Static', None):
                buf = C.create_unicode_buffer(1024)
                assert send(ch, 0xd, len(buf), C.addressof(buf), 2, 1000, None)
                body.append(buf.value)
            return dlg, '\n'.join(body)

        def answer(dlg, button):
            control = (api(u, 'GetDlgItem', H, H, C.c_int)(dlg, button) if button
                       else find(dlg, None, 'Button', None))
            assert control and post(control, 0xf5, 0, 0)  # BM_CLICK
            wait(lambda: not visible(dlg), 'dialog dismissed')

        def identity(y, expected):
            pt = W.POINT(round(400*scale), round(y*scale))
            assert api(u, 'ClientToScreen', B, H, C.POINTER(W.POINT))(h, C.byref(pt))
            assert post(h, 0x7b, h, pt.x | (pt.y << 16))
            dlg, body = dialog('Measurement identity')
            assert body == expected, body
            answer(dlg, None)  # Identity has one dismiss button.

        identity(551, 'D\npair.xlsx\nSweep: Blue')
        identity(583, 'D\npair.xlsx\nSweep: Gold')
        for button in (2, 1):  # Cancel, verify the untouched live model via export, then affirm.
            x, y = 218, 176  # Rail member: pair.xlsx · Gold.
            # Synchronous down/up settles selection and enables that row's trailing action.
            pt = round(75*scale) | (round(y*scale) << 16)
            assert send(h, 0x201, 1, pt, 2, 1000, None) and send(h, 0x202, 0, pt, 2, 1000, None)
            click(h, x, y)
            dlg, body = dialog('Remove from session')
            assert 'Remove workbook: pair.xlsx · 2 sweeps' in body and 'Source files will not be changed' in body, body
            answer(dlg, button)
            if button == 2:
                print('PASS: Cancel on pair.xlsx · Gold kept the session clean', flush=True)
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
        wait(lambda: '*' in title(h), 'removal dirtied document')
        click(h, 876, 24)
        wait(lambda: '*' not in title(h), 'saved')
        assert post(h, 0x10, 0, 0)
        wait(exited, 'clean exit')

    run_private(exe, session, env, replay, int(os.environ['QA_DAEMON_PID']))
    subprocess.run([exe, '--extract', session, '--out', root / 'reopened'], timeout=20, check=True)
    with (root / 'reopened/Results.csv').open(encoding='utf-8', newline='') as f:
        assert [(r['Device'], r['Source'], float(r['Value'])) for r in csv.DictReader(f) if r['Metric'] == 'Ion'] == [
            ('D', '../anchor.csv', 10), ('Keep', '../keep.csv', 70)]
    assert [digest(p) for p in sources] == hashes
    print('PASS: sibling identity, scoped Cancel/remove, CSV/Excel sources, source hashes and saved survivors')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ParamEx workbook ') as directory:
        exercise(Path(directory), Path(sys.argv[1]).resolve())
