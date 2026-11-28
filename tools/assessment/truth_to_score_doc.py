#!/usr/bin/env python3
"""GP5 truth -> writers ScoreDocument JSON（开发/测试工具，不是产品路径）。

用途：在没有节奏层的情况下，用真实 truth 驱动 native GP5 writer，验证多小节、
换拍/换调、附点、tie、滑音、和弦等路径；也可加 `--written` 把写出的 .gp5 与 truth
做语义对比。

用法：
  python tools/assessment/truth_to_score_doc.py \
      --truth assessment/P/night_dancer/truth/night_dancer.gp5 \
      --out build/tmp/nd.score_doc.json
  python tools/assessment/truth_to_score_doc.py --truth ... --out ... \
      --written build/tmp/nd.gp5

未知/不支持的 GP5 特性（hammer/bend/多声部/三连音等）直接报错，不静默丢弃。
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path
from typing import Any

import guitarpro as gp

ROOT = Path(__file__).resolve().parents[2]
DURATIONS = {
    gp.Duration.whole: "whole",
    gp.Duration.half: "half",
    gp.Duration.quarter: "quarter",
    gp.Duration.eighth: "eighth",
    gp.Duration.sixteenth: "sixteenth",
    gp.Duration.thirtySecond: "thirty_second",
    gp.Duration.sixtyFourth: "sixty_fourth",
}
SLIDES = {
    gp.SlideType.shiftSlideTo: "shiftSlideTo",
    gp.SlideType.legatoSlideTo: "legatoSlideTo",
    gp.SlideType.outDownwards: "outDownwards",
    gp.SlideType.outUpwards: "outUpwards",
    gp.SlideType.intoFromBelow: "intoFromBelow",
    gp.SlideType.intoFromAbove: "intoFromAbove",
}


class ConvertError(RuntimeError):
    pass


def _unsupported_note_effects(note: Any) -> list[str]:
    effect = note.effect
    checks = (
        ("hammer", effect.hammer),
        ("bend", effect.isBend),
        ("vibrato", effect.vibrato),
        ("letRing", effect.letRing),
        ("palmMute", effect.palmMute),
        ("staccato", effect.staccato),
        ("grace", effect.isGrace),
        ("trill", effect.isTrill),
        ("tremoloPicking", effect.isTremoloPicking),
        ("harmonic", effect.isHarmonic),
    )
    return [name for name, present in checks if present]


def _beat_has_unknown_effects(beat: Any) -> list[str]:
    effect = beat.effect
    unknown: list[str] = []
    if beat.text:
        unknown.append("text")
    if effect.isChord:
        unknown.append("chord")
    if effect.mixTableChange is not None:
        unknown.append("mixTableChange")
    if not effect.isDefault:
        unknown.append("beatEffect")
    return unknown


def convert(truth_path: Path, title: str, artist: str, tabber: str) -> dict[str, Any]:
    song = gp.parse(str(truth_path), encoding="cp936")
    if len(song.tracks) != 1:
        raise ConvertError(f"只支持单轨，truth 有 {len(song.tracks)} 轨")
    track = song.tracks[0]
    string_count = len(track.strings)
    if not 4 <= string_count <= 7:
        raise ConvertError(f"string_count={string_count} 超出 GP5 writer 的 4..7")
    tuning = [string.value for string in reversed(track.strings)]  # GP 高->低，IR 低->高

    measures: list[dict[str, Any]] = []
    for index, measure in enumerate(track.measures, start=1):
        header = song.measureHeaders[index - 1]
        signature = header.timeSignature
        key = header.keySignature.value
        if not -7 <= key[0] <= 7:
            raise ConvertError(f"measure {index}: key fifths={key[0]} 超出 -7..7")
        extra_voices = sum(len(voice.beats) for voice in measure.voices[1:])
        if extra_voices:
            raise ConvertError(f"measure {index}: 多声部（voice>1 有 {extra_voices} 个 beat）")

        beats: list[dict[str, Any]] = []
        for beat in measure.voices[0].beats:
            if beat.status == gp.BeatStatus.empty:
                continue
            tuplet = beat.duration.tuplet
            if (tuplet.enters, tuplet.times) != (1, 1):
                raise ConvertError(
                    f"measure {index}: 三连音/连音组 {tuplet.enters}:{tuplet.times} 不支持")
            unknown = _beat_has_unknown_effects(beat)
            if unknown:
                raise ConvertError(f"measure {index}: 不支持的 beat 效果 {unknown}")
            value = beat.duration.value
            if value not in DURATIONS:
                raise ConvertError(f"measure {index}: 未知时值 {value}")
            notes: list[dict[str, Any]] = []
            for note in beat.notes:
                unsupported = _unsupported_note_effects(note)
                if unsupported:
                    raise ConvertError(
                        f"measure {index}: 不支持的 note 效果 {unsupported} "
                        f"(string={note.string}, fret={note.value})")
                kind = "normal"
                if note.type == gp.NoteType.tie:
                    kind = "tie"
                elif note.type == gp.NoteType.dead:
                    kind = "dead"
                slides = [SLIDES[slide] for slide in note.effect.slides if slide in SLIDES]
                notes.append(
                    {
                        "string": string_count - note.string + 1,
                        "fret": note.value,
                        "type": kind,
                        "ghost": bool(note.effect.ghostNote),
                        "slides": slides,
                    }
                )
            beats.append(
                {
                    "duration": DURATIONS[value],
                    "dotted": bool(beat.duration.isDotted),
                    "kind": "rest" if beat.status == gp.BeatStatus.rest else "normal",
                    "notes": notes,
                }
            )
        measures.append(
            {
                "index": index,
                "time": {"beats": signature.numerator, "beat_type": signature.denominator.value},
                "key": {"fifths": key[0], "major": key[1] == 0},
                "repeat_open": bool(header.isRepeatOpen),
                "repeat_close": int(header.repeatClose),
                "repeat_alternative": int(header.repeatAlternative),
                "beats": beats,
            }
        )

    return {
        "schema_version": 1,
        "layer": "writers",
        "header": {
            "title": title,
            "artist": artist,
            "tabber": tabber,
            "string_count": string_count,
            "tuning": tuning,
            "fret_count": track.fretCount,
            "clef_transpose": track.clefTranspose if track.clefTranspose is not None else -12,
            "tempo": song.tempo,
        },
        "measures": measures,
    }


def _note_key(note: Any, string_count: int) -> tuple[int, int, str, tuple[str, ...]]:
    kind = "normal"
    if note.type == gp.NoteType.tie:
        kind = "tie"
    elif note.type == gp.NoteType.dead:
        kind = "dead"
    return (
        string_count - note.string + 1,
        note.value,
        kind,
        tuple(sorted(SLIDES[s] for s in note.effect.slides if s in SLIDES)),
    )


def verify(truth_path: Path, written_path: Path) -> list[str]:
    truth = gp.parse(str(truth_path), encoding="cp936")
    written = gp.parse(str(written_path), encoding="cp936")
    problems: list[str] = []
    if truth.title != written.title:
        problems.append(f"title {truth.title!r} != {written.title!r}")
    if truth.artist != written.artist:
        problems.append(f"artist {truth.artist!r} != {written.artist!r}")
    truth_track, written_track = truth.tracks[0], written.tracks[0]
    string_count = len(truth_track.strings)
    truth_tuning = [s.value for s in truth_track.strings]
    written_tuning = [s.value for s in written_track.strings]
    if truth_tuning != written_tuning:
        problems.append(f"tuning {truth_tuning} != {written_tuning}")
    if len(truth_track.measures) != len(written_track.measures):
        problems.append(
            f"measures {len(truth_track.measures)} != {len(written_track.measures)}")
        return problems
    beat_total = note_total = 0
    for index, (tm, wm) in enumerate(zip(truth_track.measures, written_track.measures), start=1):
        th, wh = truth.measureHeaders[index - 1], written.measureHeaders[index - 1]
        if (th.timeSignature.numerator, th.timeSignature.denominator.value) != (
            wh.timeSignature.numerator,
            wh.timeSignature.denominator.value,
        ):
            problems.append(f"measure {index}: 拍号不一致")
        if th.keySignature.value != wh.keySignature.value:
            problems.append(f"measure {index}: 调号不一致")
        tbeats = [b for b in tm.voices[0].beats if b.status != gp.BeatStatus.empty]
        wbeats = [b for b in wm.voices[0].beats if b.status != gp.BeatStatus.empty]
        if len(tbeats) != len(wbeats):
            problems.append(f"measure {index}: {len(tbeats)} 拍 != {len(wbeats)} 拍")
            continue
        for beat_index, (tb, wb) in enumerate(zip(tbeats, wbeats), start=1):
            beat_total += 1
            if (tb.duration.value, bool(tb.duration.isDotted), tb.status != gp.BeatStatus.rest) != (
                wb.duration.value,
                bool(wb.duration.isDotted),
                wb.status != gp.BeatStatus.rest,
            ):
                problems.append(f"measure {index} beat {beat_index}: 时值/休止不一致")
            tnotes = sorted(_note_key(n, string_count) for n in tb.notes)
            wnotes = sorted(_note_key(n, string_count) for n in wb.notes)
            note_total += len(tnotes)
            if tnotes != wnotes:
                problems.append(f"measure {index} beat {beat_index}: 音符不一致")
    print(f"verify: measures={len(truth_track.measures)} beats={beat_total} notes={note_total}")
    return problems


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--truth", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--title", default=None)
    parser.add_argument("--artist", default=None)
    parser.add_argument("--tabber", default=None)
    parser.add_argument("--written", type=Path, default=None)
    args = parser.parse_args()

    song = gp.parse(str(args.truth), encoding="cp936")
    document = convert(
        args.truth,
        args.title if args.title is not None else song.title,
        args.artist if args.artist is not None else song.artist,
        args.tabber if args.tabber is not None else song.tab,
    )
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(document, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {args.out}: measures={len(document['measures'])}")

    if args.written is not None:
        problems = verify(args.truth, args.written)
        if problems:
            for problem in problems[:20]:
                print(f"MISMATCH {problem}", file=sys.stderr)
            print(f"verify failed: {len(problems)} 处不一致", file=sys.stderr)
            return 1
        print("verify ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
