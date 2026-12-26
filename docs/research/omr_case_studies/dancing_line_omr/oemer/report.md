# oemer 0.1.8 on piano `dancing_line` (2 pages, dev-only)

Date: 2026-12-26 (task-55). Unit: `assessment/P/piano/dancing_line` — 2 pages 4959×7017
(600dpi), piano grand staff (treble + bass), **no truth** (`truth: null`, dev-only).
Reference in unit `notes.md` (previous AIAOMR run, **not truth**): 13 systems × 2 staff,
64 bars, 1535 notes. → **No F1 computed**; structure / timing / qualitative only.

## Result (real, exit 0 both pages, GPU alone & serial)

| page | wall (GPU) | MXL bytes | measures | systems* | note events | noteheads | chord cont. | rests | tie | slur |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | **93.46s** | 124,869 | 29 | 6 | 391 | 337 | 54 | 23 | 0 | 0 |
| 2 | **87.51s** | 151,796 | 27 | 7 | 474 | 395 | 79 | 30 | 0 | 0 |
| total | **180.97s** (≈3.0 min) | 276,665 | **56** | **13** | **865** | **732** | **133** | **53** | **0** | **0** |

\* systems = new-system `<print>` count + 1 (oemer's init merge strips the first print): 5+6 prints → 6+7 = 13.

- **Piano grand staff correctly handled** (in-domain): `<staves>2</staves>`, staff 1 G clef / staff 2 F clef,
  both `<staff>1</staff>` and `<staff>2</staff>` used; key fifths 0; divisions 16; pitch MIDI 35–86 /
  36–86; note types quarter/eighth/16th/half/whole (no 32nd). 13 systems match reference.
- **Reference deltas** (not truth, structural hints only): bars 56 vs 64 (**−8**), note events
  865 vs 1535 (**−670**). Reference note counting convention is unknown; the gap is large and
  cannot be attributed without truth (dense beams/chords may be missed).
- **Tie / slur**: oemer emits **0 `<tie>` and 0 `<slur>` elements** (builder has no tie/slur output);
  tuplets 0, grace notes 0.
- **No `<time>`** elements emitted (oemer builder never writes time signatures).
- **Barline segmentation issues**: 56 measures vs 64; measure durations (16=quarter, 64=4/4) span
  **32–144 divisions** on page1 (48–144 on page2; e.g. page2 m23=140, m24=144 = >2 bars merged;
  page1 m16/m17=32 = half bar); **page1 measure 26 is an empty artifact** (0 notes, 0 duration).
- XML parses OK with ElementTree; DTD/XSD not validated.

## Timeline / GPU (waited for SMT, no contention)

- 13:01:57–13:09:07: smt-fix ran on the same unit's 2 pages (GPU 1.6–2.1GB, 97–100%); oemer was
  **not** started; waited for SMT to exit. (No failed oemer attempts in this task.)
- 13:09:07 SMT exited; GPU 289MiB / 0%.
- 13:09:17–13:10:44 page1: 93.46s, exit 0. 13:10:46–13:12:13 page2: 87.51s, exit 0.
- Env reused unchanged from `build/tmp/clarinet_omr/oemer/env` (oemer 0.1.8, onnxruntime-gpu 1.23.2
  CUDA EP, opencv-python-headless 4.10.0.84, numpy 1.26.4, scipy 1.11.4, scikit-learn 1.7.2;
  three task-43 compat patches; cuda_dlls from uv-cache torch cu124).
- Input: 4959×7017 → PIL LANCZOS ×0.5 → **2479×3508** (300dpi), full page, no crop, no edits.
  Command: `oemer.exe inputs300/page_00X.png --save-cache --without-deskew -o page_00X.musicxml`
  (`OMP_NUM_THREADS=8`, `PATH` starts with cuda_dlls), pages serial.

## Files (all under `build/tmp/dancing_line_omr/oemer/`)

- `page_001.musicxml` (sha256 `ee72c087…`), `page_002.musicxml` (sha256 `60033902…`)
- `eval.json` (structure, per-measure, durations, observations), `run.json` (env, command,
  timings, failure modes), `report.md`, `eval_structure.py`
- `inputs300/page_00{1,2}.png` (+ `.pkl` prediction caches), `logs/page_00{1,2}.{out,err}.log`
- Only `build/tmp/dancing_line_omr/**` written; unit images/truth, src/master, other agent dirs untouched.
