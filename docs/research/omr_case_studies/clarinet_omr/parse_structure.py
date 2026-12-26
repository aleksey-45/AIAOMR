import json
import re
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(r'E:\Workspace\AIAOMR')
OUT = ROOT / 'build/tmp/clarinet_omr'


def strip_ns(tag):
    return tag.split('}')[-1]


def parse_xml_root(data):
    root = ET.fromstring(data)
    measures = [e for e in root.iter() if strip_ns(e.tag) == 'measure']
    notes = rests = ties = slurs = chords = 0
    for e in root.iter():
        t = strip_ns(e.tag)
        if t == 'note':
            if any(strip_ns(c.tag) == 'rest' for c in e):
                rests += 1
            elif any(strip_ns(c.tag) == 'pitch' for c in e):
                notes += 1
                if any(strip_ns(c.tag) == 'chord' for c in e):
                    chords += 1
        elif t == 'tie' and e.attrib.get('type') == 'start':
            ties += 1
        elif t == 'slur' and e.attrib.get('type') == 'start':
            slurs += 1
    return {
        'measures': len(measures),
        'pitched_note_elements': notes,
        'rest_elements': rests,
        'tie_starts': ties,
        'slur_starts': slurs,
        'chord_marks': chords,
        'part_count': len([e for e in root.iter() if strip_ns(e.tag) == 'part']),
        'xml_bytes': len(data),
    }


def mxl_root(path):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        cand = [n for n in names if n.endswith('.xml') and ('score' in n.lower() or 'part' in n.lower() or n == 'META-INF/container.xml')]
        # container points to score; read all xml and pick largest containing <score-partwise
        best = None
        for n in names:
            if n.endswith('.xml'):
                data = z.read(n)
                if b'<score-partwise' in data or b'<score-timewise' in data:
                    if best is None or len(data) > len(best[1]):
                        best = (n, data)
        if best is None:
            raise RuntimeError(f'no score xml in {path}: {names[:8]}')
        return best


def main():
    result = {'reference': {'measures': 80, 'notes': 457, 'ties': 3, 'slurs': 31, 'source': 'docs/spec/gp7_format_notes.md (previous single-clarinet migration; not a frozen truth)'}, 'systems': {}}
    # AIAOMR musicxml
    a = OUT / 'aiaomr' / 'viii_get_together.musicxml'
    result['systems']['AIAOMR'] = {**parse_xml_root(a.read_bytes()), 'wall_s': 3.95, 'files': [str(a)]}
    # homr
    hfiles = sorted((ROOT / 'build/tmp/clarinet_homr').glob('page_*.musicxml'))
    agg = {'measures': 0, 'pitched_note_elements': 0, 'rest_elements': 0, 'tie_starts': 0, 'slur_starts': 0, 'chord_marks': 0, 'part_count': 0}
    pages = {}
    for f in hfiles:
        r = parse_xml_root(f.read_bytes())
        pages[f.name] = r
        for k in agg:
            agg[k] += r[k]
    result['systems']['homr'] = {**agg, 'wall_s': 58.99, 'pages': pages, 'files': [str(x) for x in hfiles]}
    # Audiveris
    afiles = sorted((OUT / 'audiveris').glob('page_*.mxl'))
    agg = {'measures': 0, 'pitched_note_elements': 0, 'rest_elements': 0, 'tie_starts': 0, 'slur_starts': 0, 'chord_marks': 0, 'part_count': 0}
    pages = {}
    for f in afiles:
        name, data = mxl_root(f)
        r = parse_xml_root(data)
        pages[f.name] = r
        for k in agg:
            agg[k] += r[k]
    result['systems']['Audiveris'] = {**agg, 'wall_s': 201.2, 'pages': pages, 'files': [str(x) for x in afiles]}
    print(json.dumps(result, ensure_ascii=False, indent=2))
    (OUT / 'structure_metrics.json').write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding='utf-8')


if __name__ == '__main__':
    main()
