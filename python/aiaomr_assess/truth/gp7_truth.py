"""GP7/GP8 `.gp` truth reader（纯 Python：ZIP + GPIF XML，无 PyGuitarPro/Node 依赖）。

只读 `Content/score.gpif`，产出与旧二进制 truth（PyGuitarPro 时代）相同口径的
结构事实与 measure truth。当前 truth 语料用 alphaTab Gp7Exporter（容器 VERSION 7.0，
GPIF GPVersion 8.1.3）导出；reader 不依赖特定 writer，但按 GPIF 8.x 的常见布局解析。

本模块不读图片、不猜图上没有的东西；音符必须携带 TAB 的 String/Fret（与旧 truth 口径
一致）。正常 truth 加载只接受 `.gp`；旧二进制 truth 的显式 Python 读取已随迁移退役。
"""

from __future__ import annotations

import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path
from typing import Any

TICKS_PER_BEAT = 480

NOTE_VALUES = {
    "Long": -4,
    "DoubleWhole": -2,
    "Whole": 1,
    "Half": 2,
    "Quarter": 4,
    "Eighth": 8,
    "16th": 16,
    "32nd": 32,
    "64th": 64,
    "128th": 128,
    "256th": 256,
}


class GP7TruthError(RuntimeError):
    """`.gp` truth 文件读取失败（数据错误，由调用方转为 TruthError/MeasureTruthError）。"""


def _text(el: ET.Element | None, path: str, default: str | None = None) -> str | None:
    if el is None:
        return default
    child = el.find(path)
    if child is None or child.text is None:
        return default
    return child.text


def _as_int(text: str | None, default: int = 0) -> int:
    try:
        return int((text or "").strip())
    except ValueError:
        return default


def _empty_runs(empty_measures: list[int]) -> list[dict[str, int]]:
    runs: list[dict[str, int]] = []
    for measure in empty_measures:
        if runs and measure == runs[-1]["last"] + 1:
            runs[-1]["last"] = measure
            runs[-1]["count"] += 1
        else:
            runs.append({"first": measure, "last": measure, "count": 1})
    return runs


def _read_gpif(path: Path) -> ET.Element:
    try:
        with zipfile.ZipFile(path) as zf:
            names = zf.namelist()
            gpif = next((name for name in names if name.endswith("score.gpif")), None)
            if gpif is None:
                raise GP7TruthError(f".gp 缺少 Content/score.gpif: {path}")
            raw = zf.read(gpif)
    except GP7TruthError:
        raise
    except (OSError, zipfile.BadZipFile, KeyError) as exc:
        raise GP7TruthError(f".gp 读取失败: {path}: {exc}") from exc
    try:
        return ET.fromstring(raw.decode("utf-8"))
    except (UnicodeDecodeError, ET.ParseError) as exc:
        raise GP7TruthError(f"GPIF XML 解析失败: {path}: {exc}") from exc


