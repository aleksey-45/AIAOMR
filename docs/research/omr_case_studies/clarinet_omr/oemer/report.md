# oemer 0.1.8 on clarinet `viii_get_together` (2 pages, dev-only)

Date: 2026-12-26 (task-53). Unit: `assessment/P/clarinet/viii_get_together` — 2 pages 5100×6600
(600dpi), single B♭ clarinet treble staff, **no truth** (`truth: null`, dev-only). Reference from
unit `notes.md` is a previous AIAOMR run: **80 bars / 457 notes / 3 tie / 31 slur** (not truth).
→ **No F1 computed**; only structure / timing / qualitative OOD notes.

## Result (real, exit 0 both pages)

| page | wall (GPU alone) | MXL bytes | measures | note events | rests | chord cont. | systems | key | clef | pitch MIDI |
|---|---:|---:|---:|---:|---:|---:|---:|---|---|---|
| 1 | **126.69s** | 66,444 | 29 | 206 | 39 | 17 | 7 | 5 sharps | G | 54–85 |
| 2 | **94.70s** | 80,414 | 28 | 261 | 32 | 23 | 8 | 5 sharps | G | 54–88 |
| total | **221.39s** (≈3.7 min) | 146,858 | **57** | **467** | **71** | 40 | 15 | | | |

- `note_events` = non-rest `<note>` events (chord continuation included; noteheads = 427).
  Reference: 80 bars / 457 notes. Delta: bars **−23**, note events **+10** (reference not truth).
- MusicXML: ElementTree parses OK; DTD/XSD not validated (oemer multi-voice backup/forward
  yields inconsistent measure durations). 29/28 sequential `measure number`s.
- Timings: p1 00:42:16→00:44:23; p2 00:44:16→00:45:51 (logs). `--save-cache` pkl 73,500,101 B each.
- Environment rebuilt after `build/tmp` cleanup, under `build/tmp/clarinet_omr/oemer/env`:
  oemer 0.1.8, onnxruntime-gpu 1.23.2 (CUDA EP, cuda_dlls copied from uv-cache torch 2.6.0+cu124),
  opencv-python-headless 4.10.0.84, numpy 1.26.4, scipy 1.11.4, scikit-learn 1.7.2, Python 3.10.16.
  The 3 task-43 compat patches were re-applied (find_lines shape / get_key empty sfns /
  filter_barlines unit_size+height≤9·unit). Checkpoints fetched from GitHub release tag
  `checkpoints` via API asset endpoint (`1st_model.onnx`→unet_big/model.onnx 70,767,752 B;
  `2nd_model.onnx`→seg_net/model.onnx 38,448,467 B); direct github, ghproxy and HF all stalled.
- Input: unit 5100×6600 → PIL LANCZOS ×0.5 → **2550×3300** (300dpi), full page, no crop, no edits.
  Command: `oemer.exe inputs300/page_00X.png --save-cache --without-deskew -o page_00X.musicxml`
  (`OMP_NUM_THREADS=8`, `PATH` = cuda_dlls first), pages serial.

## Timing note (GPU contention)

First page1 launch (00:31:37) ran while SMT's job held the 6GB GPU (5.7GB/100%); it produced
no pkl/log for 6.9 min and was killed at 00:38:35 (nothing reused). After SMT exited (00:42:03,
GPU 0MiB/0%) oemer was rerun alone: 126.69s + 94.70s, both exit 0. No model/params/samples changed.

## Structure / OOD observations (no F1)

- **Multi-measure rests are dropped**: page1 has 0 rest-only measures, page2 2. oemer only emits a
  measure when the barline-delimited buffer has symbols; printed multi-rest blocks on page1
  (6 / 2 / 5 / 4 bars) produce no measure → 57 measures vs 80 reference bars (≈23 missing).
  So the bar gap is mostly multi-rest blocks (reference counts expanded bars), plus barline
  under/over-segmentation.
- **OOD**: oemer trained on piano grand staff; here a single treble clarinet staff with 5 sharps,
  multi-rests, cue-size "Violins" notes, tuplets (3), slurs and ties. Key (5 sharps) and G clef were
  read correctly; pitch range 54–88.
- **Ties/slurs not represented**: 0 `<tie>` elements vs reference 3 tie / 31 slur.
- **No `<time>` elements** are emitted (oemer build_system never writes time signatures);
  measure durations 16–144 divisions (16=quarter, 64=4/4 whole) → inconsistent bar lengths.
- Audio-visual-quality judgement not attempted; dev-only smoke only.

## Files (all under `build/tmp/clarinet_omr/oemer/`)

- `page_001.musicxml`, `page_002.musicxml`
- `eval.json` (structure, per-measure, measure durations, observations), `run.json` (env, checkpoint
  hashes, command, timings, failed attempt, failure modes), `report.md`
- `inputs300/page_00{1,2}.png` (+ `.pkl`), `logs/page_00{1,2}.{out,err}.log`
- `env/` (rebuilt env), `cuda_dlls/`, scripts `setup_env.py`, `get_checkpoints.py`, `eval_structure.py`
- Only `build/tmp/clarinet_omr/**` written; unit images/truth, src/master untouched.
