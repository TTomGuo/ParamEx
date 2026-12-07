"""Replay saved normalization provenance through the CLI, CSV and workbook. Argument: ParamEx.exe."""
import csv
import hashlib
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

from openpyxl import Workbook, load_workbook

exe = Path(sys.argv[1]).resolve()


def check_bundle(path, source, ci):
    lot, = json.loads((path / 'session.paramex').read_text(encoding='utf-8'))['cohorts']
    if path.name.startswith('no-lot'):
        assert 'ciSource' not in lot['geometry'] and 'ci' not in lot['geometry']
    a = lot['substrates'][0]['devices'][0]
    assert a.get('geometry', {}).get('ciSource') == source, (path, a)
    with (path / 'Results.csv').open(encoding='utf-8-sig', newline='') as f:
        csv_rows = list(csv.DictReader(f))
    book = load_workbook(path / 'results.xlsx', read_only=True, data_only=True)
    rows = book['Results'].values
    headers = next(rows)
    for excel, records in enumerate((csv_rows, (dict(zip(headers, row)) for row in rows))):
        m, = (r for r in records if (r['Device'], r['Branch'], r['Metric']) == ('A', 'Forward', 'mu_sat'))
        if ci is None:
            assert m['Status'] == 'Err' and m['Value'] == (None if excel else ''), (path, m)
        else:
            assert not excel or type(m['Value']) in (float, int), (path, m)
            assert m['Status'] == 'Auto' and math.isclose(float(m['Value']), 20/ci), (path, m)
    book.close()


