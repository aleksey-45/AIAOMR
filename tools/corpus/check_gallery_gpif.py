#!/usr/bin/env python
"""独立核对 GP8 语料的显示拼写：`TransposedPitch`/`ConcertPitch` 与 (String, Fret)+调号一致。

为什么需要它：`tools/corpus/make_staff_gallery.mjs` 用 alphaTab 的 Gp7Exporter 写 `.gp`，
它的拼写字段有已知缺陷（gallery 实测 bar 61/63/64 共 6 个音）。`.mjs` 里已有拼写后处理，
这个脚本是**独立于 alphaTab** 的第二道核对：只读 GP8 zip 里的 `Content/score.gpif` 与
`truth.json`，按"弦号+品 → 发声音高 → 书写/显示音高 → 调号拼写"的口径逐音校验。

口径（与 `src/aiaomr/score/staff/pitch.py` 的书写音高反向一致）：
- GPIF 的 `<String>` 是 0 基弦号：0 = 最高弦 G2 … 3 = 最低弦 E1，对应 `GPIF_TUNING`；
- 显示音高（ConcertPitch）= 发声音高 + 12；`TransposedPitch` = ConcertPitch + 12；
- 调号内音名用调号拼写（显式写升降号），调号外半音：升号调/C 大调优先升号，降号调优先降号；
- 八度按 MIDI 的 `(octave + 1) * 12` 反推。

用法：
    .venv/Scripts/python.exe tools/corpus/check_gallery_gpif.py --gp tests/fixtures/staff/gallery/gallery.gp
    .venv/Scripts/python.exe tools/corpus/check_gallery_gpif.py --gp out/tmp/gallery_fixed.gp

退出码：0 = 0 不一致；1 = 有不一致（先红后绿用这个当门）。
"""

from __future__ import annotations

import argparse
import json
import sys
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_GP = ROOT / "tests" / "fixtures" / "staff" / "gallery" / "gallery.gp"
DEFAULT_TRUTH = ROOT / "tests" / "fixtures" / "staff" / "gallery" / "truth.json"

# GPIF 的 <String> 是 0 基弦号：0 = 最高弦 G2（43）… 3 = 最低弦 E1（28）。
GPIF_TUNING = [43, 38, 33, 28]

LETTERS = "CDEFGAB"
LETTER_SEMITONES = {"C": 0, "D": 2, "E": 4, "F": 5, "G": 7, "A": 9, "B": 11}
SHARP_ORDER = "FCGDAEB"
FLAT_ORDER = "BEADGCF"


def local(tag: str) -> str:
    return tag.split("}")[-1]


def child(element: ET.Element | None, name: str) -> ET.Element | None:
    if element is None:
        return None
    for candidate in element:
        if local(candidate.tag) == name:
            return candidate
    return None


def text_of(element: ET.Element | None, name: str) -> str | None:
    candidate = child(element, name)
    return None if candidate is None else (candidate.text or "").strip()


def containers(root: ET.Element, tag: str) -> ET.Element:
    for element in root.iter():
        if local(element.tag) == tag and len(list(element)) > 0:
            return element
    raise ValueError(f"GPIF 里找不到非空 <{tag}> 容器")


def index_by_id(container: ET.Element) -> dict[int, ET.Element]:
    return {int(element.get("id")): element for element in container}


def property_pitch(note: ET.Element, name: str) -> tuple[str, str, int]:
    for prop in note.findall("Properties/Property"):
        if prop.get("name") != name:
            continue
        step = accidental = None
        octave = None
        for element in prop.iter():
            tag = local(element.tag)
            if tag == "Step":
                step = (element.text or "").strip()
            elif tag == "Accidental":
                accidental = (element.text or "").strip()
            elif tag == "Octave":
                octave = int((element.text or "0").strip())
        if step is None or octave is None:
            raise ValueError(f"Note 的 {name} 缺 Step/Octave")
        return step, accidental or "", octave
    raise ValueError(f"Note 缺 {name}")


def property_value(note: ET.Element, name: str) -> str | None:
    for prop in note.findall("Properties/Property"):
        if prop.get("name") != name:
            continue
        for element in prop.iter():
            if local(element.tag) == name:
                return (element.text or "").strip()
    return None


def midi_of_pitch(step: str, accidental: str, octave: int) -> int:
    value = (octave + 1) * 12 + LETTER_SEMITONES[step]
    if accidental in ("#", "Sharp"):
        value += 1
    elif accidental in ("b", "Flat"):
        value -= 1
    return value


def alterations(accidental_count: int) -> dict[str, int]:
    result: dict[str, int] = {}
    if accidental_count > 0:
        for letter in SHARP_ORDER[:accidental_count]:
            result[letter] = 1
    elif accidental_count < 0:
        for letter in FLAT_ORDER[: -accidental_count]:
            result[letter] = -1
    return result


def spell(midi: int, key_alterations: dict[str, int], accidental_count: int) -> tuple[str, str, int]:
    tone = midi % 12
    for letter in LETTERS:
        delta = key_alterations.get(letter, 0)
        if (LETTER_SEMITONES[letter] + delta) % 12 == tone:
            natural = midi - delta
            return letter, "#" if delta > 0 else ("b" if delta < 0 else ""), natural // 12 - 1
    direction = -1 if accidental_count < 0 else 1
    for letter in LETTERS:
        if (LETTER_SEMITONES[letter] + direction) % 12 == tone:
            natural = midi - direction
            return letter, "#" if direction > 0 else "b", natural // 12 - 1
    raise ValueError(f"无法拼写 MIDI {midi}")


