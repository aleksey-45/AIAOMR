"""Export homr / Audiveris / oemer / SMT-fp dancing_line outputs to PDF via MuseScore4."""
import subprocess
import zipfile
from pathlib import Path

import fitz
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(r'E:\Workspace\AIAOMR')
OUT = ROOT / 'build/tmp/dancing_line_omr'
REV = OUT / 'review' / 'others'
REV.mkdir(parents=True, exist_ok=True)
MUSESCORE = r'D:\Program Files\MuseScore 4\bin\MuseScore4.exe'
TMP = OUT / 'review' / '_export_tmp'
TMP.mkdir(parents=True, exist_ok=True)

try:
    f1 = ImageFont.truetype(r'C:\Windows\Fonts\arialbd.ttf', 44)
    f2 = ImageFont.truetype(r'C:\Windows\Fonts\arial.ttf', 28)
    f3 = ImageFont.truetype(r'C:\Windows\Fonts\arial.ttf', 22)
except Exception:
    f1 = f2 = f3 = ImageFont.load_default()


def extract_mxl(path, out_xml):
    with zipfile.ZipFile(path) as z:
        best = None
        for n in z.namelist():
            if n.endswith('.xml'):
                data = z.read(n)
                if b'<score-partwise' in data or b'<score-timewise' in data:
                    if best is None or len(data) > len(best):
                        best = data
        if best is None:
            raise RuntimeError('no score xml in ' + str(path))
    out_xml.write_bytes(best)
    return out_xml


def export_one(system, inputs, cover_lines):
    pdfs = []
    for i, inp in enumerate(inputs, 1):
        out = TMP / f'{system}_p{i}.pdf'
        r = subprocess.run([MUSESCORE, '-f', '-o', str(out), str(inp)], capture_output=True, text=True, timeout=180)
        if not out.exists() or out.stat().st_size < 1000:
            raise RuntimeError(f'{system} page {i} failed: rc={r.returncode} {r.stderr[-300:]}')
        pdfs.append(out)
    # cover page
    W, H = 1240, 1755
    img = Image.new('RGB', (W, H), 'white')
    d = ImageDraw.Draw(img)
    try:
        f1 = ImageFont.truetype(r'C:\Windows\Fonts\arialbd.ttf', 44)
        f2 = ImageFont.truetype(r'C:\Windows\Fonts\arial.ttf', 28)
        f3 = ImageFont.truetype(r'C:\Windows\Fonts\arial.ttf', 22)
    except Exception:
        f1 = f2 = f3 = ImageFont.load_default()
    y = 150
    for txt, font, gap in cover_lines:
        d.text((80, y), txt, fill=(20, 20, 20), font=font)
        y += gap
    cover_jpg = TMP / f'{system}_cover.jpg'
    img.save(cover_jpg, quality=88)
    cdoc = fitz.open()
    page = cdoc.new_page(width=W, height=H)
    page.insert_image(fitz.Rect(0, 0, W, H), filename=str(cover_jpg))
    cpdf = TMP / f'{system}_cover.pdf'
    cdoc.save(str(cpdf))
    cdoc.close()
    # merge cover + pages
    merged = fitz.open()
    for p in [cpdf] + pdfs:
        src = fitz.open(str(p))
        merged.insert_pdf(src)
        src.close()
    final = REV / f'{system}_dancing_line.pdf'
    merged.save(str(final))
    merged.close()
    print(system, '->', final, final.stat().st_size, 'bytes')


# homr
export_one('homr', [OUT / 'homr/page_001.musicxml', OUT / 'homr/page_002.musicxml'], [
    ('homr 0.7.0 — Dancing Line - The Space', f1, 70),
    ('Piano, 2 pages, 600 dpi; dev-only, no frozen truth', f2, 55),
    ('Rendered from homr MusicXML via MuseScore 4', f2, 55),
    ('Structure: 54 measures (27+27) / 872 pitched notes / 15 rests', f2, 45),
    ('Ties 0, slurs 0; chord marks 136; wall 68.59 s (CPU)', f2, 45),
    ('No truth: this PDF is for visual inspection only, not an accuracy score.', f3, 35),
    ('In-domain piano; homr matched AIAOMR/Audiveris on 54 measures.', f3, 35),
])

# Audiveris: extract MXL to musicxml first
aud = []
for i in (1, 2):
    aud.append(extract_mxl(OUT / f'audiveris/page_00{i}.mxl', TMP / f'audiveris_page_{i:03d}.musicxml'))