with tempfile.TemporaryDirectory(prefix='ParamEx Ci removal ') as tmp:
    root = Path(tmp)
    (root / 'transfer.csv').write_text('SetupTitle,TFT\nMeasurement.Bias,VDS,-20\nDataName,VG [V],ID [A],IG [A]\n' + ''.join(
        f'DataValue,{-v},{-1e-7*(10**(v-1) if v < 1 else v*v)},1e-12\n' for v in (k/2 for k in range(-12, 21))))
    transfer_sha = hashlib.sha256((root / 'transfer.csv').read_bytes()).hexdigest()
    for name, pf in [('lot', 60), ('replicate', 75), ('rejected', -1)]:
        (root / (name+'.csv')).write_text('SetupTitle,C-V\nMetaData,Area,0.001 cm2\nDataName,VG [V],C [pF]\n' + ''.join(
            f'DataValue,{v},{pf}\n' for v in range(4)))

    junk = root / 'junk.csv'
    junk.write_bytes(b'Not a measurement\n')
    for case, source, ci in [('fresh', None, 60), ('removed', None, 60), ('legacy-junk', None, 60), ('no-lot', None, None),
                             ('replicate', 'CV', 75), ('missing', 'CV', None), ('changed', 'CV', None),
                             ('rejected', 'CV', None), ('manual', 'Manual', 40), ('stack', 'Stack', 885.41878128*4/100)]:
        # 'removed' is the document older Studio versions saved after dropping the last local C-V.
        geometry = {} if case == 'fresh' else {'ciSource': 'CV'}
        if case == 'manual':
            geometry = {'ciSource': 'Manual', 'ci': 40}
        if case == 'stack':
            geometry = {'ciSource': 'Stack', 'epsilonR': 4, 'thicknessNm': 100}
        # Legacy Studio saved the surviving channel's fingerprint, including on intentional removal.
        files = [{'path': 'transfer.csv', 'sha256': transfer_sha}]
        if case == 'legacy-junk':  # Older Studio recorded hashes, not file roles.
            files.append({'path': junk.name, 'sha256': hashlib.sha256(junk.read_bytes()).hexdigest()})
        if case in ('replicate', 'missing', 'rejected'):
            files.append({'path': case+'.csv'})
        if case == 'changed':
            files.append({'path': 'replicate.csv', 'sha256': '0'*64})
        devices = [{'name': 'A', 'geometry': geometry, 'files': files}]
        if case != 'no-lot':
            devices.append({'name': 'B', 'files': [{'path': 'lot.csv'}]})
        lot = {'name': 'Lot', 'geometry': {'widthUm': 200, 'lengthUm': 20}, 'substrates': [{'name': 'S', 'devices': devices}]}
        if case == 'no-lot':
            lot['geometry']['ciSource'] = 'CV'
        doc = root / (case+'.paramex')
        doc.write_text(json.dumps({'version': 2, 'cohorts': [lot]}))
        for suffix in ('', '-replay'):
            out = root / (case+suffix)
            p = subprocess.run([exe, '--extract', doc, '--out', out], capture_output=True, timeout=30)
            assert p.returncode == (2 if ci is None or case == 'legacy-junk' else 0), (case, p.returncode, p.stderr)
            if case == 'legacy-junk':
                assert 'No measurement header' in (out / 'Diagnostics.csv').read_text(encoding='utf-8-sig')
            check_bundle(out, source, ci)
            doc = out / 'session.paramex'
    print('PASS 10 Ci provenance cases, each exported and reopened; CSV and workbook agree')

    # Mixed workbook: a rejected sheet does not erase the other sheet's C-V provenance.
    packed = root / 'packed.xlsx'
    wb = Workbook()
    wb.active.append(['unknown header'])
    drain = wb.create_sheet('drain')
    drain.append(['VD [V]', 'ID [A]'])
    for v in range(10):
        drain.append([v, 1e-6*v])
    cv = wb.create_sheet('plateau')
    cv.append(['VG [V]', 'C [pF]'])
    for v in range(4):
        cv.append([v, 75])
    wb.save(packed)
    devices = [{'name': 'A', 'files': [{'path': 'transfer.csv'}, {'path': packed.name}]},
               {'name': 'B', 'files': [{'path': 'lot.csv'}]}]
    lot = {'name': 'Lot', 'geometry': {'widthUm': 200, 'lengthUm': 20, 'areaCm2': .001},
           'substrates': [{'name': 'S', 'devices': devices}]}
    doc = root / 'packed.paramex'
    doc.write_text(json.dumps({'version': 2, 'cohorts': [lot]}))
    out = root / 'packed-good'
    def extract(doc, out):
        p = subprocess.run([exe, '--extract', doc, '--out', out], capture_output=True, timeout=30)
        assert p.returncode == 2, (doc, out, p.returncode, p.stderr)
        return json.loads((out / 'session.paramex').read_text(encoding='utf-8'))

    verified = extract(doc, out)
    check_bundle(out, 'CV', 75)
    with (out / 'Results.csv').open(encoding='utf-8-sig', newline='') as f:
        families = {r['Family'] for r in csv.DictReader(f) if r['Source'].endswith('packed.xlsx')}
    assert {'CV', 'Output'} <= families, families
    saved_file = verified['cohorts'][0]['substrates'][0]['devices'][0]['files'][1]
    assert saved_file['expectsCv'] is True and 'family' not in saved_file
    packed.unlink()
    for case in ('missing-packed', 'changed-packed', 'corrupt-packed', 'ambiguous-legacy', 'partial-legacy'):
        if case == 'changed-packed':
            packed.write_bytes(b'not a workbook')
        elif case == 'corrupt-packed':
            del saved_file['sha256']  # exercise parser failure rather than SHA rejection
        elif case == 'ambiguous-legacy':
            del saved_file['expectsCv']  # no original bytes, digest, pin or family available
        elif case == 'partial-legacy':
            del wb['plateau']
            wb.move_sheet(drain, offset=-1)  # The unclassifiable sheet follows a valid Output sweep.
            wb.save(packed)
        doc = out / 'input.paramex'  # preserve the verified session's relative paths
        doc.write_text(json.dumps(verified))
        for suffix in ('', '-replay'):
            target = root / (case + suffix)
            extract(doc, target)
            check_bundle(target, 'CV', None)
            diags = (target / 'Diagnostics.csv').read_text(encoding='utf-8-sig')
            assert 'packed.xlsx' in diags, (case, diags)
            if case in ('ambiguous-legacy', 'partial-legacy'):
                assert 'Legacy source role unverified' in diags
            doc = target / 'session.paramex'
    print('PASS mixed C-V workbook and missing, changed, corrupt and ambiguous legacy replays')

    # The same historic session, with either the original mixed workbook or just its valid Output sheet.
    wb = Workbook()
    drain = wb.active
    drain.append(['VD [V]', 'ID [A]', 'VG [V]'])
    for k in range(41):
        v = k/40
        drain.append([v, v*.001 if v <= .25 else 2e-4+2e-5*v, 2])
    cv = wb.create_sheet('plateau')
    cv.append(['VG [V]', 'C [pF]'])
    for v in range(4):
        cv.append([v, 90])
    wb.save(packed)
    full = packed.read_bytes()
    del wb['plateau']
    wb.save(packed)
    reduced = packed.read_bytes()
    full_sha = hashlib.sha256(full).hexdigest()
    reduced_sha = hashlib.sha256(reduced).hexdigest()
    devices[0]['files'][0]['sha256'] = transfer_sha

    # bytes, historic role/hash, assigned family, measured marker -> Ci, saved role/hash, CLI exit
    cases = [
        (reduced, None, None, '', True, None, None, None, 2),
        (full, None, None, '', True, 90, True, full_sha, 0),
        (reduced, False, None, '', True, 60, False, reduced_sha, 0),
        (reduced, None, reduced_sha, '', True, 60, False, reduced_sha, 0),
        (reduced, None, full_sha, '', True, None, None, full_sha, 2),
        (reduced, True, full_sha, 'output', True, None, True, full_sha, 2),
        (reduced, True, None, 'output', True, None, True, None, 2),
        (reduced, True, reduced_sha, '', False, None, True, reduced_sha, 2),
        (None, None, None, 'C-f', False, None, True, None, 2),
        (full, False, None, 'output', True, 90, True, full_sha, 0),
        (reduced, None, None, '', False, 60, False, reduced_sha, 0),
        (None, None, None, 'other', True, None, None, None, 2),
        (None, True, full_sha, 'Output', True, None, True, full_sha, 2),
        (None, False, None, 'CV', True, 60, False, None, 2),
        (full, None, full_sha, 'other', True, None, True, full_sha, 2),
    ]
    for family in ('Output', 'output', 'TrAnSfEr', 'tlm'):
        cases.append((None, None, full_sha, family, True, 60, False, full_sha, 2))
    for family in ('cv', 'C-V', 'C-f', 'Cf'):
        cases.append((None, None, None, family, True, None, True, None, 2))
    # Local source evidence does not require a device marker or a prior fingerprint.
    cv = wb.create_sheet('plateau')
    cv.append(['VG [V]', 'C [pF]'])
    for v in range(4):
        cv.append([v, -1])
    wb.save(packed)
    rejected = packed.read_bytes()
    for marked in (False, True):
        for data in (None, b'not an xlsx', reduced, rejected, full):
            for digest in (None, full_sha):
                good = data == full
                cases.append((data, True, digest, '', marked, 90 if good else None, True,
                              full_sha if good else digest, 0 if good else 2))
    for i, (data, role, digest, family, marked, ci, saved_role, saved_sha, code) in enumerate(cases):
        if data is None:
            packed.unlink(missing_ok=True)
        else:
            packed.write_bytes(data)
        devices[0]['geometry'] = {'ciSource': 'CV', 'ci': 90} if marked else {}
        source = {'path': packed.name}
        if role is not None:
            source['expectsCv'] = role
        if digest:
            source['sha256'] = digest
        if family:
            source['family'] = family
        devices[0]['files'][1] = source
        doc = root / 'historic.paramex'
        doc.write_text(json.dumps({'version': 2, 'cohorts': [lot]}))
        for replay in range(3):
            target = root / f'migration-{i}-{replay}'
            p = subprocess.run([exe, '--extract', doc, '--out', target], capture_output=True, timeout=30)
            check_bundle(target, None if ci == 60 else 'CV', ci)
            assert p.returncode == code, (target, p.returncode)
            doc = target / 'session.paramex'
            saved = json.loads(doc.read_text())['cohorts'][0]['substrates'][0]['devices'][0]['files'][1]
            assert (saved.get('expectsCv'), saved.get('sha256') or None) == (saved_role, saved_sha), (target, saved)
            diags = (target / 'Diagnostics.csv').read_text(encoding='utf-8-sig')
            if saved_role is None:
                assert 'Legacy source role unverified' in diags, target
            if saved_role is True and ci is None:
                with (target / 'Diagnostics.csv').open(encoding='utf-8-sig', newline='') as f:
                    diagnostics = list(csv.DictReader(f))
                expected = [(r['Source'], r['Diagnostic']) for r in diagnostics
                            if r['Source'].endswith(packed.name) and 'Expected' in r['Diagnostic']]
                assert expected, target
                book = load_workbook(target / 'results.xlsx', read_only=True)
                rows = book['Diagnostics'].values
                headers = next(rows)
                messages = {(row[headers.index('Source')], row[headers.index('Diagnostic')]) for row in rows}
                assert messages.issuperset(expected), target
                book.close()
            if data is None or saved_role is None:
                assert packed.name in diags, target
        if ci is None and not digest and (saved_role is True or data == reduced) and family in ('', 'output'):
            packed.write_bytes(full)
            target = root / f'restored-original-{i}'
            subprocess.run([exe, '--extract', doc, '--out', target], check=True, capture_output=True, timeout=30)
            check_bundle(target, 'CV', 90)
            saved = json.loads((target / 'session.paramex').read_text())['cohorts'][0]['substrates'][0]['devices'][0]['files'][1]
            assert saved['expectsCv'] is True and saved['sha256'] == full_sha
    print(f'PASS {len(cases)} provenance trajectories, each exported three times; CSV, Excel cells, role and SHA agree')

    # A substitute may normalize A without authenticating the failed source's bytes.
    packed.write_bytes(reduced)
    devices[0]['files'][1] = {'path': packed.name, 'expectsCv': True}
    for mode, ci, geometry in [('Manual', 40, {'ciSource': 'Manual', 'ci': 40}),
                               ('Stack', 885.41878128*4/100, {'ciSource': 'Stack', 'epsilonR': 4, 'thicknessNm': 100}),
                               ('CV', 75, {})]:
        devices[0]['geometry'] = geometry
        if mode == 'CV':
            devices[0]['files'].append({'path': 'replicate.csv'})
        doc = root / 'substitute.paramex'
        doc.write_text(json.dumps({'version': 2, 'cohorts': [lot]}))
        target = root / mode
        saved = extract(doc, target)['cohorts'][0]['substrates'][0]['devices'][0]['files'][1]
        check_bundle(target, mode, ci)
        assert saved['expectsCv'] is True and not saved.get('sha256'), saved

    # Even a valid *different* plateau in the same workbook cannot verify an explicit lot link.
    devices[0]['files'].pop()
    lot['geometry'].update(ciSource='CV', ciPath=packed.name, ciSweep='plateau')
    wb['plateau'].title = 'other'
    for row in list(wb['other'].rows)[1:]:
        row[1].value = 75
    wb.save(packed)
    doc = root / 'pin.paramex'
    doc.write_text(json.dumps({'version': 2, 'cohorts': [lot]}))
    for replay in range(2):
        target = root / f'pin-{replay}'
        saved_lot = extract(doc, target)['cohorts'][0]
        check_bundle(target, 'CV', 75)
        assert not saved_lot['geometry'].get('ci') and saved_lot['geometry']['ciSweep'] == 'plateau'
        assert not saved_lot['substrates'][0]['devices'][0]['files'][1].get('sha256')
        doc = target / 'session.paramex'
    packed.write_bytes(full)
    target = root / 'pin-restored'
    subprocess.run([exe, '--extract', doc, '--out', target], check=True, capture_output=True, timeout=30)
    check_bundle(target, 'CV', 90)
    assert math.isclose(json.loads((target / 'session.paramex').read_text())['cohorts'][0]['geometry']['ci'], 90)
    print('PASS independent normalizations, explicit lot sweep loss and restoration')
