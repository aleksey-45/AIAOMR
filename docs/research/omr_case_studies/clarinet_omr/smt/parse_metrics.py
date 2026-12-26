"""Structural metrics for SMT-fp output on clarinet viii_get_together (no truth -> no F1).

Kern token parser (same token semantics as smt_finalize.py: reciprocal durations incl. dots,
per-spine onsets, chords = several tokens on one line in one spine, #/-/n accidentals,
L/J/K/k beam flags and [ ] _ tie marks).  Here every tab-separated column is its own spine,
because the model sometimes emits 1, 3 or more columns for this single-staff input.
"""
import json
import re
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent
BASE = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
DUR_RE = re.compile(r"^(\d+)(\.*)(.*)$")
PITCH_RE = re.compile(r"^([A-Ga-g]+)(##|#|--|-|n)?")


def parse_token(tok):
    if tok == "." or tok.startswith("*") or tok.startswith("!") or tok.startswith("="):
        return None
    m = DUR_RE.match(tok)
    if not m:
        return None
    dur_num = int(m.group(1))
    dots = len(m.group(2))
    body = m.group(3)
    ticks = round(3840 / dur_num)
    if dots:
        ticks = round(ticks * (2 - 0.5 ** dots))
    if body.startswith("r") or body == "":
        return {"ticks": ticks, "rest": True, "pitch": None, "raw": tok}
    mp = PITCH_RE.match(body)
    if not mp:
        return None
    letters, acc = mp.group(1), mp.group(2) or ""
    octv = (3 + len(letters)) if letters.islower() else (4 - len(letters))
    midi = 12 * (octv + 1) + BASE[letters[0].upper()] + acc.count("#") - acc.count("-")
    return {"ticks": ticks, "rest": False, "pitch": midi, "raw": tok,
            "tie": ("[" in body or "]" in body or "_" in body)}


def parse_page(path):
    measures = []
    cur = {"notes": [], "rests": [], "ticks": 0, "events": []}
    spine_on = []
    started = False
    stats = Counter()
    raw_lines = Path(path).read_text(encoding="utf-8", errors="ignore").splitlines()
    for raw in raw_lines:
        stats["chars"] += len(raw) + 1
        cols = raw.split("\t")
        stats["lines"] += 1
        if any("=" in c for c in cols):
            stats["barlines"] += 1
            cur["ticks"] = max([0] + spine_on)
            if started or cur["events"] or cur["ticks"]:
                measures.append(cur)
            cur = {"notes": [], "rests": [], "ticks": 0, "events": []}
            spine_on = []
            started = False
            continue
        if not any(c.strip() for c in cols):
            continue
        stats[f"cols_{len(cols)}"] += 1
        stats["max_cols"] = max(stats["max_cols"], len(cols))
        while len(spine_on) < len(cols):
            spine_on.append(0)
        parsed_any = False
        for si, c in enumerate(cols):
            toks = [t for t in c.split() if t != "."]
            parsed = []
            for t in toks:
                p = parse_token(t)
                if p is None:
                    stats["non_event_tokens"] += 1
                else:
                    parsed.append(p)
            if not parsed:
                continue
            parsed_any = True
            if len(parsed) > 1:
                stats["chord_events"] += 1
            onset = spine_on[si]
            mx = max(p["ticks"] for p in parsed)
            for p in parsed:
                ev = {"measure": len(measures), "spine": si + 1, "onset": onset,
                      "ticks": p["ticks"], "pitch": p["pitch"], "rest": p["rest"],
                      "raw": p["raw"], "tie": p.get("tie", False)}
                cur["events"].append(ev)
                (cur["rests"] if p["rest"] else cur["notes"]).append(ev)
            spine_on[si] = onset + mx
        if parsed_any:
            started = True
        else:
            stats["meta_or_empty_lines"] += 1
    cur["ticks"] = max([0] + spine_on)
    if started or cur["events"] or cur["ticks"]:
        measures.append(cur)
    return measures, stats, raw_lines


