"""Check the mixed-bias counterexample and an equivalent-units control on the release CLI."""
import csv
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile


def extract(root, name, conditions, repeats=(), readback=None):
    devices = []
    for length, bias, vd in conditions:
        path = root / f'unit-{length}.csv'  # Supply length explicitly, not by path inference.
        rows = ['SetupTitle,Gated TLM', 'Measurement.Bias,VDS' + (f',{bias}' if bias is not None else ''), *repeats,
                'DataName,VG [V],ID [A]' + (',VD [V]' if readback is not None else '')]
        for gate in (1, 2):
            resistance = 1000 + 100 * length / gate + (700 / gate if vd == .15 else 0)
            rows.append(f'DataValue,{gate},{vd / resistance:.17g}' + (f',{readback}' if readback is not None else ''))
        path.write_text('\n'.join(rows))
        devices.append({'name': f'D{length}', 'geometry': {'lengthUm': length},
                        'files': [{'path': path.name, 'family': 'TLM'}]})
    session = root / f'{name}.paramex'
    session.write_text(json.dumps({'version': 2, 'tlmFallbackVds': .051, 'cohorts': [{'name': 'Audit', 'geometry': {'widthUm': 100, 'ci': 20},
        'substrates': [{'name': 'S', 'devices': devices}]}]}))
    out = root / name
    run = subprocess.run([exe, '--extract', session, '--out', out], timeout=25, capture_output=True)
    with (out / 'Results.csv').open(encoding='utf-8', newline='') as handle:
        fits = [r for r in csv.DictReader(handle) if r['Metric'] == 'Rsh']
    print(name, 'exit', run.returncode, [(r['Branch'], r['Value'], r['Status'], r['Points']) for r in fits], flush=True)
    assert len(fits) == 2
    return run.returncode, fits, (out / 'Diagnostics.csv').read_text(encoding='utf-8')


exe = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory(prefix='ParamEx TLM conditions ') as work:
    root = Path(work)
    series = [(10, '.05', .05), (20, '.05', .05), (30, '.15', .15), (40, '.15', .15)]
    for name, subset in [('50mV', series[:2]), ('150mV', series[2:]), ('mixed', series)]:
        code, fits, diagnostics = extract(root, name, subset)
        assert code == 2 and all(r['Status'] == 'Err' and not r['Value'] for r in fits)
        if name == 'mixed':
            assert 'Mixed TLM drain conditions' in diagnostics
    # Same physical hold: separate CSV unit cell, explicit volts, inline millivolts.
    code, fits, diagnostics = extract(root, 'same', [(10, '51,mV', .051), (20, '.051 V', .051), (30, '51 mV', .051)])
    assert code == 0 and all(r['Status'] == 'Auto' and r['Points'] == '3' for r in fits), diagnostics
    expected = {'VGS=1 V': 10000, 'VGS=2 V': 5000}
    assert {r['Branch'] for r in fits} == expected.keys()
    assert all(math.isclose(float(r['Value']), expected[r['Branch']]) for r in fits)

    # The first length has a unit but no magnitude. Dropping an empty CSV cell
    # must not drop that length's measured VD, or substitute the session hold.
    for i, missing in enumerate((',mV', 'mV')):
        code, fits, diagnostics = extract(root, f'unit-only-{i}',
            [(10, missing, .05), (20, '50 mV', .05), (30, '.05 V', .05)], readback=.05)
        assert code == 2 and "VDS: Invalid voltage magnitude ''; using measured column only." in diagnostics
        assert all(r['Points'] == '3' and r['Status'] == 'Auto' and
                   math.isclose(float(r['Value']), expected[r['Branch']]) for r in fits)

    # Neither an inherited fallback, a channel nominal, nor a later duplicate
    # can select one of two declarations. Only usable measured VD can rescue it.
    for middle in ('FixedVDS,51 V', 'FixedVDS,unknown', 'Measurement.Bias,VD', None):
        bias = '51,mV' if middle else None
        channel = ('Channel.VName,VD', 'Measurement.Bias.Source,.051')
        repeats = (*channel, middle, 'VDS,.051') if middle else channel
        for readback in (None, 'unknown', .051):
            code, fits, diagnostics = extract(root, f'repeat-{middle}-{readback}',
                [(n, bias, .051) for n in (10,20,30)], repeats, readback)
            reason = 'Conflicting VDS declarations' if middle else 'Invalid voltage magnitude'
            assert code == 2 and reason in diagnostics
            if readback == .051:
                assert all(r['Condition'] == 'Read VDS=0.051 V' and r['Status'] == 'Auto' and
                           math.isclose(float(r['Value']), expected[r['Branch']]) for r in fits)
            else:
                assert all(not r['Value'] and r['Status'] == 'Err' for r in fits)
