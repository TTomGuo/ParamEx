"""Exercise per-gate TLM populations through the release CLI, CSV and typed workbook."""
import json
from math import isclose
from pathlib import Path
import subprocess
import sys
import tempfile

from scientific_oracle import audit_tables


def check(root, exe):
    lots = []
    # Rtot = 1000 + Rsh * L/W. B changes drain bias at gate 2; C is a
    # replicate population, not another gate or device in the length series.
    groups = [('Lot1', 'A', .05, .05, 10000), ('Lot1', 'B', .15, .05, 30000),
              ('Lot1', 'C', .05, .05, 50000), ('Lot2', 'A', .05, .05, 70000),
              ('Holds', 'Low', .05, .05, 10000), ('Holds', 'High', .15, .15, 30000),
              ('Holds', 'Match', .05, .05, 30000)]
    for lot, sub, first, second, sheet in groups:
        if not lots or lots[-1]['name'] != lot:
            lots.append(dict(name=lot, geometry=dict(widthUm=100, ci=20), substrates=[]))
        devices = []
        lots[-1]['substrates'].append(dict(name=sub, devices=devices))
        for length in (10, 20, 30):
            name = f'{lot}-{sub}-{length}.csv'
            rows = ['SetupTitle,Gated TLM']
            if lot == 'Holds':
                bias = '50 mV' if sub == 'Match' else f'{first} V'
                rows.extend([f'Measurement.Bias,VDS,{bias}', 'DataName,VG [V],ID [A]'])
            else:
                rows.append('DataName,VG [V],VD [V],ID [A]')
            for gate, vd in enumerate((first, second), 1):
                inputs = str(gate) if lot == 'Holds' else f'{gate},{vd}'
                rows.append(f'DataValue,{inputs},{vd / (1000 + sheet / gate * length / 100):.17g}')
            (root / name).write_text('\n'.join(rows))
            devices.append(dict(name=str(length), geometry=dict(lengthUm=length), files=[dict(path=name, family='TLM')]))
    session = root / 'population.paramex'
    session.write_text(json.dumps(dict(version=2, cohorts=lots)))
    out = root / 'reports'
    run = subprocess.run([exe, '--extract', session, '--out', out], timeout=30, capture_output=True)
    assert run.returncode == 2, run  # B's two derivative mobilities are explicitly rejected.
    results, summary, _ = audit_tables(out)
    def condition(lot, vd):
        return ('VDS=' if lot == 'Holds' else 'Read VDS=') + f'{vd} V'
    for lot, sub, first, second, sheet in groups:
        for gate, vd in enumerate((first, second), 1):
            metrics = {r['Metric']: r for r in results if (r['Cohort'], r['Substrate'], r['Branch']) ==
                       (lot, sub, f'VGS={gate} V')}
            assert set(metrics) == {'Rsh', 'RcW', 'Rc', '2Rc', 'LT', 'mu0'}
            assert all(r['Condition'] == condition(lot, vd) for r in metrics.values()), metrics['Rsh']
            assert isclose(metrics['Rsh']['Value'], sheet / gate) and metrics['Rsh']['Points'] == 3
            assert (metrics['mu0']['Value'] is None) == (first != second)
    columns = list(zip(*summary[:2]))
    def actual(row, metric, stat):
        return row[next(i for i, (heading, field) in enumerate(columns) if heading.startswith(metric + ' (') and field == stat)]
    expected = {('Lot1', .05, 1): (30000, 2, 0), ('Lot1', .15, 1): (30000, 1, 1),
                ('Lot1', .05, 2): (15000, 3, 1), ('Lot2', .05, 1): (70000, 1, 0), ('Lot2', .05, 2): (35000, 1, 0)}
    for gate in (1, 2):
        expected['Holds', .05, gate] = (20000 / gate, 2, 0)
        expected['Holds', .15, gate] = (30000 / gate, 1, 0)
    assert len(summary) == len(expected) + 2
    for (lot, vd, gate), (mean, n, rejected_mu) in expected.items():
        row, = [r for r in summary[2:] if r[:4] == (lot, 'TLM', condition(lot, vd), f'VGS={gate} V')]
        assert isclose(actual(row, 'Rsh', 'Mean'), mean) and actual(row, 'Rsh', 'n') == n
        assert actual(row, 'Rsh', 'n_rejected') == 0 and actual(row, 'mu0', 'n_rejected') == rejected_mu
        assert actual(row, 'mu0', 'n') == n - rejected_mu


