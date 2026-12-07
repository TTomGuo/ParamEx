"""Cross-format import contract. Arguments: ParamEx.exe, fresh scratch directory."""
import csv
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys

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
    area = [['Area', .01, None, 'mm²', None], ['gateAREA', '1e4 μm^2']]
    dims = [['Width [mm]', '.2'], ['W', 200, None, 'µm'], ['Length', .02, 'mm'], ['L_um', 20],
            ['FixedVDS', -20000, 'mV'], ['Measurement.Bias', 'V_DS', '-2e1 V']]
    ancillary = case != 'baseline'
    problems = []
    if case in ('conflict', 'override'):
        area[1] = ['area_cm2', .01]
        problems.append('Conflicting area declarations')
    if case in ('invalid-first', 'invalid-last'):
        area.insert(0 if case == 'invalid-first' else len(area), ['Area', None, 'mm²'])
        problems.append('Conflicting area declarations')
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
    if case == 'scalar':
        area.insert(0, ['Measurement.Primary.Start', None, 'V', 'C'])
        problems.append('Unsupported voltage unit')
    if case == 'reverse':
        area.reverse()
        dims.reverse()
    header = (['Timestamp'] if ancillary else []) + ['V', 'Cp [pF]']
    if case == 'header-units':
        header[-1] += ' (nF)'
        problems.append('Conflicting unit in column Cp [pF] (nF)')
    rows = [([f'10:00:0{i}'] if ancillary else []) + [i, 4] for i in range(6)]
    cap = measurement(folder, 'Cap', route, [['Date/Time', '2026-01-01 09:30'], ['Channel.VName', 'VG', 'VD'],
                                             ['Measurement.Bias.Source', 0, 0], *area], header, rows)
    neighbor = measurement(folder, 'Neighbor', route, [['Area', .0001]], ['V', 'Cp [pF]'], [r[-2:] for r in rows])
    if case == 'override':
        cap['geometry'] = {'areaCm2': .0001}
    # Signed saturation law, beta/2 = 1e-7 A/V², Ci=40 nF/cm², W/L=10 => mobility 0.5.
    sample = []
    for i in range(-12, 21):
        t = i/2
        sample.append([-t, -1e-7*(10**(t-1) if t < 1 else t*t), 1e-12])
    tft = measurement(folder, 'TFT', route, dims, ['VG [V]', 'ID [A]', 'IG [A]'], sample)
    devices = [cap, tft, neighbor]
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
    session.write_text(json.dumps({'version': 2, 'fallbackVds': -20, 'cohorts': [{'name': 'Lot', 'geometry': {
        'widthUm': 100, 'lengthUm': 10, 'areaCm2': .01}, 'substrates': [{'name': 'S', 'devices': devices}]}]}))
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
        bad = case in ('conflict', 'invalid-first', 'invalid-last', 'header-units')
        for r in results:
            if r['Metric'] == 'Ci':
                if bad and r['Device'] == 'Cap':
                    assert r['Status'] == 'Err' and r['Value'] is None
                else:
                    assert r['Status'] == 'Auto' and r['Points'] == 6 and math.isclose(r['Value'], 40)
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
        cols = list(zip(*summary[:2]))
        cv, = [row for row in summary[2:] if row[1] == 'CV']
        mean, n, rejected = [cv[cols.index(('Ci (nF/cm²)', k))] for k in ('Mean', 'n', 'n_rejected')]
        assert math.isclose(mean, 40) and (n, rejected) == (2-int(bad), int(bad))


for route in ('csv', 'tsv', 'flat', 'pair', 'easy'):
    for case in ('baseline', 'timestamp', 'scalar', 'reverse', 'conflict', 'invalid-first', 'invalid-last', 'override', 'bad-width',
                 'bad-ci', 'bad-length', 'recover', 'mapped-conflict', 'header-units', 'adjacent'):
        check(route, case)
    print('PASS', route, '15 cases, initial export and two reopens')


# A saved normalization pin names a physical sweep, not the spelling of a control record.
folder = root / 'packed'
folder.mkdir()
source = folder / 'Packed.csv'
packed = ''.join(f'SetupTitle,{name}\nMetaData,Area,.01,{unit}\nDataName,Timestamp,V,Cp [pF] (pF)\n'
                 + ''.join(f'DataValue,10:00,{i},4\n' for i in range(6))
                 for name, unit in [('First', 'mm²'), ('Second', 'cm²')])