def bar_keys(master_bars: list[ET.Element]) -> list[int]:
    keys: list[int] = []
    current = 0
    for master in master_bars:
        accidental_text = text_of(child(master, "Key"), "AccidentalCount")
        if accidental_text not in (None, ""):
            current = int(accidental_text)
        keys.append(current)
    return keys


def read_gpif(path: Path) -> ET.Element:
    with zipfile.ZipFile(path) as archive:
        return ET.fromstring(archive.read("Content/score.gpif"))


def collect_notes(root: ET.Element) -> list[tuple[int, int, str]]:
    """按"小节 → 声部 → 拍 → Note id"的顺序返回 [(bar_index, note_id, note_block)]。"""
    bars = index_by_id(containers(root, "Bars"))
    voices = index_by_id(containers(root, "Voices"))
    beats = index_by_id(containers(root, "Beats"))
    notes = index_by_id(containers(root, "Notes"))
    master_bars = [element for element in root.iter() if local(element.tag) == "MasterBar"]
    ordered: list[tuple[int, int, str]] = []
    for bar_index in range(len(master_bars)):
        bar = bars[bar_index]
        voice_ids = [int(value) for value in (text_of(bar, "Voices") or "").split()]
        for voice_id in voice_ids:
            beat_ids = [int(value) for value in (text_of(voices[voice_id], "Beats") or "").split()]
            for beat_id in beat_ids:
                note_ids = [int(value) for value in (text_of(beats[beat_id], "Notes") or "").split()]
                for note_id in note_ids:
                    ordered.append((bar_index, note_id, notes[note_id]))
    return ordered


def check(gp_path: Path, truth_path: Path) -> list[str]:
    root = read_gpif(gp_path)
    truth = json.loads(truth_path.read_text(encoding="utf-8"))
    master_bars = [element for element in root.iter() if local(element.tag) == "MasterBar"]
    keys = bar_keys(master_bars)
    ordered = collect_notes(root)
    truth_sequence: list[tuple[int, dict]] = []
    for bar in truth["bars"]:
        for beat in bar["beats"]:
            for note in beat["notes"]:
                truth_sequence.append((bar["index"] - 1, note))
    problems: list[str] = []
    if len(ordered) != len(truth_sequence):
        problems.append(f"Note 数 {len(ordered)} != truth 音数 {len(truth_sequence)}")
    for (bar_index, note_id, note), (truth_bar, want) in zip(ordered, truth_sequence):
        label = f"bar {bar_index + 1} note {note_id}"
        if bar_index != truth_bar:
            problems.append(f"{label}: 小节归属不一致")
            continue
        string_text = property_value(note, "String")
        fret_text = property_value(note, "Fret")
        sounding = GPIF_TUNING[int(string_text)] + int(fret_text)
        if sounding != want["pitch"]:
            problems.append(f"{label}: 弦品发声音高 {sounding} != truth pitch {want['pitch']}")
        written = want["writtenPitch"]
        expected_alterations = alterations(keys[bar_index])
        expected_concert = spell(written, expected_alterations, keys[bar_index])
        expected_transposed = spell(written + 12, expected_alterations, keys[bar_index])
        concert = property_pitch(note, "ConcertPitch")
        transposed = property_pitch(note, "TransposedPitch")
        if midi_of_pitch(*concert) != written:
            problems.append(f"{label}: ConcertPitch {concert} 音高 {midi_of_pitch(*concert)} != truth writtenPitch {written}")
        if midi_of_pitch(*transposed) != written + 12:
            problems.append(
                f"{label}: TransposedPitch {transposed} 音高 {midi_of_pitch(*transposed)} != writtenPitch+12 {written + 12}"
            )
        if concert != expected_concert:
            problems.append(f"{label}: ConcertPitch {concert} 拼写 != 调号拼写 {expected_concert}")
        if transposed != expected_transposed:
            problems.append(f"{label}: TransposedPitch {transposed} 拼写 != 调号拼写 {expected_transposed}")
    return problems


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="核对 GP8 语料的显示拼写（TransposedPitch/ConcertPitch 与 Midi+调号一致）")
    parser.add_argument("--gp", type=Path, default=DEFAULT_GP)
    parser.add_argument("--truth", type=Path, default=DEFAULT_TRUTH)
    args = parser.parse_args(argv)
    if not args.gp.exists():
        parser.error(f"找不到 {args.gp}")
    if not args.truth.exists():
        parser.error(f"找不到 {args.truth}")
    root = read_gpif(args.gp)
    note_count = len(collect_notes(root))
    problems = check(args.gp, args.truth)
    print(f"GP 文件: {args.gp}")
    print(f"truth  : {args.truth}")
    print(f"Note 数: {note_count}")
    if problems:
        print(f"拼写不一致: {len(problems)} 处")
        for problem in problems[:20]:
            print(f"  - {problem}")
        if len(problems) > 20:
            print(f"  ... 其余 {len(problems) - 20} 处省略")
        return 1
    print("拼写不一致: 0 处（ConcertPitch/TransposedPitch 与 Midi+调号全部一致）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