def staircases(root, exe):
    # Each case compares a staircase with a genuine, fluctuating 150 mV hold at
    # the same gates. Two levels alone require setup evidence; three ordered
    # levels do not. Exercise both sides of the old 2 mV span boundary.
    lots = []
    for sign in (-1, 1):
        hold = sign * 150000  # integer microvolts
        for span in (1000, 1998, 2000, 2002):
            for down in (False, True):
                delta = -span if down else span
                levels = [hold, hold + delta // 2, hold + delta]
                lot = f'Case_{hold}_{delta}'
                groups = []
                lots.append(dict(name=lot, geometry=dict(widthUm=100, ci=20), substrates=groups))
                for group, sheet, volts in [('Hold', 10000, [hold, hold+100, hold-100, hold]),
                                            ('Ordered', 30000, levels), ('Declared', 50000, levels[::2])]:
                    devices = []
                    groups.append(dict(name=group, devices=devices))
                    for length in (10, 25, 40):
                        path = root / f'{lot}_{group}_{length}.csv'
                        rows = ['SetupTitle,Gated TLM']
                        if group == 'Hold':
                            rows.append(f'Measurement.Bias,VDS,{hold} uV')
                        elif group == 'Declared':
                            rows.extend(['Measurement.Primary.Source,VD', f'Measurement.Primary.Start,{volts[0]} uV',
                                         f'Measurement.Primary.Stop,{volts[-1]} uV'])
                        rows.append('DataName,VG [V],VD [V],ID [A]')
                        for gate in (1, 2):
                            for v in volts:
                                vd = v / 1e6
                                rows.append(f'DataValue,{gate},{vd},{vd / (1000 + sheet/gate*length/100):.17g}')
                        path.write_text('\n'.join(rows))
                        devices.append(dict(name=str(length), geometry=dict(lengthUm=length),
                                            files=[dict(path=path.name, family='TLM')]))
    session = root / 'staircases.paramex'
    session.write_text(json.dumps(dict(version=2, cohorts=lots)))
    for out in (root/'stairs', root/'reopened'):
        run = subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=45)
        assert run.returncode == 0, run
        records, summary, _ = audit_tables(out)
        sheets = [r for r in records if r['Metric'] == 'Rsh']
        assert len(sheets) == len(lots) * 3 * 2
        for r in sheets:
            gate = int(r['Branch'][4])
            sub = r['Substrate']
            assert r['Condition'].startswith('VDS=' if sub == 'Hold' else 'Sweep VDS='), r
            expected = {'Hold': 10000, 'Ordered': 30000, 'Declared': 50000}[sub]
            assert isclose(r['Value'], expected/gate) and r['Status'] == 'Auto' and r['Points'] == 3
        # The declared and observed sweeps cover the same signed interval. Pool
        # those two only; never pool either with the adjacent noisy hold.
        cols = list(zip(*summary[:2]))
        mean, count, rejected = [cols.index(('Rsh (Ω/□)', field)) for field in ('Mean', 'n', 'n_rejected')]
        assert len(summary) == 2 + len(lots)*2*2
        for row in summary[2:]:
            swept = row[2].startswith('Sweep VDS=')
            assert isclose(row[mean], (40000 if swept else 10000)/int(row[3][4]))
            assert row[count] == (2 if swept else 1) and row[rejected] == 0
        session = out / 'session.paramex'