source.write_text(packed, encoding='utf8')
session = folder / 'input.paramex'
session.write_text(json.dumps({'version': 2, 'cohorts': [{'name': 'Lot', 'geometry': {
    'ciSource': 'CV', 'ciPath': source.name, 'ciSweep': 'First'}, 'substrates': [{'name': 'S', 'devices': [
        {'name': 'Cap', 'files': [{'path': source.name}]},
        {'name': 'TFT', 'files': [{'path': '../csv-baseline/TFT.csv', 'family': 'Transfer'}]}]}]}]}))
for phase in range(6):
    if phase == 3:
        # A fingerprinted session must reject edited bytes. Compare separately imported
        # encodings, each with the same pin and two fingerprint-checked reopens.
        session = folder / 'input.paramex'
        changed = packed
        for tag in ('SetupTitle', 'MetaData', 'DataName', 'DataValue'):
            changed = changed.replace(tag+',', ' '+tag.swapcase()+' ,')
        source.write_text(' , "" ,\n' + changed.replace('First\n', 'First,,\n'), encoding='utf8')
    out = folder / str(phase)
    rc = subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=30).returncode
    results, summary, diagnostics = audit_tables(out)
    assert rc == 0 and not diagnostics, diagnostics
    ci = {r['Sweep']: r for r in results if r['Metric'] == 'Ci'}
    assert ci.keys() == {'First', 'Second'}
    for name, value in [('First', 40), ('Second', .4)]:
        assert ci[name]['Points'] == 6 and ci[name]['Status'] == 'Auto' and math.isclose(ci[name]['Value'], value)
    mu, = [r for r in results if r['Metric'] == 'mu_sat']
    assert mu['Status'] == 'Auto' and math.isclose(mu['Value'], .5)
    cv, = [r for r in summary[2:] if r[1] == 'CV']
    cols = list(zip(*summary[:2]))
    assert math.isclose(cv[cols.index(('Ci (nF/cm²)', 'Mean'))], 20.2) and cv[cols.index(('Ci (nF/cm²)', 'n'))] == 1
    session = out / 'session.paramex'
    geometry = json.loads(session.read_text())['cohorts'][0]['geometry']
    assert geometry['ciSweep'] == 'First' and math.isclose(geometry['ci'], 40)
print('PASS packed sweep identities, device mean and pinned mobility after source re-encoding and two reopens')

# A damaged middle acquisition occupies its original name, but cannot verify a pin.
# Two intact plateaus both give 40; substituting either one for the lost pin is wrong.
for ext, sep in [('csv', ','), ('tsv', '\t')]:
    cap = folder / ('Slots.' + ext)
    data = ('SetupTitle,First\nArea,.01,mm2\nDataName,V,Cp [pF]\n' +
            ''.join(f'DataValue,{v},4\n' for v in range(3)) +
            'Area,.01,cm2\nDataNam,V,Cp [pF]\n' + ''.join(f'DataValue,{v},400\n' for v in range(3)) +
            'DataName,V,Cp [pF]\n' + ''.join(f'DataValue,{v},400\n' for v in range(3)))
    for pin, ambiguous in [('First', False), ('First [2]', False), ('Late', True)]:
        # Even an explicit later title cannot prove the occurrence number of a lost name.
        text = ('SetupTitl,Late\nDataName,V,Cp\nDataValue,0,2\n' + data.replace('First', 'Late')) if ambiguous else data
        cap.write_text(text.replace(',', sep))
        session = folder / 'slots.paramex'
        doc = json.loads((folder / 'input.paramex').read_text())
        lot, = doc['cohorts']
        lot['geometry'].update(ciPath=cap.name, ciSweep=pin)
        lot['substrates'][0]['devices'][0]['files'][0]['path'] = cap.name
        session.write_text(json.dumps(doc))
        for phase in range(3):
            out = folder / f'{ext}-{pin}-{phase}'
            assert subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=30).returncode == 2
            results, _, diagnostics = audit_tables(out)
            ci = {r['Sweep']: r for r in results if r['Metric'] == 'Ci'}
            title = 'Late' if ambiguous else 'First'
            assert ci.keys() == {title, title+' [3]'} and all(math.isclose(r['Value'], 40) and r['Points'] == 3 for r in ci.values())
            mu, = [r['Value'] for r in results if r['Metric'] == 'mu_sat']
            assert (mu is None if pin != 'First' else math.isclose(mu, .5))
            assert any('DataName' in d['Diagnostic'] for d in diagnostics)
            assert any('Expected linked capacitance sweep' in d['Diagnostic'] for d in diagnostics) == (pin != 'First')
            session = out / 'session.paramex'
            assert json.loads(session.read_text())['cohorts'][0]['geometry']['ciSweep'] == pin
