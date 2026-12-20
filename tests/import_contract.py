"""Cross-format import contract. Arguments: ParamEx.exe, fresh scratch directory."""
import csv
import json
import math
from pathlib import Path
import subprocess
import sys
from zipfile import ZipFile

from openpyxl import Workbook
from scientific_oracle import audit_tables

exe, root = (Path(arg).resolve() for arg in sys.argv[1:])
root.mkdir()


def measurement(folder, name, route, setup, header, samples):
    path = folder / (name + ('.xlsx' if route in ('flat', 'pair') else '.tsv' if route == 'tsv' else '.csv'))
    if route in ('flat', 'pair'):
        book = Workbook()
        sheet = book.active
        sheet.title = 'Setup' if route == 'pair' else name
        for row in setup:
            sheet.append(row)
        if route == 'pair':
            sheet = book.create_sheet('List')
        for row in [header, *samples]:
            sheet.append(row)
        book.save(path)
    else:
        with path.open('w', encoding='utf-8', newline='') as stream:
            writer = csv.writer(stream, delimiter='\t' if route == 'tsv' else ',')
            if route == 'easy':
                writer.writerow(['SetupTitle', name])
                writer.writerows([['MetaData', *r] for r in setup])
                writer.writerow(['DataName', *header])
                writer.writerows([['DataValue', *r] for r in samples])
            else:
                writer.writerows([*setup, header, *samples])
    return {'name': name, 'files': [{'path': path.name}]}


def check(route, case):
    folder = root / (route+'-'+case)
    folder.mkdir()
    dims = [['Width [mm]', '.2'], ['W', 200, None, 'µm'], ['Length', .02, 'mm'], ['L_um', 20],
            ['FixedVDS', -20000, 'mV'], ['Measurement.Bias', 'V_DS', '-2e1 V']]
    problems = []
    if case == 'bad-width':
        dims.append(['Width', 200, 'furlongs'])
        problems.append('Conflicting W_um declarations')
    if case == 'mapped-conflict':
        dims[-2:] = [['Channel.VName', 'VG', 'VD'], ['Measurement.Bias.Source', 0, -20],
                     ['Measurement.Bias.Source', 0, -10], ['Measurement.Bias.Source', 0, -20]]
        problems.append('Conflicting VDS declarations')
    if case == 'bad-ci':
        dims.extend([['Ci [nF/cm²]', 40], ['Ci', 4000, 'pF/mm²'], ['Ci', 40]])
        problems.append('Conflicting Ci declarations')
    if case == 'reverse':
        dims.reverse()
    # Signed saturation law, beta/2 = 1e-7 A/V², Ci=40 nF/cm², W/L=10 => mobility 0.5.
    sample = []
    for i in range(-12, 21):
        t = i/2
        sample.append([-t, -1e-7*(10**(t-1) if t < 1 else t*t), 1e-12])
    header = ['VG [V]', 'ID [A]', 'IG [A]']
    if case == 'timestamp':
        header.insert(0, 'Timestamp')
        sample = [['10:00', *row] for row in sample]
    devices = [measurement(folder, 'TFT', route, dims, header, sample)]
    # The gate declaration is also a column alias. Conflict may use a measured gate only.
    gates = [['VGS', 200, 'mV'], ['Measurement.Bias', 'VG', '.2 V']]
    if case == 'recover':
        gates.append(['FixedVGS', .3])
        problems.append('Conflicting VGS declarations')
    devices.append(measurement(folder, 'Drain', route, gates, ['VDS', 'VG', 'ID [µA]'],
                               [[i/100, .2, i if i < 10 else 10 + .1*(i-10)] for i in range(21)]))
    for length in (10, 20, 30):
        setup = [['Length [µm]', length], ['Width', .1, 'mm'], ['VDS', 51, 'mV']]
        if case == 'bad-length' and length == 10:
            setup.append(['Length', None])  # Must not guess from L10 filename or lot default.
            problems.append('Conflicting L_um declarations')
        # Repeat acquisitions to distinguish real setpoints from single noisy readbacks.
        axis = [51, 125] if length == 30 else ['0.051000000000000004' if case == 'adjacent' else '.051', '.125']
        tlm = measurement(folder, f'L{length}', route, setup, ['VG [mV]' if length == 30 else 'VG', 'ID'],
                          [[x, .051/(1000+100*length/v)] for v, x in enumerate(axis, 1) for _ in range(2)])
        tlm['files'][0]['family'] = 'TLM'
        devices.append(tlm)
    session = folder / 'input.paramex'
    session.write_text(json.dumps({'version': 2, 'tlmFallbackVds': -20, 'cohorts': [{'name': 'Lot', 'geometry': {
        'widthUm': 100, 'lengthUm': 10, 'ci': 40}, 'substrates': [{'name': 'S', 'devices': devices}]}]}))
    first = None
    for phase in ('import', 'reopen', 'reopen2'):
        out = folder / phase
        rc = subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=30).returncode
        results, summary, diagnostics = audit_tables(out)
        assert first is None or first == (results, summary, diagnostics, rc), (folder, phase)
        first = results, summary, diagnostics, rc
        session = out / 'session.paramex'
        assert {r['Device'] for r in results} == {d['name'] for d in devices} | {'Length series'}
        assert rc == (2 if problems or case == 'adjacent' else 0) and all(any(p in r['Diagnostic'] for r in diagnostics) for p in problems), (folder, diagnostics)
        mu, = [r for r in results if r['Metric'] == 'mu_sat']
        assert mu['Device'] == 'TFT' and mu['Condition'] == ('Invalid VDS' if case == 'mapped-conflict' else 'VDS=-20 V')
        if case in ('bad-width', 'bad-ci', 'mapped-conflict'):
            assert mu['Value'] is None, mu
        else:
            assert mu['Status'] == 'Auto' and math.isclose(mu['Value'], .5), mu
        conductance, = [r for r in results if r['Metric'] == 'g_ohmic']
        assert conductance['Branch'] == 'VGS=0.2 V' and math.isclose(conductance['Value'], 100)
        sheets = {r['Branch']: r for r in results if r['Metric'] == 'Rsh'}
        branches = ['VGS=0.051 V', 'VGS=0.125 V']
        if case == 'adjacent':
            split = sheets.pop('VGS=0.051000000000000004 V')
            assert split['Status'] == 'Err' and split['Value'] is None
        assert sheets.keys() == set(branches)
        for v, branch in enumerate(branches, 1):
            r = sheets[branch]
            if case == 'bad-length' or (case == 'adjacent' and v == 1):
                assert r['Value'] is None and r['Status'] == 'Err'
            else:
                assert r['Points'] == 3 and math.isclose(r['Value'], 10000/v), r