class GP7File:
    """一个 `.gp` truth 文件的 GPIF 索引；结构读取与 measure 读取共用解析结果。"""

    def __init__(self, path: str | Path):
        self.path = Path(path)
        self.root = _read_gpif(self.path)
        self.tracks = self._parse_tracks()
        self.track_by_id = {str(track["id"]): track for track in self.tracks}
        self.track_order = self._track_order()
        self.masterbars = self._parse_masterbars()
        self.bars = self._parse_bars()
        self.voices = self._parse_voices()
        self.beats = self._parse_beats()
        self.rhythms = self._parse_rhythms()
        self.notes = self._parse_notes()
        self._bar_refs_cache: list[dict[tuple[int, int], str | None]] | None = None

    def _parse_tracks(self) -> list[dict[str, Any]]:
        out: list[dict[str, Any]] = []
        for track in self.root.findall("Tracks/Track"):
            staves: list[dict[str, Any]] = []
            for staff in track.findall("Staves/Staff"):
                pitches: list[int] = []
                for prop in staff.findall("Properties/Property"):
                    if prop.get("name") == "Tuning":
                        text = _text(prop, "Pitches", "") or ""
                        pitches = [_as_int(token) for token in text.split()]
                staves.append({"tuning_low_to_high": pitches})
            out.append({"id": track.get("id"), "name": _text(track, "Name", "") or "",
                        "staves": staves})
        return out

    def _track_order(self) -> list[dict[str, Any]]:
        mapping: list[str] = []
        master = self.root.find("MasterTrack")
        if master is not None:
            mapping = [token for token in (_text(master, "Tracks", "") or "").split() if token]
        ordered = [self.track_by_id[token] for token in mapping if token in self.track_by_id]
        return ordered or list(self.tracks)

    def _parse_masterbars(self) -> list[dict[str, Any]]:
        out: list[dict[str, Any]] = []
        for index, mb in enumerate(self.root.findall("MasterBars/MasterBar")):
            time_text = (_text(mb, "Time", "4/4") or "4/4").strip()
            try:
                numerator, denominator = [int(part) for part in time_text.split("/")]
            except ValueError:
                numerator, denominator = 4, 4
            key = mb.find("Key")
            fifths = _as_int(_text(key, "AccidentalCount", "0"), 0)
            mode = (_text(key, "Mode", "Major") or "Major").lower()
            refs = (_text(mb, "Bars", "") or "").split()
            repeats: list[dict[str, Any]] = []
            endings: list[dict[str, Any]] = []
            for repeat in mb.findall("Repeat"):
                if (repeat.get("start") or "").lower() == "true":
                    repeats.append({"measure": index + 1, "kind": "repeat_start"})
                if (repeat.get("end") or "").lower() == "true" and repeat.get("count"):
                    repeats.append({"measure": index + 1, "kind": "repeat_end",
                                    "times": _as_int(repeat.get("count"), 1)})
            alt = mb.find("AlternateEndings")
            if alt is not None and (alt.text or "").strip():
                mask = 0
                for token in alt.text.split():
                    value = _as_int(token, -1)
                    if value >= 0:
                        mask |= 1 << value
                if mask:
                    endings.append({"measure": index + 1, "pass": mask})
            out.append({"index": index + 1, "numerator": numerator,
                        "denominator": denominator, "fifths": fifths,
                        "major": mode == "major", "bars": refs,
                        "repeats": repeats, "endings": endings})
        return out

    def _parse_bars(self) -> dict[str, dict[str, Any]]:
        out: dict[str, dict[str, Any]] = {}
        for bar in self.root.findall("Bars/Bar"):
            bar_id = bar.get("id")
            out[bar_id] = {
                "id": bar_id,
                "voices": (_text(bar, "Voices", "") or "").split(),
                "clef": _text(bar, "Clef", "") or "",
            }
        return out

    def _parse_voices(self) -> dict[str, list[str]]:
        out: dict[str, list[str]] = {}
        for voice in self.root.findall("Voices/Voice"):
            out[voice.get("id")] = [token for token in (_text(voice, "Beats", "") or "").split()]
        return out

    def _parse_beats(self) -> dict[str, dict[str, Any]]:
        out: dict[str, dict[str, Any]] = {}
        for beat in self.root.findall("Beats/Beat"):
            beat_id = beat.get("id")
            rhythm = beat.find("Rhythm")
            legato = beat.find("Legato")
            out[beat_id] = {
                "id": beat_id,
                "rhythm_ref": rhythm.get("ref") if rhythm is not None else None,
                "notes": [token for token in (_text(beat, "Notes", "") or "").split()],
                "legato": None if legato is None else (
                    legato.get("origin") == "true", legato.get("destination") == "true"),
            }
        return out

    def _parse_rhythms(self) -> dict[str, dict[str, Any]]:
        out: dict[str, dict[str, Any]] = {}
        for rhythm in self.root.findall("Rhythms/Rhythm"):
            value = NOTE_VALUES.get((_text(rhythm, "NoteValue", "") or "").strip(), 0)
            dots = 0
            dot = rhythm.find("AugmentationDot")
            if dot is not None:
                dots = _as_int(dot.get("count"), 0)
            tuplet = rhythm.find("PrimaryTuplet")
            num = _as_int(tuplet.get("num"), -1) if tuplet is not None else -1
            den = _as_int(tuplet.get("den"), -1) if tuplet is not None else -1
            out[rhythm.get("id")] = {"value": value, "dots": dots, "num": num, "den": den}
        return out

    def _parse_notes(self) -> dict[str, dict[str, Any]]:
        out: dict[str, dict[str, Any]] = {}
        for note in self.root.findall("Notes/Note"):
            props = {prop.get("name"): prop for prop in note.findall("Properties/Property")}
            string = None
            fret = None
            if "String" in props:
                string = _as_int(_text(props["String"], "String", "0")) + 1  # 1=最低弦
            if "Fret" in props:
                fret = _as_int(_text(props["Fret"], "Fret", "0"))
            tie = note.find("Tie")
            slide_names: list[str] = []
            if "Slide" in props:
                flags = _as_int(_text(props["Slide"], "Flags", "0"))
                for bit, name in (
                    (1, "shiftSlideTo"), (2, "legatoSlideTo"), (4, "outDownwards"),
                    (8, "outUpwards"), (16, "intoFromBelow"), (32, "intoFromAbove"),
                ):
                    if flags & bit:
                        slide_names.append(name)
                if flags & 64:
                    slide_names.append("pickSlideDown")
                if flags & 128:
                    slide_names.append("pickSlideUp")
            hopo_origin = props.get("HopoOrigin")
            out[note.get("id")] = {
                "id": note.get("id"),
                "string": string,
                "fret": fret,
                "tie_in": tie is not None and (tie.get("destination") or "").lower() == "true",
                "tie_out": tie is not None and (tie.get("origin") or "").lower() == "true",
                "slides": sorted(set(slide_names)),
                "hammer": hopo_origin is not None and hopo_origin.find("Enable") is not None,
            }
        return out

    @property
    def bar_refs(self) -> list[dict[tuple[int, int], str | None]]:
        if self._bar_refs_cache is not None:
            return self._bar_refs_cache
        out: list[dict[tuple[int, int], str | None]] = []
        for mb in self.masterbars:
            mapping: dict[tuple[int, int], str | None] = {}
            pos = 0
            for track_index, track in enumerate(self.track_order):
                for staff_index in range(len(track["staves"])):
                    ref = mb["bars"][pos] if pos < len(mb["bars"]) else None
                    mapping[(track_index, staff_index)] = (
                        None if ref in (None, "-1") else ref)
                    pos += 1
            out.append(mapping)
        self._bar_refs_cache = out
        return out

    def _bar_for(self, measure_index: int, track_index: int = 0,
                 staff_index: int = 0) -> str | None:
        return self.bar_refs[measure_index].get((track_index, staff_index))

    def _measure_empty(self, measure_index: int, track_index: int = 0,
                       staff_index: int = 0) -> bool:
        bar_id = self._bar_for(measure_index, track_index, staff_index)
        if bar_id is None or bar_id not in self.bars:
            return True
        for voice_id in self.bars[bar_id]["voices"]:
            if voice_id == "-1" or voice_id not in self.voices:
                continue
            for beat_id in self.voices[voice_id]:
                if beat_id == "-1" or beat_id not in self.beats:
                    continue
                if any(note_id in self.notes for note_id in self.beats[beat_id]["notes"]):
                    return False
        return True

    def _initial_tempo(self) -> int:
        master = self.root.find("MasterTrack")
        if master is not None:
            for automation in master.findall("Automations/Automation"):
                if (_text(automation, "Type", "") or "") == "Tempo":
                    value = (_text(automation, "Value", "0") or "0").split()
                    return _as_int(value[0] if value else "0", 0)
        return 0

    def truth_source(self, track_index: int = 0, staff_index: int = 0) -> dict[str, Any]:
        """结构事实；字段与 `TruthSource` 对齐。"""
        if track_index >= len(self.track_order):
            raise GP7TruthError(f"track_index={track_index} 超出 {self.path} 的轨数")
        track = self.track_order[track_index]
        if staff_index >= len(track["staves"]):
            raise GP7TruthError(f"staff_index={staff_index} 超出 {self.path} 的 staff 数")
        tuning = list(reversed(track["staves"][staff_index]["tuning_low_to_high"]))
        empty_measures = [index + 1 for index in range(len(self.masterbars))
                          if self._measure_empty(index, track_index, staff_index)]
        time_signatures: list[dict[str, int]] = []
        key_changes: list[dict[str, Any]] = []
        repeats: list[dict[str, Any]] = []
        endings: list[dict[str, Any]] = []
        for index, mb in enumerate(self.masterbars):
            sig = {"beats": mb["numerator"], "beat_type": mb["denominator"]}
            if not time_signatures or (
                    time_signatures[-1]["beats"] != sig["beats"]
                    or time_signatures[-1]["beat_type"] != sig["beat_type"]):
                time_signatures.append({"measure": index + 1, **sig})
            key = {"fifths": mb["fifths"], "major": mb["major"]}
            if not key_changes or (
                    key_changes[-1]["fifths"] != key["fifths"]
                    or key_changes[-1]["major"] != key["major"]):
                key_changes.append({"measure": index + 1, **key})
            repeats.extend(mb["repeats"])
            endings.extend(mb["endings"])
        endings.sort(key=lambda item: (item["measure"], item["pass"]))
        notes: list[str] = []
        if not repeats:
            notes.append("truth 无 repeat 起止")
        if not endings:
            notes.append("truth 无 alternate ending")
        notes.append("GP7 truth 不编码导航（Segno/Coda/Fine/DC/DS）、simile、8va；这些只作 review")
        return {
            "truth_measures": len(self.masterbars),
            "tempo": self._initial_tempo(),
            "string_count": len(tuning),
            "track_count": len(self.track_order),
            "track_names": [item["name"] for item in self.track_order],
            "tuning_midi": tuning,
            "empty_runs": _empty_runs(empty_measures),
            "empty_measures": empty_measures,
            "time_signatures": time_signatures,
            "key_changes": key_changes,
            "repeats": repeats,
            "endings": endings,
            "notes": notes,
        }

    @staticmethod
    def _duration_ticks(rhythm: dict[str, Any], ticks_per_beat: int) -> int:
        value = int(rhythm["value"])
        if value <= 0:
            return 0
        ticks = (ticks_per_beat * 4) // value
        dots = int(rhythm["dots"])
        if dots == 1:
            ticks = ticks * 3 // 2
        elif dots == 2:
            ticks = ticks * 7 // 4
        elif dots > 0:
            ticks = ticks * (2 ** (dots + 1) - 1) // (2 ** dots)
        num = int(rhythm["num"])
        den = int(rhythm["den"])
        if num > 0 and den > 0:
            ticks = ticks * den // num
        return int(ticks)

    def measure_truth(self, track_index: int = 0, staff_index: int = 0,
                      ticks_per_beat: int = TICKS_PER_BEAT) -> dict[str, Any]:
        """逐小节 beats/notes 事实；字段与 `measure_truth_load.MeasureTruth` 对齐。"""
        if track_index >= len(self.track_order):
            raise GP7TruthError(f"track_index={track_index} 超出 {self.path} 的轨数")
        track = self.track_order[track_index]
        if staff_index >= len(track["staves"]):
            raise GP7TruthError(f"staff_index={staff_index} 超出 {self.path} 的 staff 数")
        string_count = len(track["staves"][staff_index]["tuning_low_to_high"])
        parsed: list[dict[str, Any]] = []
        notes_total = rest_beats = tie_in_total = slide_notes_total = hammer_notes_total = 0
        duration_histogram: dict[str, int] = {}
        multi_voice_measures: list[int] = []
        bar_mismatches: list[dict[str, Any]] = []
        warnings: list[str] = []
        for index, mb in enumerate(self.masterbars):
            measure_no = index + 1
            beat_type = mb["denominator"] or 4
            bar_ticks = int(mb["numerator"] * ticks_per_beat * 4 / beat_type)
            bar_id = self._bar_for(index, track_index, staff_index)
            events: list[tuple[int, int, dict[str, Any], dict[str, Any]]] = []
            active_voices: list[int] = []
            if bar_id is not None and bar_id in self.bars:
                bar = self.bars[bar_id]
                for voice_index, voice_id in enumerate(bar["voices"]):
                    if voice_id == "-1" or voice_id not in self.voices:
                        continue
                    voice_beats: list[tuple[dict[str, Any], dict[str, Any]]] = []
                    for beat_id in self.voices[voice_id]:
                        if beat_id == "-1" or beat_id not in self.beats:
                            continue
                        beat = self.beats[beat_id]
                        rhythm_ref = beat["rhythm_ref"]
                        if rhythm_ref not in self.rhythms:
                            raise GP7TruthError(
                                f"measure {measure_no}: beat {beat_id} 缺 rhythm {rhythm_ref}")
                        rhythm = self.rhythms[rhythm_ref]
                        if int(rhythm["value"]) <= 0:
                            raise GP7TruthError(
                                f"measure {measure_no}: beat {beat_id} 时值未知/不支持")
                        voice_beats.append((beat, rhythm))
                    if any(beat["notes"] for beat, _rhythm in voice_beats):
                        active_voices.append(voice_index)
                    tick_acc = 0
                    for beat, rhythm in voice_beats:
                        events.append((tick_acc, voice_index, beat, rhythm))
                        tick_acc += self._duration_ticks(rhythm, ticks_per_beat)
                if len(active_voices) > 1:
                    multi_voice_measures.append(measure_no)
            events.sort(key=lambda item: (item[0], item[1]))
            beats: list[dict[str, Any]] = []
            for start, _voice_index, beat, rhythm in events:
                ticks = self._duration_ticks(rhythm, ticks_per_beat)
                nominal = int(rhythm["value"])
                notes: list[dict[str, Any]] = []
                for note_id in beat["notes"]:
                    note = self.notes.get(note_id)
                    if note is None:
                        raise GP7TruthError(
                            f"measure {measure_no}: note id {note_id} 缺定义")
                    if note["string"] is None or note["fret"] is None:
                        raise GP7TruthError(
                            f"measure {measure_no}: note {note_id} 缺 String/Fret（TAB truth 必需）")
                    note_json: dict[str, Any] = {
                        "string": int(note["string"]),
                        "fret": int(note["fret"]),
                        "tie_in": bool(note["tie_in"]),
                        "tie_out": bool(note["tie_out"]),
                    }
                    if note["slides"]:
                        note_json["slides"] = list(note["slides"])
                        slide_notes_total += 1
                    if note["hammer"]:
                        note_json["hammer"] = True
                        hammer_notes_total += 1
                    if note["tie_in"]:
                        tie_in_total += 1
                    notes.append(note_json)
                    notes_total += 1
                is_rest = len(beat["notes"]) == 0
                beat_json: dict[str, Any] = {
                    "tick": int(start),
                    "duration_ticks": ticks,
                    "duration": nominal,
                    "rest": bool(is_rest),
                    "notes": notes,
                }
                if is_rest:
                    rest_beats += 1
                else:
                    key = str(nominal) + ("d" * int(rhythm["dots"]) if rhythm["dots"] else "")
                    duration_histogram[key] = duration_histogram.get(key, 0) + 1
                beats.append(beat_json)
            beats.sort(key=lambda item: item["tick"])
            implicit_rest = False
            if not beats:
                beats = [{"tick": 0, "duration_ticks": bar_ticks, "rest": True, "notes": []}]
                rest_beats += 1
                implicit_rest = True
            total_ticks = sum(int(beat["duration_ticks"]) for beat in beats)
            if total_ticks != bar_ticks:
                bar_mismatches.append({
                    "measure": measure_no,
                    "sum_duration_ticks": total_ticks,
                    "bar_ticks": bar_ticks,
                    "time_signature": {"beats": mb["numerator"], "beat_type": mb["denominator"]},
                })
            parsed.append({
                "index": measure_no,
                "printed": measure_no,
                "time_signature": {"beats": mb["numerator"], "beat_type": mb["denominator"]},
                "bar_ticks": bar_ticks,
                "implicit_rest": implicit_rest,
                "beats": beats,
            })
        if not bar_mismatches:
            warnings.append("所有小节 sum(duration_ticks) == 拍号 bar_ticks")
        return {
            "ticks_per_beat": ticks_per_beat,
            "string_count": string_count,
            "measures": parsed,
            "notes_total": notes_total,
            "rest_beats": rest_beats,
            "tie_in_total": tie_in_total,
            "slide_notes_total": slide_notes_total,
            "hammer_notes_total": hammer_notes_total,
            "duration_histogram": duration_histogram,
            "multi_voice_measures": multi_voice_measures,
            "bar_mismatches": bar_mismatches,
            "warnings": warnings,
        }


def read_structure(path: str | Path, *, track_index: int = 0,
                   staff_index: int = 0) -> dict[str, Any]:
    """读取 `.gp` 的结构事实（`TruthSource` 字段，不含 path）。"""
    return GP7File(path).truth_source(track_index=track_index, staff_index=staff_index)


def read_measure(path: str | Path, *, ticks_per_beat: int = TICKS_PER_BEAT,
                 track_index: int = 0, staff_index: int = 0) -> dict[str, Any]:
    """读取 `.gp` 的逐小节 truth（`MeasureTruth` 字段，不含 path）。"""
    return GP7File(path).measure_truth(
        track_index=track_index, staff_index=staff_index, ticks_per_beat=ticks_per_beat)
