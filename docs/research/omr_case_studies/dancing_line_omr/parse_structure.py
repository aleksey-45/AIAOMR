import json
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(r'E:\Workspace\AIAOMR')
OUT = ROOT / 'build/tmp/dancing_line_omr'


def tag(e):
    return e.tag.split('}')[-1]


def parse_xml_root(data):
    root = ET.fromstring(data)
    measures = [e for e in root.iter() if tag(e) == 'measure']
    notes = rests = ties = slurs = chords = 0
    for e in root.iter():
        t = tag(e)
        if t == 'note':
            if any(tag(c) == 'rest' for c in e):
                rests += 1
            elif any(tag(c) == 'pitch' for c in e):
                notes += 1
                if any(tag(c) == 'chord' for c in e):
                    chords += 1
        elif t == 'tie' and e.attrib.get('type') == 'start':
            ties += 1
        elif t == 'slur' and e.attrib.get('type') == 'start':
            slurs += 1
    parts = [e for e in root.iter() if tag(e) == 'part']
    staves = set()
    for e in root.iter():
        if tag(e) == 'staff':
            staves.add(e.text)
    return {
        'measures': len(measures),
        'pitched_note_elements': notes,
        'rest_elements': rests,
        'tie_starts': ties,
        'slur_starts': slurs,
        'chord_marks': chords,
        'part_count': len(parts),
        'staff_labels': sorted(x for x in staves if x),
        'xml_bytes': len(data),
    }


def mxl_score(path):
    with zipfile.ZipFile(path) as z:
        best = None
        for n in z.namelist():
            if n.endswith('.xml'):
                data = z.read(n)
                if b'<score-partwise' in data or b'<score-timewise' in data:
                    if best is None or len(data) > len(best[1]):
                        best = (n, data)
        if best is None:
            raise RuntimeError('no score in ' + str(path))
        return best


def main():
    result = {
        'reference': {'measures': 64, 'notes': 1535, 'systems': 13, 'staves_per_system': 2,
                      'source': 'docs/ ... unit notes.md (previous AIAOMR migration; not frozen truth)'},
        'systems': {},
    }
    # AIAOMR
    a = OUT / 'aiaomr' / 'dancing_line.musicxml'
    result['systems']['AIAOMR'] = {**parse_xml_root(a.read_bytes()), 'wall_s': None, 'systems': 13, 'cells': 54, 'noteheads': 386}
    # homr
    hfiles = sorted((OUT / 'homr').glob('page_*.musicxml'))
    agg = {k: 0 for k in ('measures', 'pitched_note_elements', 'rest_elements', 'tie_starts', 'slur_starts', 'chord_marks', 'part_count')}
    pages = {}
    for f in hfiles:
        r = parse_xml_root(f.read_bytes())
        pages[f.name] = r
        for k in agg:
            agg[k] += r[k]
    result['systems']['homr'] = {**agg, 'wall_s': 68.59, 'pages': pages}
    # Audiveris
    afiles = sorted((OUT / 'audiveris').glob('page_*.mxl'))
    agg = {k: 0 for k in ('measures', 'pitched_note_elements', 'rest_elements', 'tie_starts', 'slur_starts', 'chord_marks', 'part_count')}
    pages = {}
    for f in afiles:
        name, data = mxl_score(f)
        r = parse_xml_root(data)
        pages[f.name] = r
        for k in agg:
            agg[k] += r[k]
    result['systems']['Audiveris'] = {**agg, 'wall_s': 186.2, 'pages': pages}
    print(json.dumps(result, ensure_ascii=False, indent=2))
    (OUT / 'structure_metrics.json').write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
