"""CLI identity and bias-structure regression. Arguments: ParamEx.exe, fresh output directory."""
import csv
import json
import math
from pathlib import Path
import subprocess
import sys

exe, root = (Path(arg).resolve() for arg in sys.argv[1:])
root.mkdir()


def run(name, *paths):
    out = root / name
    proc = subprocess.run([exe, '--extract', *paths, '--out', out], capture_output=True, timeout=30)
    assert proc.returncode in (0, 2), (name, proc.stderr)
    with (out / 'Results.csv').open(encoding='utf-8-sig', newline='') as f:
        return list(csv.DictReader(f))


def csv_file(folder, name, columns, rows, *, setup=()):
    folder.mkdir(exist_ok=True)
    p = folder / name
    with p.open('w', encoding='utf-8', newline='') as f:
        w = csv.writer(f)
        w.writerows(setup)
        w.writerow(columns)
        w.writerows(rows)
    return p


columns = ('VG (V)', 'VD (V)', 'ID (A)')
folder = root / 'inputs'
names = ['Chip A', 'Chip_A', 'Chip-A', '試料 α', '試料_α', '試料-α']
files = [csv_file(folder, name+'.csv', columns, [(0, i*.01, i*(j+1)*1e-6) for i in range(21)])
         for j, name in enumerate(names)]
for case, sources in [('forward', files), ('reverse', files[::-1])]:
    detail = run(case, *sources)
    assert {r['Device'] for r in detail} == set(names)
    with (root / case / 'Summary.csv').open(encoding='utf-8-sig', newline='') as f:
        metrics, stats, summary = csv.reader(f)
    count = next(i for i, (m, s) in enumerate(zip(metrics, stats)) if m.startswith('g_ohmic') and s == 'n')
    assert int(summary[count]) == len(names)
    replay = run(case+'-reopened', root / case / 'session.paramex')
    assert {(r['Device'], r['Branch'], r['Value']) for r in replay} == {(r['Device'], r['Branch'], r['Value']) for r in detail}

# Only one eligible transfer/output pair. Two matching suffixes are ambiguous.
base = csv_file(folder, 'D 01.csv', columns, [(i*.1,.1,i*1e-7) for i in range(21)])
comp = csv_file(folder, 'D 01_output.csv', columns, [(0,i*.01,i*1e-6) for i in range(21)])
other = csv_file(folder, 'D 01o.csv', columns, [(0,i*.01,i*2e-6) for i in range(21)])
for n, pair in enumerate(([base, comp], [comp, base])):
    detail = run('pair'+str(n), *pair)
    assert {(r['Device'], r['Family']) for r in detail} == {('D 01','Transfer'), ('D 01','Output')}
assert len({r['Device'] for r in run('ambiguous', other, base, comp)}) == 3

# A folder drop retains all electrical families and reports unrelated sweeps as rejected files.
folder_mix = root / 'mixed-input'
csv_file(folder_mix, 'D.csv', columns, [(i*.1, .1, i*1e-7) for i in range(21)])
csv_file(folder_mix, 'D_output.csv', columns, [(0, i*.01, i*1e-6) for i in range(21)])
csv_file(folder_mix, 'TLM-L10.csv', columns, [(2, i*.01, i*1e-6) for i in range(21)])
for stray, header in [('bias-pad', ('VG', 'Cp [pF]')), ('frequency-pad', ('Frequency [Hz]', 'C [F]'))]:
    csv_file(folder_mix, stray+'.csv', header, [(i, 4) for i in range(3)])
mixed = run('mixed-import', folder_mix)
assert {r['Family'] for r in mixed if r['Metric']} == {'Transfer', 'Output', 'TLM'}
for name in ('bias-pad', 'frequency-pad'):
    rejected, = [r for r in mixed if r['Device'] == name]
    assert rejected['Status'] == 'Err' and not rejected['Metric'] and not rejected['Family']

