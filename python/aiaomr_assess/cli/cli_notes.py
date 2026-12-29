"""assessment 报告的 notes/notes_detail 文本（从 cli.py 抽出的纯文本拼装）。"""
from __future__ import annotations

from .cli_units import Unit, manifest_stitch_domain

NOTES_PURIFY = (
    "purify 模式（M1 smoke，默认）：只核对页数/尺寸/mask、页语义、frame_order、"
    "class_match 与 review 资产；不评 skeleton/measure/writers。pending 仅指硬门"
    "未接线/被跳过（不算通过）；informational pending 只记录、不影响退出码。"
)
NOTES_SKELETON = (
"skeleton 模式硬门：measure_count（truth_scope 内 sum(multi_rest_count)）、"
            "structure_f1（expected 里人工确认过的 P0 marks）、clef_key_time_ok（P；V 记录）、"
            "multirest_exact、crop_ok、deterministic（两跑 hash）、fatal_free；"
            "system_count/system_cells/printed_coverage/整页 sum 为记录项；"
            "gate pending = C++ 字段未接线或图面布局未冻结（不算通过）；"
            "informational pending = 记录项/备注（不影响退出码）。0/0 无样本指标记 N/A。"
)
NOTES_MEASURE = (
"measure 模式（M3-TAB，只评 TAB 读谱、不含节奏）：P 硬门 tab_note_f1>=0.95、"
            "fabrication=0、measure_coverage=1.0、crop_ok、deterministic、fatal_free；"
            "tab_tie_notes/tab_column_order_ok/abstain_rate 记录。V/hanabi 也按 truth 硬门"
            "（gated=true；2026-11-20 换真实 GP 后 69 格新弹响 247/247，旧 6 格 "
            "page/truth 冲突已清空，coverage 仍算）；V/yuai、V/stay_with_me 无 truth 走 dev-only smoke"
            "（exit/schema/计数，不评准确率、不算失败）。"
            "staff truth 模式（manifest.staff_truth）：P/staff_gallery、P/kletka、"
            "P/night_dancer、P/old_man_and_sea、V/hanabi 逐小节硬门——符头位置/空心/多检漏检、"
            "临时记号（全部 truth 小节）任何一条不等即 fail；符干/横梁/符尾 mark/hook 计数在"
            "gallery + 三个 P 真扫描单元为硬门；V/hanabi 的 stems/beams/flags/hooks 也已转硬门"
            "（bars 28/29/59/87/88/89 的渲染约定差异用 truth counts override 记录，见 "
            "assessment/V/bass/hanabi/truth/staff_symbols_truth.json）；truth 派生自 GP8 排版口径，"
            "不读检测器输出。"
            "staff truth 单元若同时有 expected/measure.json（kletka/night_dancer/"
            "old_man_and_sea/hanabi），复用同一次 CLI dump 再跑 measure 门（含 tab_slide_notes），"
            "unit status 需 staff 与 measure 都 pass；deterministic 默认跑第二遍，"
            "--no-deterministic 时 measure deterministic 门 pending（gate pending 不算通过；"
            "informational pending 只记录、不影响退出码）。0/0 无样本比率指标记 N/A，"
            "零误报门（fabrication/tab_slide_notes）语义不变。"
            "recognition 默认以 --class 提示模式运行；设置 AIAOMR_ASSESS_STUB_DIR 时改走 "
            "--class auto + stub 回放（均无 DEEPSEEK_API_KEY，AI 路径未执行）；"
            "purify 只做结构 smoke（页数/内容框/掩码尺寸/审核图），没有像素或音符级 truth 门。"
)


