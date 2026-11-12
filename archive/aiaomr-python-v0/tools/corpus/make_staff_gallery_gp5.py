#!/usr/bin/env python
"""把 `truth.json` 写成 `.gp5` 兜底副本（Guitar Pro 8 走 legacy 导入时用）。

为什么还要一份 `.gp5`：`.gp`（GPIF）是 GP8 原生格式，但 alphaTab 的导出器只写
`score.gpif` 这一层，缺少 GP8 原文件里的 Stylesheets/ScoreViews 等视图文件，页面上
是否同时显示五线谱和 TAB 取决于 GP8 的默认视图。`.gp5` 的谱表显示开关是文件里的
显式字段（notation/tablature），导入路径也最老最稳，所以留一份兜底。

用法：
    .venv/Scripts/python.exe tools/corpus/make_staff_gallery_gp5.py
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src"))

import guitarpro as gp  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
GALLERY = ROOT / "tests" / "fixtures" / "staff" / "gallery"
TRUTH = GALLERY / "truth.json"
OUTPUT = GALLERY / "gallery.gp5"

DURATIONS = {
    "whole": gp.Duration.whole,
    "half": gp.Duration.half,
    "quarter": gp.Duration.quarter,
    "eighth": gp.Duration.eighth,
    "16th": gp.Duration.sixteenth,
    "32nd": gp.Duration.thirtySecond,
}
KEYS = {0: gp.KeySignature.CMajor, 1: gp.KeySignature.GMajor, -1: gp.KeySignature.FMajor, -2: gp.KeySignature.BMajorFlat}
# GP5 的小节头里拍号变更会带 4 个连梁分组字节；这里给常见拍号一个合理分组。
BEAMS = {
    (4, 4): [2, 2, 2, 2],
    (3, 4): [2, 2, 2, 0],
    (2, 4): [2, 2, 0, 0],
    (2, 2): [4, 4, 0, 0],
    (6, 8): [3, 3, 0, 0],
    (12, 8): [3, 3, 3, 3],
    (5, 4): [2, 2, 2, 2],
}


def build_song(truth: dict) -> gp.Song:
    song = gp.Song()
    song.tracks.clear()
    song.measureHeaders.clear()
    song.title = truth["title"]
    song.artist = "template gallery"
    song.tempo = 90

    track = gp.Track(song, number=1, name="Bass")
    tuning = truth["tuning"]["values"]  # 低音在前：[28, 33, 38, 43]
    track.strings = [
        gp.GuitarString(number=index + 1, value=tuning[len(tuning) - 1 - index])
        for index in range(len(tuning))
    ]
    track.channel.instrument = 33
    track.fretCount = 24
    track.clefTranspose = -12
    track.settings.notation = True
    track.settings.tablature = True
    track.settings.diagramsAreBelow = False
    song.tracks.append(track)

    for _ in truth["bars"]:
        song.newMeasure()

    for bar in truth["bars"]:
        header = song.measureHeaders[bar["index"] - 1]
        ts = tuple(bar["timeSignature"])
        # 每一小节都显式赋值：GP5 写出器只把"和上一小节不同"的值写进 flags，
        # 留默认值会让未变化的拍号/调号被误写成 4/4 / C。
        header.timeSignature = gp.TimeSignature(ts[0], gp.Duration(ts[1]))
        header.timeSignature.beams = list(BEAMS[ts])
        header.keySignature = KEYS[bar["keySignature"]]

    for bar in truth["bars"]:
        voice = track.measures[bar["index"] - 1].voices[0]
        for item in bar["beats"]:
            duration = gp.Duration(DURATIONS[item["durationName"]], isDotted=item["dots"] == 1)
            if item["tuplet"]:
                duration.tuplet = gp.Tuplet(item["tuplet"]["numerator"], item["tuplet"]["denominator"])
            status = gp.BeatStatus.rest if item["rest"] else gp.BeatStatus.normal
            beat = gp.Beat(voice, duration=duration, status=status)
            for note in item["notes"]:
                string_number = len(tuning) - note["string"] + 1  # 本项目 1 = 最低弦 → GP 1 = 最高弦
                gp_note = gp.Note(beat, value=note["fret"], string=string_number)
                if note["tieFromPrevious"]:
                    gp_note.type = gp.NoteType.tie
                beat.notes.append(gp_note)
            voice.beats.append(beat)
    return song


def verify(song: gp.Song, truth: dict) -> list[str]:
    problems: list[str] = []
    if len(song.measureHeaders) != len(truth["bars"]):
        problems.append(f"小节数 {len(song.measureHeaders)} != {len(truth['bars'])}")
    track = song.tracks[0]
    for bar in truth["bars"]:
        index = bar["index"] - 1
        header = song.measureHeaders[index]
        ts = tuple(bar["timeSignature"])
        if (header.timeSignature.numerator, header.timeSignature.denominator.value) != ts:
            problems.append(f"小节 {bar['index']}: 拍号不对")
        if header.keySignature != KEYS[bar["keySignature"]]:
            problems.append(f"小节 {bar['index']}: 调号不对")
        beats = track.measures[index].voices[0].beats
        if len(beats) != len(bar["beats"]):
            problems.append(f"小节 {bar['index']}: 拍数 {len(beats)} != {len(bar['beats'])}")
            continue
        for beat_index, (got, want) in enumerate(zip(beats, bar["beats"]), start=1):
            if got.duration.value != DURATIONS[want["durationName"]]:
                problems.append(f"小节 {bar['index']} 拍 {beat_index}: 时值不对")
            if got.duration.isDotted != (want["dots"] == 1):
                problems.append(f"小节 {bar['index']} 拍 {beat_index}: 附点不对")
            want_tuplet = want["tuplet"]
            got_tuplet = got.duration.tuplet
            if want_tuplet is None:
                if (got_tuplet.enters, got_tuplet.times) != (1, 1):
                    problems.append(f"小节 {bar['index']} 拍 {beat_index}: 不应有连音")
            elif (got_tuplet.enters, got_tuplet.times) != (want_tuplet["numerator"], want_tuplet["denominator"]):
                problems.append(f"小节 {bar['index']} 拍 {beat_index}: 连音不对")
            if bool(got.status == gp.BeatStatus.rest) != want["rest"]:
                problems.append(f"小节 {bar['index']} 拍 {beat_index}: 休止标记不对")
            got_notes = sorted((note.string, note.value, note.type == gp.NoteType.tie) for note in got.notes)
            want_notes = sorted(
                (len(truth["tuning"]["values"]) - note["string"] + 1, note["fret"], note["tieFromPrevious"])
                for note in want["notes"]
            )
            if got_notes != want_notes:
                problems.append(f"小节 {bar['index']} 拍 {beat_index}: 音符不对 {got_notes} != {want_notes}")
    return problems


def main() -> int:
    truth = json.loads(TRUTH.read_text(encoding="utf-8"))
    song = build_song(truth)
    gp.write(song, str(OUTPUT), version=(5, 1, 0), encoding="cp936")

    parsed = gp.parse(str(OUTPUT), encoding="cp936")
    problems = verify(parsed, truth)
    if problems:
        print(json.dumps({"ok": False, "problems": problems[:20]}, ensure_ascii=False, indent=1))
        return 1
    print(json.dumps({
        "ok": True,
        "out": str(OUTPUT),
        "bytes": OUTPUT.stat().st_size,
        "bars": len(truth["bars"]),
        "beats": sum(len(bar["beats"]) for bar in truth["bars"]),
        "notes": sum(len(beat["notes"]) for bar in truth["bars"] for beat in bar["beats"]),
    }, ensure_ascii=False, indent=1))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