def drain_evidence(root, exe):
    # Identical signed readbacks; vary only the protocol or acquisition order.
    lots = []
    expected = {}
    for sign in (-1, 1):
        for direction in (-1, 1):
            mid = 150000 * sign  # microvolts
            a, b = mid - 30 * direction, mid + 30 * direction
            levels = [a, mid, b]
            hold = [f'Measurement.Bias,VDS,{mid} uV', 'Measurement.Primary.Source,VG']
            ramp = ['Measurement.Primary.Source,VD', f'Measurement.Primary.Start,{a} uV',
                    f'Measurement.Primary.Stop,{b} uV']
            mapped = ['Channel.VName,VD', f'Measurement.Bias.Source,{mid/1e6}']
            for order, reads in enumerate((levels, [a, b, mid], [b, mid, mid, a])):
                lot = f'Protocol_{sign}_{direction}_{order}'
                subs = []
                lots.append(dict(name=lot, geometry=dict(widthUm=100, ci=20), substrates=subs))
                cases = [('Hold', hold, reads, 10000), ('Sweep', ramp, levels, 30000)]
                if order == 2:
                    cases += [('Mapped', mapped, levels, 30000), ('Unclear', [], [a, b], None),
                              ('Matched', hold, [mid+1400]*3, 10000),
                              ('OffHold', hold, [mid+1600]*3, None), ('Both', hold[:1]+ramp, levels, None),
                              ('OffSweep', ramp, [v+5000 for v in levels], None),
                              ('Backwards', ramp, levels[::-1], None), ('Incomplete', ramp[:2], levels, None)]
                for sub, setup, volts, sheet in cases:
                    expected[lot, sub] = sheet
                    devices = []
                    subs.append(dict(name=sub, devices=devices))
                    for length in (10, 25, 40):
                        path = root / f'{lot}_{sub}_{length}.csv'
                        rows = ['SetupTitle,Gated TLM', *setup, 'DataName,VG,VD [uV],ID']
                        for gate in (1, 2):
                            for v in volts:
                                rows.append(f'DataValue,{gate},{v},{v/1e6/(1000+(sheet or 10000)/gate*length/100):.17g}')
                        path.write_text('\n'.join(rows))
                        devices.append(dict(name=str(length), geometry=dict(lengthUm=length),
                                            files=[dict(path=path.name, family='TLM')]))
    session = root/'protocol.paramex'
    session.write_text(json.dumps(dict(version=2, cohorts=lots)))
    for out in (root/'protocol', root/'protocol-replay'):
        run = subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=45)
        assert run.returncode == 2, run  # deliberately unresolved protocols
        records, summary, diagnostics = audit_tables(out)
        fits = [r for r in records if r['Metric'] == 'Rsh']
        assert len(fits) == 2*len(expected)
        for r in fits:
            sheet = expected[r['Cohort'], r['Substrate']]
            if sheet is None:
                assert r['Condition'] == 'Unknown VDS' and r['Value'] is None and r['Status'] == 'Err', r
                assert any(r['Substrate'] == d['Substrate'] and r['Cohort'] == d['Cohort'] and
                           ('Ambiguous TLM' in d['Diagnostic'] or 'TLM drain setup' in d['Diagnostic'])
                           for d in diagnostics), r
            else:
                assert r['Condition'].startswith('VDS=' if sheet == 10000 else 'Sweep VDS='), r
                assert isclose(r['Value'], sheet/int(r['Branch'][4])) and r['Points'] == 3, r
        cols = list(zip(*summary[:2]))
        m, n, err = [cols.index(('Rsh (Ω/□)', k)) for k in ('Mean', 'n', 'n_rejected')]
        labels = {}
        for lot in lots:
            family, order = lot['name'].rsplit('_', 1)
            for gate in (1, 2):
                rows = [r for r in summary[2:] if r[0] == lot['name'] and r[3] == f'VGS={gate} V' and r[n]]
                held, swept = sorted(rows, key=lambda r: r[m])
                count = 2 if order == '2' else 1
                assert isclose(held[m], 10000/gate) and (held[n], held[err]) == (count, 0)
                assert isclose(swept[m], 30000/gate) and (swept[n], swept[err]) == (count, 0)
                if count == 1:  # Permuting only hold readbacks doesn't even change the labels.
                    conditions = (held[2], swept[2])
                    assert labels.setdefault((family, gate), conditions) == conditions
        session = out/'session.paramex'