def build_notes_detail(until: str, units: list[Unit], prepared_ids: set[str]) -> list[str]:
    """组装 report.notes_detail（纯计算，从 cli.main 抽出）。"""
    notes_detail: list[str] = []
    if until in ("skeleton", "measure"):
        uncovered = [unit for unit in units
                     if unit.unit_id not in prepared_ids
                     and not (until == "measure" and unit.is_dev_only)
                     and not (until == "measure"
                              and unit.manifest.get("staff_truth"))]
        if uncovered:
            expected_name = "skeleton" if until == "skeleton" else "measure"
            notes_detail.append(
                f"以下单元没有 expected/{expected_name}.json，本次按 purify smoke 跑：" +
                ", ".join(f"{unit.cls}/{unit.unit_id}" for unit in uncovered))
        if until == "measure":
            dev = [unit for unit in units if unit.is_dev_only]
            if dev:
                notes_detail.append(
                    "dev-only smoke（无 truth，不比较准确率、不算失败）：" +
                    ", ".join(f"{unit.cls}/{unit.unit_id}" for unit in dev))
    if until == "skeleton":
        notes_detail.append(
            "measure_count 比较 sum(multi_rest_count)（展开后小节数）；truth_scope=printed_range "
            "的单元（old_man_and_sea）只取前 truth_scope.display_cells 个检测格进硬门，"
            "整页其余内容只记录。")
        notes_detail.append(
            "假格候选 = 系统内 box 宽度 < 3×deg 的碎格；逐系统 diff 见 report.md。")
    if until == "measure":
        notes_detail.extend([
            ("tab_note_f1 匹配键 (cell,string,fret) 多重集：expected=truth 新弹响"
             "（tie_in=false），actual=检测 tied=false 块；string 1=最低音弦（TAB）。"),
            ("tab_column_order_ok 记录 expected 按 tick 分组的和弦（组内弦号排序）vs actual "
             "按 x_ratio 升序的列（组内弦号排序）完全一致的比例；tab_tie_notes 记录 actual "
             "tied 块 vs truth tie_in 数量。"),
            "节奏/时值/bar 自洽已从本模块删除（待新节奏设计）；expected/measure.json 不变。",
            "old_man_and_sea 只评测 truth_scope=印刷 1–38 的 17 个显示格；整页其余只记录。",
            ("V/hanabi 按 truth 硬门（gated）：2026-11-20 换真实 GP 后旧 6 格 page/truth 冲突"
             "已消失，69 格新弹响逐格 0 差异；V/yuai、V/stay_with_me 无 truth → dev-only smoke，"
             "不算失败。"),
            ("purify stitch_domain（manifest 显式值；未配置=不传 --stitch-domain，保持旧行为）："
             + ", ".join(f"{unit.cls}/{unit.unit_id}="
                         f"{manifest_stitch_domain(unit) or '—'}" for unit in units)),
        ])
    return notes_detail


def summary_text(summary: dict[str, int]) -> str:
    """一行汇总文本（formal 与 gate 分列用）。"""
    return (f"pass={summary.get('pass', 0)} pending={summary.get('pending', 0)} "
            f"fail={summary.get('fail', 0)} error={summary.get('error', 0)}")


def build_formal_notes(summary: dict[str, int], gate_summary: dict[str, int],
                       degraded_entries: list[dict[str, object]]) -> list[str]:
    """--formal 报告的 formal/gate 分列与降级单元说明（写入 notes_detail，md 备注节可见）。"""
    notes = [
        (f"formal 与 gate 分列：formal {summary_text(summary)}；"
         f"gate（降级前）{summary_text(gate_summary)}；"
         f"降级单元 {', '.join(str(entry.get('unit')) for entry in degraded_entries) or '无'}"),
    ]
    for entry in degraded_entries:
        notes.append(
            f"formal 降级 `{entry.get('unit')}`：gate_status={entry.get('gate_status')}；"
            f"degraded={entry.get('degraded')}；正式状态={entry.get('formal_status')}"
            + "（原失败项仍在 report 的 failures / 失败项节中可见）")
    return notes


def build_write_notes(results: list[dict[str, object]]) -> list[str]:
    """write 口径：lossy / strict / lossy_reasons 代码（C5 报告可见性）。"""
    notes: list[str] = []
    for result in results:
        write = result.get("write")
        if not isinstance(write, dict):
            continue
        reasons = [
            reason.get("code") if isinstance(reason, dict) else reason
            for reason in write.get("lossy_reasons") or []
        ]
        notes.append(
            f"write 口径 `{result.get('class')}/{result.get('id')}`："
            f"lossy={write.get('lossy')}；strict={write.get('strict')}；"
            f"lossy_reasons={reasons}")
    return notes