def analyse_page(path):
    measures, stats, raw_lines = parse_page(path)
    notes = [e for m in measures for e in m["notes"]]
    rests = [e for m in measures for e in m["rests"]]
    per_spine = Counter(e["spine"] for e in notes)
    ticks = [m["ticks"] for m in measures]
    # raw note tokens across all columns (sanity vs parser)
    raw_notes = 0
    raw_rests = 0
    raw_all = 0
    for line in raw_lines:
        if any("=" in c for c in line.split("\t")):
            continue
        for c in line.split("\t"):
            for t in c.split():
                if t == ".":
                    continue
                raw_all += 1
                p = parse_token(t)
                if p:
                    if p["rest"]:
                        raw_rests += 1
                    else:
                        raw_notes += 1
    # longest run of identical raw note token in file order
    toks = [e["raw"] for e in notes]
    maxrun = currun = 0
    prev = None
    runs = Counter()
    for t in toks:
        if t == prev:
            currun += 1
        else:
            currun = 1
            prev = t
        runs[t] = max(runs[t], currun)
        maxrun = max(maxrun, currun)
    # repeated measure signatures (spine2 only, then all spines)
    def sig_of(m, spines=None):
        evs = [e for e in m["events"] if spines is None or e["spine"] in spines]
        if not evs:
            return ()
        return tuple((e["spine"], e["onset"], e["ticks"], e["pitch"] if not e["rest"] else "r") for e in evs)

    sigs_all = [sig_of(m) for m in measures]
    sigs_s2 = [sig_of(m, (2,)) for m in measures]

    def repeat_stats(sigs):
        run = 1
        runs_ = []
        for i in range(1, len(sigs)):
            if sigs[i] == sigs[i - 1] and sigs[i]:
                run += 1
            else:
                if run > 1:
                    runs_.append(run)
                run = 1
        if run > 1:
            runs_.append(run)
        cnt = Counter(s for s in sigs if s)
        dup = sum(v - 1 for v in cnt.values() if v > 1)
        return runs_, dup

    r_all, dup_all = repeat_stats(sigs_all)
    r_s2, dup_s2 = repeat_stats(sigs_s2)
    metas = [l for l in raw_lines if re.search(r"\*M\d+/\d+|\*clef|\*k\[", l)]
    rest_only = sum(1 for m in measures if not m["notes"] and m["rests"])
    empty = sum(1 for m in measures if not m["events"])
    dhist = Counter(e["ticks"] for e in notes)
    # token-duration prefix histogram (e.g. 32g -> 32)
    dur_prefix = Counter(re.match(r"^(\d+\.*)", e["raw"]).group(1) for e in notes if re.match(r"^(\d+\.*)", e["raw"]))
    return {
        "file": str(path),
        "chars": stats["chars"],
        "lines": stats["lines"],
        "barlines": stats["barlines"],
        "measures": len(measures),
        "measure_ticks": ticks,
        "total_ticks": sum(ticks),
        "measure_ticks_mean": round(sum(ticks) / len(ticks), 1) if ticks else 0,
        "measure_ticks_min": min(ticks) if ticks else 0,
        "measure_ticks_max": max(ticks) if ticks else 0,
        "measures_neq_3840": sum(1 for t in ticks if t != 3840),
        "rest_only_measures": rest_only,
        "empty_measures": empty,
        "notes": len(notes),
        "notes_per_spine": {str(k): v for k, v in sorted(per_spine.items())},
        "rests": len(rests),
        "raw_note_tokens": raw_notes,
        "raw_rest_tokens": raw_rests,
        "chord_events": stats["chord_events"],
        "tie_marked_notes": sum(1 for e in notes if e["tie"]),
        "duration_ticks_hist": {str(k): v for k, v in sorted(dhist.items())},
        "duration_prefix_hist": {str(k): v for k, v in dur_prefix.most_common()},
        "col_hist": {k: v for k, v in stats.items() if k.startswith("cols_")},
        "max_cols": stats["max_cols"],
        "meta_or_empty_lines": stats["meta_or_empty_lines"],
        "non_event_tokens": stats["non_event_tokens"],
        "most_common_note_tokens": runs.most_common(6),
        "max_identical_note_run": maxrun,
        "repeated_measure_runs_all_spines": r_all,
        "duplicate_measure_signatures_all_spines": dup_all,
        "repeated_measure_runs_spine2": r_s2,
        "duplicate_measure_signatures_spine2": dup_s2,
        "meta_lines": metas,
        "head": raw_lines[:8],
    }


def main():
    result = {
        "unit": "assessment/P/clarinet/viii_get_together",
        "truth": None,
        "note": ("no truth / dev-only -> structural metrics only, no F1. Reference structure from unit notes: "
                 "80 bars / 457 notes / 3 tie / 31 slur (not truth; page split unknown). Clarinet in B-flat, single staff = OOD for SMT-fp grandstaff piano model."),
    }
    pages = {}
    for p in (1, 2):
        path = HERE / f"page_{p:03d}.txt"
        if path.exists():
            pages[f"page{p}"] = analyse_page(path)
    result["pages"] = pages
    if pages:
        vals = list(pages.values())
        result["total"] = {
            "measures": sum(v["measures"] for v in vals),
            "notes": sum(v["notes"] for v in vals),
            "rests": sum(v["rests"] for v in vals),
            "total_ticks": sum(v["total_ticks"] for v in vals),
            "chars": sum(v["chars"] for v in vals),
            "lines": sum(v["lines"] for v in vals),
        }
    (HERE / "metrics.json").write_text(json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    for k, v in pages.items():
        print(f"== {k}: measures={v['measures']} notes={v['notes']} per_spine={v['notes_per_spine']} rests={v['rests']} raw_notes={v['raw_note_tokens']} total_ticks={v['total_ticks']} chars={v['chars']} lines={v['lines']}")
        print(f"   ticks={v['measure_ticks']}")
        print(f"   neq3840={v['measures_neq_3840']} rest_only={v['rest_only_measures']} chord_events={v['chord_events']} ties={v['tie_marked_notes']} cols={v['col_hist']} maxcols={v['max_cols']}")
        print(f"   top_tokens={v['most_common_note_tokens']} max_run={v['max_identical_note_run']} repeat_runs_all={v['repeated_measure_runs_all_spines']} dup_all={v['duplicate_measure_signatures_all_spines']} repeat_runs_s2={v['repeated_measure_runs_spine2']} dup_s2={v['duplicate_measure_signatures_spine2']}")
        print(f"   metas={v['meta_lines']}")
        print(f"   dur_prefix={v['duration_prefix_hist']}")
    print("TOTAL", result.get("total"))


if __name__ == "__main__":
    main()