print('PASS scoped CSV/TSV plateaus; intact and unavailable pins after two reopens')

# A decoder error can coexist with usable sweeps, but cannot establish a whole-file
# fingerprint. The next replay must still accept restoration of the complete source.
cap = folder / 'Torn.csv'
prefix = b'SetupTitle,First\nArea,.01,mm2\nDataName,V,Cp [pF]\nDataValue,0,4\nDataValue,1,4\nDataValue,2,4\n'
later = b'SetupTitle,First\nArea,.01,cm2\nDataName,V,Cp [pF]\nDataValue,0,80\nDataValue,1,80\nDataValue,2,"80'
restored = prefix + later + b'"'
digest = hashlib.sha256(restored).hexdigest()
for case, pin in [('base', ''), ('early', 'First'), ('late', 'First [2]'), ('historic', 'First')]:
    cap.write_bytes(prefix + later)
    session = folder / 'torn.paramex'
    doc = json.loads((folder / 'input.paramex').read_text())
    lot, = doc['cohorts']
    lot['geometry'] = {'ciSource': 'CV'}
    if pin:
        lot['geometry'].update(ciPath=cap.name, ciSweep=pin)
    file = lot['substrates'][0]['devices'][0]['files'][0]
    file.update(path=cap.name, expectsCv=True)
    if case == 'historic':
        file['sha256'] = digest
    session.write_text(json.dumps(doc))
    for phase in range(4):
        complete = phase == 3
        mismatch = not complete and case == 'historic'
        if complete:
            cap.write_bytes(restored)
        out = folder / f'torn-{case}-{phase}'
        rc = subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=30).returncode
        results, summary, diagnostics = audit_tables(out)
        assert rc == (0 if complete else 2)
        ci = {r['Sweep']: r for r in results if r['Metric'] == 'Ci'}
        assert ci.keys() == (set() if mismatch else {'First', 'First [2]'} if complete else {'First'})
        for name, r in ci.items():
            assert r['Points'] == 3 and r['Status'] == 'Auto' and math.isclose(r['Value'], 40 if name == 'First' else 8)
        if ci:
            cv, = [r for r in summary[2:] if r[1] == 'CV']
            cols = list(zip(*summary[:2]))
            mean, n, rejected = [cv[cols.index(('Ci (nF/cm²)', k))] for k in ('Mean', 'n', 'n_rejected')]
            assert math.isclose(mean, 24 if complete else 40) and (n, rejected) == (1, 0)
        mu, = [r['Value'] for r in results if r['Metric'] == 'mu_sat']
        if mismatch or (not complete and case == 'late'):
            assert mu is None
        else:
            assert math.isclose(mu, 20/24 if complete and not pin else 2.5 if case == 'late' else .5)
        if not complete:
            why = 'SHA-256 differs' if mismatch else 'Line 12: Unterminated quoted cell (block: First [2])'
            assert any(d['Source'].endswith(cap.name) and why in d['Diagnostic'] for d in diagnostics)
        session = out / 'session.paramex'
        lot, = json.loads(session.read_text())['cohorts']
        saved = lot['substrates'][0]['devices'][0]['files'][0]
        assert lot['geometry'].get('ciSweep', '') == pin and saved['expectsCv'] is True
        assert (saved.get('sha256') or None) == (digest if complete or mismatch else None)
print('PASS closed prefixes, partial and unavailable pins, SHA mismatch and restoration after two reopens')