# Open a v3 document without touching the retired source, then save only current fields.
legacy = root / 'legacy.paramex'
for ci in (40, 0, None):
    geometry = {'areaCm2': .01, 'ciPath': 'absent.csv', 'ciSweep': 'pad', 'ciSource': 'C-f',
                'ciOwner': {'substrate': 'S', 'device': 'D'}}
    if ci is not None:
        geometry['ci'] = ci
    device = {'name': 'D', 'files': [{'path': 'absent.csv', 'family': 'C-f'},
                                     {'path': 'mixed-input/D.csv', 'expectsCv': False}]}
    legacy.write_text(json.dumps({'version': 3, 'referenceHz': 1000, 'cohorts': [{'name': 'Lot',
                    'geometry': geometry, 'substrates': [{'name': 'S', 'devices': [device]}]}]}))
    case = f'legacy-{ci}'
    assert {r['Family'] for r in run(case, legacy)} == {'Transfer'}
    saved = json.loads((root / case / 'session.paramex').read_bytes())
    lot, = saved['cohorts']
    assert lot['geometry'] == ({'ci': 40, 'ciSource': 'Manual'} if ci else {})
    source, = lot['substrates'][0]['devices'][0]['files']
    assert 'expectsCv' not in source and 'referenceHz' not in saved and saved['version'] == 2

# A saved identity and its explicitly grouped repeats survive refiling/export.
session = root / 'forward' / 'session.paramex'
doc = json.loads(session.read_text(encoding='utf-8-sig'))
devices = doc['cohorts'][0]['substrates'][0]['devices']
devices[0]['name'] = 'Explicit ID Δ'
devices[0]['files'] += devices.pop()['files']
refiled = session.with_name('refiled.paramex')
refiled.write_text(json.dumps(doc), encoding='utf-8')
for result in [run('refiled', refiled), run('refiled-replay', root/'refiled'/'session.paramex')]:
    assert len({r['Device'] for r in result}) == len(names)-1
    assert len({r['Source'] for r in result if r['Device'] == 'Explicit ID Δ'}) == 2

# No magnitude or filename hint is required; scaling to SI precedes classification.
for milli in (False, True):
    for sign in (-1, 1):
        for backwards in (False, True):
            tag = f'span-{milli}-{sign}-{backwards}'
            volts = [sign*(.0005+i*.00001) for i in range(21)]
            if backwards:
                volts.reverse()
            units = ('VG (mV)','VD (mV)','ID (µA)') if milli else columns
            rows = [(200, v*1000, v*100) if milli else (.2, v, v*1e-4) for v in volts]
            r, = [r for r in run(tag, csv_file(folder, tag+'.csv', units, rows)) if r['Metric']=='g_ohmic']
            assert r['Family']=='Output' and r['Branch']=='VGS=0.2 V'
            assert r['Unit']=='µS' and math.isclose(float(r['Value']), 100)

joint = csv_file(folder, 'ambiguous-output.csv', columns, [(i*.1,.001+i*.00001,i*1e-6) for i in range(21)])
assert all(not r['Metric'] and r['Status']=='Err' for r in run('joint', joint))
triangle = [*range(21), *range(19, -1, -1)]
joint = csv_file(folder, 'joint-return.csv', columns, [(i*.1,.001+i*.00001,i*1e-6) for i in triangle])
assert all(not r['Metric'] and r['Status']=='Err' for r in run('joint-return', joint))
unknown = csv_file(folder, 'unknown.csv', columns[1:], [(i*.01,i*1e-6) for i in range(21)])
assert {r['Branch'] for r in run('unknown', unknown)} == {'Unspecified gate'}
invalid = csv_file(folder, 'invalid.csv', columns, [('NaN',i*.01,i*1e-6) for i in range(21)])
assert not any(r['Value'] for r in run('invalid', invalid))
print('PASS distinct device counts, companion ambiguity, explicit session replay, narrow signed SI/mV sweeps and unknown conditions')