export_one('audiveris', aud, [
    ('Audiveris 5.11.0 — Dancing Line - The Space', f1, 70),
    ('Piano, 2 pages, 600 dpi; dev-only, no frozen truth', f2, 55),
    ('Rendered from Audiveris MXL via MuseScore 4', f2, 55),
    ('Structure: 54 measures (27+27) / 867 pitched notes / 15 rests', f2, 45),
    ('Ties 2, slurs 0; chord marks 133; wall 186.2 s (JVM)', f2, 45),
    ('No truth: visual inspection only; not an accuracy score.', f3, 35),
])

# oemer
export_one('oemer', [OUT / 'oemer/page_001.musicxml', OUT / 'oemer/page_002.musicxml'], [
    ('oemer 0.1.8 — Dancing Line - The Space', f1, 70),
    ('Piano, 2 pages, 600 dpi -> 2479x3508 300dpi; dev-only, no truth', f2, 55),
    ('Rendered from oemer MusicXML via MuseScore 4', f2, 55),
    ('Structure: 56 measures (29+27) / 865 note events (732 noteheads + 133 chord)', f2, 45),
    ('Ties 0, slurs 0; no time signature; measure durations 32-144 divisions', f2, 45),
    ('Page1 m26 is an empty artifact; page2 merges bars. wall 180.97 s (GPU).', f3, 35),
    ('No truth: visual inspection only; not an accuracy score.', f3, 35),
])

# SMT: page1 clean 2-spine music21; page2 3rd spine dropped for rendering (2-spine projection)
export_one('smt_fp', [OUT / 'smt/page_001_music21.musicxml', OUT / 'smt/page_002_music21.musicxml'], [
    ('SMT-fp (PRAIG/smt-fp-grandstaff) — Dancing Line', f1, 70),
    ('Piano, 2 pages, 600 dpi; dev-only, no frozen truth', f2, 55),
    ('Rendered from SMT **kern via music21 -> MusicXML -> MuseScore 4', f2, 55),
    ('Page 1: 29 measures / 384 notes. Page 2: 27 measures / 483 notes.', f2, 45),
    ('SMT page2 third-spine hallucination was DROPPED for this PDF', f2, 45),
    ('  (original kern page2 has 42 three-column rows / 39 extra notes).', f3, 35),
    ('Ties: 5 marked tokens (2 complete + 1 dangling); no repeat loops.', f3, 35),
    ('Wall 381.96 s (162.1+219.85; GPU). No truth: visual inspection only.', f3, 35),
])

# first-page contact of all five
import fitz as fz
thumbs = []
files = [OUT / 'review' / 'aiaomr_dancing_line.pdf', REV / 'homr_dancing_line.pdf', REV / 'audiveris_dancing_line.pdf', REV / 'oemer_dancing_line.pdf', REV / 'smt_fp_dancing_line.pdf']
for fp in files:
    name = fp.name
    d = fz.open(str(fp))
    pg = d[0] if name.startswith('aiaomr') else (d[1] if len(d) > 1 else d[0])  # AIAOMR has no cover
    pix = pg.get_pixmap(dpi=100)
    out = TMP / (name.replace('.pdf', '_thumb.png'))
    pix.save(str(out))
    thumbs.append((name, out, len(d)))
    d.close()
imgs = [Image.open(p).convert('RGB') for _, p, _ in thumbs]
h = 900
imgs = [im.resize((int(im.width * h / im.height), h), Image.LANCZOS) for im in imgs]
W = sum(im.width for im in imgs) + 20 * (len(imgs) + 1)
canvas = Image.new('RGB', (W, h + 70), 'white')
dr = ImageDraw.Draw(canvas)
x = 20
for (name, _, npages), im in zip(thumbs, imgs):
    dr.text((x, 10), f'{name[:-4]} ({npages} incl. cover)', fill=(20, 20, 20), font=f3)
    canvas.paste(im, (x, 50))
    x += im.width + 20
contact = OUT / 'review' / 'all_systems_first_content_page.png'
canvas.save(contact)
print('contact', contact, canvas.size)

# Copy AIAOMR pdf into others for convenience
import shutil
shutil.copy2(OUT / 'review' / 'aiaomr_dancing_line.pdf', REV / 'aiaomr_dancing_line.pdf')
print('done')
