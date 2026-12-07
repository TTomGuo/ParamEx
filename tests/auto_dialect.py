"""Auto import provenance oracle. Arguments: ParamEx.exe, fresh scratch directory."""
import csv
import hashlib
import io
import itertools
import json
from pathlib import Path
import subprocess
import sys

from scientific_oracle import audit_tables

exe, root = (Path(arg).resolve() for arg in sys.argv[1:])
root.mkdir()


def records(sep, rows, quoting=csv.QUOTE_MINIMAL):
    stream = io.StringIO(newline='')
    csv.writer(stream, delimiter=sep, quoting=quoting).writerows(rows)
    return stream.getvalue()


def sweep(name, pf):
    return [['SetupTitle', name], ['Area', '.01', 'mm2'], ['DataName', 'V', 'Cp [pF]'],
            *(['DataValue', v, pf] for v in range(3))]


def check(case, ext, text, expected, rc, problem=None):
    d = root / f'{case}-{ext}'
    d.mkdir()
    source = d / ('Cap.' + ext)
    raw = text.encode()
    source.write_bytes(raw)
    session = d / 'input.paramex'
    session.write_text(json.dumps({'version': 2, 'cohorts': [{'name': 'Lot', 'geometry': {
        'ciSource': 'CV', 'ciPath': source.name, 'ciSweep': 'First'}, 'substrates': [{'name': 'S',
        'devices': [{'name': 'Cap', 'files': [{'path': source.name}]}]}]}]}))
    out = d / 'out'
    got = subprocess.run([exe, '--extract', session, '--out', out], capture_output=True, timeout=20).returncode
    rows, _, diagnostics = audit_tables(out)
    actual = [(r['Sweep'], round(r['Value'], 6), r['Points']) for r in rows if r['Metric'] == 'Ci' and r['Value'] is not None]
    assert got == rc and actual == expected, (d, got, actual, diagnostics)
    assert not problem or any(problem in r['Diagnostic'] for r in diagnostics), (d, diagnostics)
    lot, = json.loads((out / 'session.paramex').read_bytes())['cohorts']
    file, = lot['substrates'][0]['devices'][0]['files']
    assert file['sha256'] == (hashlib.sha256(raw).hexdigest() if rc == 0 else ''), (d, file)


values = [('First', 40., 3), ('Repeat', 60., 3)]
for sep, count, paste, layout in itertools.product(',\t', range(3), ('tag', 'flat', 'prose'), range(3)):
    other = ',' if sep == '\t' else '\t'
    explicit = 'tsv' if sep == '\t' else 'csv'
    ref = records(other, sweep('First', 8) if paste == 'tag' else [['V', 'Cp [pF]'], [0, 8], [1, 8]])
    payload = '\r\n' + (ref if paste != 'prose' else 'check "zero"\r\n') + 'Comment' + other + 'reference'
    key = ['Date' + other + ' time', '站点: оператор', 'a' + other + 'b'][layout]
    lead = [key, 'note: "α"\r\nleft' + other]
    if layout == 1:
        lead.insert(1, 'rack' + other + 'stage')
    meta = [lead, ['備考', payload]]
    note = records(sep, meta, csv.QUOTE_ALL if layout == 2 else csv.QUOTE_MINIMAL)
    real = [row for n, pf in [('First', 4), ('Repeat', 6)][:count] for row in sweep(n, pf)]
    text = note + records(sep, real)
    assert list(csv.reader(io.StringIO(text), delimiter=sep, strict=True))[:2] == meta
    for ext in (explicit, 'dat', 'txt'):
        check(f'{explicit}-{count}-{paste}-{layout}', ext, text, values[:count], 0 if count else 2)

for sep, explicit in [(',', 'csv'), ('\t', 'tsv')]:
    other = ',' if sep == '\t' else '\t'
    first = records(sep, sweep('First', 4))
    # Byte-identical interpretations: Repeat can be wholly inside one rival
    # cell even when First has an independent header and finite samples.
    repeat = records(sep, sweep('Repeat', 6))
    rival_note = records(other, [['Comment' + sep + 'align', 'left\r\n' + repeat + 'Comment' + sep + 'end']])
    text = first + rival_note
    check(explicit + '-dual', explicit, text, values, 0)
    for ext in ('dat', 'txt'):
        check(explicit + '-dual', ext, text, [], 2, 'use .csv')
    # A copy can lose its closing quote in transit. The earlier metadata key
    # still does not turn the copied control records into a measured First.
    notes = records(sep, [['Date' + other + ' time', 'note:\r\nleft' + other],
                          ['Comment', '\r\n' + records(other, sweep('First', 8)) + 'Comment' + other + 'reference']])
    assert notes.endswith('"\r\n')
    for ext in ('dat', 'txt'):
        check(explicit + '-torn-note', ext, notes[:-3], [], 2, 'use .csv')

    # The prefix of a rival note with a literal quote in its prose can be
    # byte-for-byte identical to an intact trace in the other delimiter.
    lead = records(sep, [['Station' + other + ' operator', 'align:\r\nleft' + other]])
    intact = lead + first + repeat
    prose = 'Station' + other + ' operator' + sep + '"align:\r\n'
    rival = prose + records(other, [['left', '\r\n' + first + repeat]])
    assert rival[:-3] == intact  # missing only the closing quote and CRLF
    check(explicit + '-same-bytes', explicit, intact, values, 0)
    for ext in ('dat', 'txt'):
        check(explicit + '-same-bytes', ext, intact, [], 2, 'use .csv')

    # A true lexical fault after a decoded title closes only the earlier block.
    cut = first + records(sep, [['SetupTitle', 'Later']]) + 'DataName' + sep + 'V' + sep + '"bad'
    for ext in (explicit, 'dat', 'txt'):
        check(explicit + '-cut', ext, cut, values[:1], 2, 'Unterminated quoted cell (block: Later)')

print('PASS 162 serialized provenance cases and 22 dual-reading/partial-suffix checks')