def easyexpert(tag, axes, rows, nominal=None):
    setup = [('SetupTitle', tag)]
    if nominal is not None:
        setup.append(('Measurement.Bias', 'VDS', *nominal) if isinstance(nominal, tuple)
                     else ('Measurement.Bias', 'VDS', nominal))
    path = csv_file(folder, tag+'.csv', ('DataName', *axes), (('DataValue', *r) for r in rows), setup=setup)
    return run(tag, path)


# A nominal VDS must not merge or relabel two measured ID(VD) curves.
for nominal in (None, .0001):
    rows = [(gate, i*1e-5, gain*i*1e-5) for gate, gain in [(1, 1e-4), (2, 2e-4)] for i in range(1, 22)]
    detail = easyexpert(f'transfer-steps-{nominal}', columns, rows, nominal)
    assert {r['Family'] for r in detail} == {'Output'}
    fits = {r['Branch']: float(r['Value']) for r in detail if r['Metric']=='g_ohmic' and r['Unit']=='µS'}
    assert fits.keys() == {'VGS=1 V', 'VGS=2 V'}
    assert math.isclose(fits['VGS=1 V'], 100) and math.isclose(fits['VGS=2 V'], 200)

# Known linear transfer with a 2 V threshold in channel coordinates. The measured
# fixed drain may be absent, exact, or fluctuating during the gate ramp.
linear = [(i/4, 2e-6*(i/4-2.05) if i >= 9 else 1e-10) for i in range(41)]
for sign in (-1, 1):
    vi = [(sign*vg, sign*amps) for vg, amps in linear]
    for mode in ('declared', 'measured', 'noisy', 'noisy-declared'):
        nominal = (sign*100, 'mV') if 'declared' in mode else None
        if mode == 'declared':
            detail = easyexpert(f'output-{sign}-{mode}', ('VG (V)', 'ID (A)'), vi, nominal)
        else:
            jitter = .0001 if mode.startswith('noisy') else 0.
            rows = [(vg, sign*.1+(i%3-1)*jitter, amps) for i, (vg, amps) in enumerate(vi)]
            detail = easyexpert(f'output-{sign}-{mode}', columns, rows, nominal)
        assert {r['Family'] for r in detail} == {'Transfer'}
        vt, = (r for r in detail if r['Metric']=='VT')
        assert vt['Branch']=='Forward' and math.isclose(float(vt['Value']), sign*2, abs_tol=.001)

# Output without a measured gate must use the declared gate (not a drain
# hold); a measured gate still identifies its own trace.
for measured in (False, True):
    header = ('VD', 'ID') if not measured else ('VG', 'VD', 'ID')
    rows = [((.2,) if measured else ()) + (i*.01,i*1e-6) for i in range(21)]
    tag = f'gate-cell-{measured}'
    path = csv_file(folder, tag+'.csv', header, rows, setup=[('Measurement.Bias', 'VGS', -51, 'mV')])
    fit, = (r for r in run(tag, path) if r['Metric']=='g_ohmic')
    assert fit['Branch'] == ('VGS=0.2 V' if measured else 'VGS=-0.051 V')
    assert math.isclose(float(fit['Value']), 100)

    for index, malformed in enumerate([('Measurement.Bias', 'VGS'), ('VG', '  '), ('FixedVGS', 3, 'mA')]):
        tag = f'gate-invalid-{index}-{measured}'
        result = run(tag, csv_file(folder, tag+'.csv', header, rows, setup=[malformed]))
        assert 'VGS:' in (root/tag/'Diagnostics.csv').read_text(encoding='utf-8')
        if measured:
            fit, = (r for r in result if r['Metric']=='g_ohmic')
            assert fit['Branch']=='VGS=0.2 V' and math.isclose(float(fit['Value']), 100)
        else:
            assert not any(r['Value'] for r in result)

    tag = f'gate-conflict-{measured}'
    path = csv_file(folder, tag+'.csv', header, rows, setup=[('VGS', -51, 'mV'),
                    ('Measurement.Bias', 'VG', -51, 'V'), ('FixedVGS', -.051)])
    result = run(tag, path)
    assert 'Conflicting VGS declarations' in (root/tag/'Diagnostics.csv').read_text(encoding='utf-8')
    if measured:
        fit, = (r for r in result if r['Metric']=='g_ohmic')
        assert fit['Branch']=='VGS=0.2 V' and math.isclose(float(fit['Value']), 100)
    else:
        assert not any(r['Value'] for r in result)

