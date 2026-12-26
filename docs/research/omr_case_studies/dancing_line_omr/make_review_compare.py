from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(r'E:\Workspace\AIAOMR')
OUT = ROOT / 'build/tmp/dancing_line_omr/review'
ORIG = ROOT / 'assessment/P/piano/dancing_line/images'

font_path = r'C:\Windows\Fonts\arial.ttf'
try:
    font = ImageFont.truetype(font_path, 24)
    small = ImageFont.truetype(font_path, 18)
except Exception:
    font = ImageFont.load_default()
    small = font


def fit_height(im, h):
    w = int(round(im.width * h / im.height))
    return im.resize((w, h), Image.LANCZOS)


def label_bar(width, text, h=42):
    bar = Image.new('RGB', (width, h), 'white')
    d = ImageDraw.Draw(bar)
    d.text((12, 8), text, fill=(30, 30, 30), font=font)
    return bar


# full page side-by-side: original page1 vs AIAOMR output page1
for i in (1, 2):
    o = Image.open(ORIG / f'page_{i:03d}.png').convert('RGB')
    a = Image.open(OUT / f'aiaomr_300_page_{i:02d}.png').convert('RGB')
    H = 1500
    o2, a2 = fit_height(o, H), fit_height(a, H)
    gap = 30
    W = o2.width + gap + a2.width + 40
    canvas = Image.new('RGB', (W, H + 90), 'white')
    d = ImageDraw.Draw(canvas)
    orig_range = 'bars 1-27' if i == 1 else 'bars 28-54'
    out_range = 'bars 1-18 (reflow)' if i == 1 else 'bars 19-36 (reflow)'
    d.text((20, 10), f'Original PDF page {i} ({orig_range})', fill=(20, 20, 20), font=font)
    d.text((o2.width + 60, 10), f'AIAOMR -> MusicXML -> MuseScore page {i} ({out_range})', fill=(20, 20, 20), font=font)
    canvas.paste(o2, (20, 60))
    canvas.paste(a2, (20 + o2.width + gap, 60))
    p = OUT / f'compare_page{i}_original_vs_aiaomr.png'
    canvas.save(p)
    print(p, canvas.size)

# first system crop: original page1 top staff system vs AIAOMR page1 first system
o = Image.open(ORIG / 'page_001.png').convert('RGB')
a = Image.open(OUT / 'aiaomr_300_page_01.png').convert('RGB')
# original first system: title + tempo above; content roughly x 110..4840, y 880..1840
oc = o.crop((110, 920, 4850, 1900))
# AIAOMR first system: header/title/tempo above; content roughly x 140..2360, y 400..820
ac = a.crop((120, 380, 2380, 860))
H = 900
oc2 = fit_height(oc, H)
ac2 = fit_height(ac, H)
W = max(oc2.width, ac2.width) + 40
canvas = Image.new('RGB', (W, 60 + H + 60 + H + 30), 'white')
d = ImageDraw.Draw(canvas)
d.text((20, 10), 'Original PDF page 1 — first system (bars 1–5)', fill=(20, 20, 20), font=font)
canvas.paste(oc2, (20, 55))
d.text((20, 55 + H + 15), 'AIAOMR output page 1 — first 3 bars (measure width reflowed; clef/time repeated)', fill=(20, 20, 20), font=font)
canvas.paste(ac2, (20, 55 + H + 60))
p = OUT / 'compare_first_system_original_vs_aiaomr.png'
canvas.save(p)
print(p, canvas.size)

# AIAOMR 3-page contact sheet
pages = [Image.open(OUT / f'aiaomr_300_page_{i:02d}.png').convert('RGB') for i in (1, 2, 3)]
H = 1100
pages2 = [fit_height(p, H) for p in pages]
W = sum(p.width for p in pages2) + 40 * (len(pages2) + 1)
canvas = Image.new('RGB', (W, H + 90), 'white')
d = ImageDraw.Draw(canvas)
x = 40
for i, p in enumerate(pages2, 1):
    ranges = {1: 'bars 1-18', 2: 'bars 19-36', 3: 'bars 37-54'}
    d.text((x, 14), f'AIAOMR output page {i}/3 ({ranges[i]})', fill=(20, 20, 20), font=font)
    canvas.paste(p, (x, 60))
    x += p.width + 40
p = OUT / 'aiaomr_output_3_pages.png'
canvas.save(p)
print(p, canvas.size)
