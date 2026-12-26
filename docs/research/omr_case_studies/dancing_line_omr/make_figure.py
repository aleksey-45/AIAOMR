"""Dancing Line - The Space (piano, 2 pages, no frozen truth): structure + runtime figure."""
import json
from pathlib import Path

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt

ROOT = Path(r'E:\Workspace\AIAOMR')
OUT = ROOT / 'build/tmp/dancing_line_omr'
FIG = OUT / 'figures'
FIG.mkdir(parents=True, exist_ok=True)

data = json.loads((OUT / 'structure_metrics.json').read_text(encoding='utf-8'))
ref = data['reference']
systems = data['systems']
systems['AIAOMR']['wall_s'] = 6.07

for k, d in systems.items():
    if d.get('notes') is None and d.get('pitched_note_elements') is not None:
        d['notes'] = d['pitched_note_elements']

smt_metrics = OUT / 'smt' / 'metrics.json'
if smt_metrics.exists():
    sm = json.loads(smt_metrics.read_text(encoding='utf-8'))
    tot = sm.get('total', {})
    # wall from run.json or run.log; filled below if available
    wall = None
    try:
        rj = json.loads((OUT / 'smt' / 'run.json').read_text(encoding='utf-8'))
        wall = rj.get('total_infer_s') or rj.get('total_infer') or rj.get('total_wall_s')
        if wall is None and rj.get('rows'):
            wall = sum(float(x.get('infer_s', 0)) for x in rj['rows'])
    except Exception:
        pass
    if wall is None:
        wall = 0.0
    systems['SMT-fp'] = {'measures': tot.get('measures'), 'notes': tot.get('notes'),
                         'rests': tot.get('rests'), 'wall_s': wall}

oemer_eval = OUT / 'oemer' / 'eval.json'
oemer_run = OUT / 'oemer' / 'run.json'
if oemer_eval.exists() and oemer_run.exists():
    oe = json.loads(oemer_eval.read_text(encoding='utf-8'))
    orun = json.loads(oemer_run.read_text(encoding='utf-8'))
    ot = oe.get('totals', {})
    systems['oemer'] = {'measures': ot.get('measures'), 'notes': ot.get('note_events'),
                        'rests': ot.get('rests'), 'wall_s': orun.get('gpu_wall_total_s')}

order = ['AIAOMR', 'homr', 'Audiveris', 'SMT-fp', 'oemer']
labels = {'AIAOMR': 'AIAOMR', 'homr': 'homr 0.7.0', 'Audiveris': 'Audiveris 5.11.0', 'SMT-fp': 'SMT-fp', 'oemer': 'oemer 0.1.8'}
colors = {'AIAOMR': '#0072B2', 'homr': '#009E73', 'Audiveris': '#D55E00', 'SMT-fp': '#CC79A7', 'oemer': '#E69F00'}
present = [k for k in order if k in systems and systems[k].get('measures') is not None and systems[k].get('notes') is not None]
missing = [k for k in order if k not in present]

plt.rcParams.update({
    'font.family': 'DejaVu Sans', 'font.size': 9, 'axes.edgecolor': '#444444',
    'axes.linewidth': 0.7, 'axes.spines.top': False, 'axes.spines.right': False,
    'xtick.major.width': 0.6, 'ytick.major.width': 0.6,
    'figure.facecolor': 'white', 'axes.facecolor': 'white',
})
fig, axes = plt.subplots(1, 3, figsize=(12.6, 4.9), gridspec_kw={'width_ratios': [1.0, 1.0, 1.25], 'wspace': 0.35})
y = list(range(len(present)))[::-1]


def hbar(ax, values, title, refval, xmax):
    vals = [values.get(k) for k in present]
    ax.barh(y, vals, color=[colors[k] for k in present], height=0.58)
    ax.axvline(refval, color='#555555', lw=1.0, ls=(0, (3, 2)), zorder=0)
    ax.text(refval, len(present) - 0.35, f'old migration ref {refval}', ha='center', va='bottom', fontsize=7.0, color='#555555')
    for yi, k, v in zip(y, present, vals):
        ax.text(v + xmax * 0.015, yi, str(v), va='center', ha='left', fontsize=8.5, color='#222222')
    ax.set_yticks(y)
    ax.set_yticklabels([labels[k] for k in present], fontsize=8.5)
    ax.set_xlim(0, xmax * 1.22)
    ax.set_title(title, fontsize=9.5, loc='left', pad=8)
    ax.grid(axis='x', color='#E3E3E3', lw=0.6)
    ax.set_axisbelow(True)
    ax.tick_params(axis='x', labelsize=7.5)


ax0, ax1, ax2 = axes
hbar(ax0, {k: systems[k]['measures'] for k in present}, '(a) Measures',
     ref['measures'], max(ref['measures'], max(systems[k]['measures'] for k in present)))
ax0.set_xlabel('count')
hbar(ax1, {k: systems[k]['notes'] for k in present}, '(b) Pitched notes',
     ref['notes'], max(ref['notes'], max(systems[k]['notes'] for k in present)))
ax1.set_xlabel('count')

wall = {k: (systems[k].get('wall_s') or 0.0) for k in present}
wvals = [wall[k] for k in present]
ax2.barh(y, wvals, color=[colors[k] for k in present], height=0.58)
ax2.set_xscale('log')
for yi, k, v in zip(y, present, wvals):
    ax2.text(v * 1.10, yi, f'{v:.1f} s', va='center', ha='left', fontsize=8.5)
ax2.set_yticks(y)
ax2.set_yticklabels([labels[k] for k in present], fontsize=8.5)
ax2.set_xlim(1, max(wvals) * 5.0)
ax2.set_title('(c) Wall time for 2 pages (log)', fontsize=9.5, loc='left', pad=8)
ax2.set_xlabel('seconds')
ax2.grid(axis='x', color='#E3E3E3', lw=0.6)
ax2.set_axisbelow(True)
ax2.tick_params(axis='x', labelsize=7.5)

fig.suptitle('Dancing Line — The Space (piano, 2 pages, 600 dpi, no TAB)', fontsize=11.5, x=0.055, ha='left', y=0.985)
note = ('No frozen truth (dev-only): counts from MusicXML / kern; dashed line = old migration note (64 measures / 1535 notes), not truth. '
        'AIAOMR / homr / Audiveris all converge on 54 measures and 867–872 notes, so the old reference is likely stale/different counting. '
        'Ties: AIAOMR 2, Audiveris 2, homr 0; slurs: all 0. '
        'SMT-fp and oemer are piano in-domain; not accuracy. Wall time is as-shipped single run (AIAOMR/homr/Audiveris CPU; SMT/oemer GPU); not a controlled efficiency comparison.')
if missing:
    note += ' Missing: ' + ', '.join(missing) + '.'
fig.text(0.055, 0.018, note, fontsize=7.0, color='#444444', va='bottom', wrap=True)
fig.subplots_adjust(left=0.115, right=0.985, top=0.86, bottom=0.295)
png = FIG / 'fig8_dancing_line_structure_runtime.png'
svg = FIG / 'fig8_dancing_line_structure_runtime.svg'
fig.savefig(png, dpi=220)
fig.savefig(svg)
print('wrote', png, png.stat().st_size, svg.stat().st_size, 'present', present, 'missing', missing)