# The ADC can report the same code twice during a single fixed-bias gate ramp.
for sign in (-1, 1):
    for codes in [(-1, -1, 0, 1, 1, 0), (0, 0, 0, 1, 0, -2, 0)]:
        tag = f'quantized-{sign}-{len(codes)}'
        rows = [(sign*vg, sign*.1 + .0001*codes[i % len(codes)], sign*amps)
                for i, (vg, amps) in enumerate(linear)]
        detail = easyexpert(tag, columns, rows, sign*.1)
        assert {r['Family'] for r in detail} == {'Transfer'}
        vt, = (r for r in detail if r['Metric']=='VT')
        assert vt['Branch']=='Forward' and math.isclose(float(vt['Value']), sign*2, abs_tol=.001)
        with (root/tag/'Diagnostics.csv').open(encoding='utf-8-sig', newline='') as f:
            assert not list(csv.DictReader(f))

# Even inside the fixed-drain tolerance, two synchronized ramps are not a hold.
for nominal in (.0011, 1.):
    tag = f'output-joint-{nominal}'
    detail = easyexpert(tag, columns, [(i*.1, .001+i*.00001, i*1e-6) for i in triangle], nominal)
    reject, = detail
    assert reject['Status']=='Err' and not reject['Metric'] and not reject['Family']
    with (root/tag/'Diagnostics.csv').open(encoding='utf-8-sig', newline='') as f:
        diagnostic, = csv.DictReader(f)
    assert 'Both gate and drain vary' in diagnostic['Diagnostic']

# Same narrow range and nominal bias, but distinct drain holds across several
# gate voltages. Even a return to an earlier setpoint must not merge them.
for sign in (-1, 1):
    codes = [-1]*5 + [0] + [1]*5 + [0]
    tag = f'close-holds-{sign}'
    rows = [(sign*vg, sign*.1 + .0001*codes[i % len(codes)], sign*amps)
            for i, (vg, amps) in enumerate(linear)]
    reject, = easyexpert(tag, columns, rows, sign*.1)
    assert reject['Status']=='Err' and not reject['Metric'] and not reject['Family']
    with (root/tag/'Diagnostics.csv').open(encoding='utf-8-sig', newline='') as f:
        diagnostic, = csv.DictReader(f)
    assert 'Both gate and drain vary' in diagnostic['Diagnostic']

# Invalid fixed biases are neither missing data nor valid transfer regimes.
for measured, nominal, jitter in [(0., .1, 0.), (.1, 'unknown', 0.), (.1, -.1, .0001),
                                  (.1, (100, 'mA'), 0.), (.1, ('100 mV', 'V'), 0.)]:
    rows = [(vg, measured+(i%3-1)*jitter, amps) for i, (vg, amps) in enumerate(linear)]
    detail = easyexpert(f'invalid-{measured}-{nominal}', columns, rows, nominal)
    vt, = (r for r in detail if r['Metric']=='VT')
    assert vt['Family']=='Transfer' and vt['Condition']=='Invalid VDS' and not vt['Value']
    assert 'fixed, nonzero drain bias' in vt['Reason']
print('PASS paired multi-step Output, signed fixed/noisy Transfer, joint-ramp diagnostics and invalid VDS')