def endpoint_units(root, exe):
    lots = []
    for sign in ('+', '-'):
        for reverse in (False, True):
            lot = f'Endpoints{sign}{int(reverse)}'
            subs = []
            lots.append(dict(name=lot, geometry=dict(widthUm=100, ci=20), substrates=subs))
            volts = [float(sign + v) for v in ('.05097', '.051', '.05103')]
            if reverse:
                volts.reverse()
            v = sign + '.051 V'
            adjacent = sign + '.051000000000000004 V'  # next representable magnitude
            aliases = [sign + s for s in ('51 mV', '5.10E+4 µV', '51000 μV', '510000e-1 uV')]
            for sub, sheet in [('Held', 10000), ('Control', 20000), ('NextHold', 50000),
                               ('NextSweep', 30000), ('Observed', 40000)]:
                devices = []
                subs.append(dict(name=sub, devices=devices))
                for i, length in enumerate((10, 20, 30, 40)):
                    extension = 'tsv' if i % 2 else 'csv'
                    path = root / f'{lot}-{sub}-{length}.{extension}'
                    rows = ['SetupTitle,Gated TLM']
                    if sub != 'Observed':
                        start, stop = {'Held': (aliases[i], v), 'Control': (v, v),
                                       'NextHold': (adjacent, adjacent), 'NextSweep': (v, adjacent)}[sub]
                        if reverse:
                            start, stop = stop, start
                        rows += ['Measurement.Primary.Source,VD', f'Measurement.Primary.Start,{start}',
                                 f'Measurement.Primary.Stop,{stop}']
                    rows.append('DataName,VG,VD,ID')
                    for gate in (1, 2):
                        for vd in volts:
                            rows.append(f'DataValue,{gate},{vd},{vd/(1000+sheet/gate*length/100):.17g}')
                    text = '\n'.join(rows)
                    path.write_text(text.replace(',', '\t') if extension == 'tsv' else text, encoding='utf-8')
                    devices.append(dict(name=str(length), geometry=dict(lengthUm=length),
                                        files=[dict(path=path.name, family='TLM')]))
    session = root/'endpoints.paramex'
    session.write_text(json.dumps(dict(version=2, cohorts=lots)))
    for out in (root/'units', root/'units-reopened'):
        run = subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=45)
        assert run.returncode == 0, run
        records, summary, diagnostics = audit_tables(out)
        assert not diagnostics
        cols = list(zip(*summary[:2]))
        m, n, err = [cols.index(('Rsh (Ω/□)', k)) for k in ('Mean', 'n', 'n_rejected')]
        assert len(summary) == 2 + len(lots)*2*3
        for lot in lots:
            minus = '-' if '-' in lot['name'] else ''
            for gate in (1, 2):
                branch = f'VGS={gate} V'
                fits = {r['Substrate']: r for r in records if r['Metric'] == 'Rsh' and
                        (r['Cohort'], r['Branch']) == (lot['name'], branch)}
                for subs, prefix, sheets in [(('Held', 'Control'), f'VDS={minus}0.051 V', (10000, 20000)),
                                             (('NextHold',), f'VDS={minus}0.051000000000000004 V', (50000,)),
                                             (('NextSweep', 'Observed'), 'Sweep VDS=', (30000, 40000))]:
                    label = fits[subs[0]]['Condition']
                    assert label.startswith(prefix), label
                    for sub, sheet in zip(subs, sheets):
                        fit = fits[sub]
                        assert fit['Condition'] == label and fit['Status'] == 'Auto' and fit['Points'] == 4
                        assert isclose(fit['Value'], sheet/gate)
                    row, = [r for r in summary[2:] if r[:4] == (lot['name'], 'TLM', label, branch)]
                    assert isclose(row[m], sum(sheets)/len(subs)/gate) and (row[n], row[err]) == (len(subs), 0)
        session = out/'session.paramex'


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='ParamEx TLM populations ') as temp:
        exe = Path(sys.argv[1]).resolve()
        check(Path(temp), exe)
        staircases(Path(temp), exe)
        drain_evidence(Path(temp), exe)
        endpoint_units(Path(temp), exe)
    print('Per-gate TLM population matrix passed (CSV and typed Excel).')