def check_cell_values():
    # Only the final current changes. Joining two separate values would create a plausible 1.03 µS fit.
    pairs = [(0, 0), (.05, 1), (.1, 2), (.2, 4), (.7, 7.7), (.8, 7.8), (.9, 7.9), (1, 8)]
    measurement(root, 'Output', 'flat', [], ['VG', 'VD [V]', 'ID [uA]'], [[5, v, i] for v, i in pairs])
    with ZipFile(root / 'Output.xlsx') as source:
        parts = {name: source.read(name) for name in source.namelist()}
    sheet = 'xl/worksheets/sheet1.xml'
    original = parts[sheet]
    cell = b'<c r="C9" t="n"><v>8</v></c>'
    assert original.count(cell) == 1
    for name, replacement in [
        ('rich', b'<c r="C9" t="inlineStr"><is><r><t>8</t></r><r><t>.01</t></r></is></c>'),
        ('duplicate', b'<c r="C9" t="inlineStr"><is><t>8</t></is><is><t>.01</t></is></c>'),
        ('stray', b'<c r="C9" t="n"><t>8</t><t>.01</t></c>'),
    ]:
        path, out = root / (name + '.xlsx'), root / name
        parts[sheet] = original.replace(cell, replacement)
        with ZipFile(path, 'w') as book:
            for member, data in parts.items():
                book.writestr(member, data)
        rc = subprocess.run([exe, '--extract', path, '--out', out], capture_output=True, timeout=30).returncode
        results, summary, diagnostics = audit_tables(out)
        if name == 'rich':
            assert rc == 0 and not diagnostics
            gds, = (r for r in results if r['Metric'] == 'gds')
            assert gds['Unit'] == 'µS' and math.isclose(gds['Value'], 1.03)
        else:
            assert rc == 2 and [d['Diagnostic'] for d in diagnostics] == ['Malformed workbook XML'], name
            error, = results
            assert error['Status'] == 'Err' and all(error[k] in (None, '') for k in ('Family', 'Metric', 'Value'))
            assert len(summary) == 2  # Headers only.


check_cell_values()
print('PASS XLSX rich runs, duplicate inline values and stray numeric-cell text')
for route in ('csv', 'tsv', 'flat', 'pair', 'easy'):
    for case in ('baseline', 'timestamp', 'reverse', 'bad-width', 'bad-ci', 'bad-length', 'recover', 'mapped-conflict', 'adjacent'):
        check(route, case)
    print('PASS', route, '9 cases, initial export and two reopens')
