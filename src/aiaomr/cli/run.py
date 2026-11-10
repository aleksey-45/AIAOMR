"""`aiaomr run` 的编排：解析参数 → 按阶段调用 → 发事件 → 收尾（规格 §2.10、§7、§8、§10）。

这条命令把一张（或一叠）谱图跑到 `.gp5`：登记输入 → 定位 → 读骨架 → 读小节 → 验算 →
装配 → 写文件 → 独立审计。输出契约：stdout 只放事件（NDJSON），stderr 放日志；
`events.ndjson` 永远落盘，`run.finished` 全局恰好一次。退出码：0 成功、1 输入/阶段失败、
2 工具失败、3 超预算、130 被中断。
"""

from __future__ import annotations

import argparse
import sys
import time
from decimal import Decimal
from pathlib import Path

from ..kernel.config import ConfigError
from ..kernel.errors import ErrorCode
from ..providers.registry import DEFAULT_PROVIDER
from .budget import CostGuard, cost_ledger
from .context import RunContext
from .control import Blocked, load_config_for
from .delivery import from_context, undelivered
from .preprocess import stage_preprocess
from .reporter import Reporter
from .route import stage_route
from .stage_input import stage_class5_align, stage_class5_stitch
from .stage_locate import stage_input, stage_locate
from .stage_output import stage_assemble, stage_audit, stage_write
from .stage_read import stage_read
from .stage_skeleton import stage_skeleton
from .stage_verify import stage_verify

#: 命令行的阶段名；`--until` 只认这些。
STAGES = ["input", "preprocess", "locate", "route", "skeleton", "read", "verify", "assemble",
          "write", "audit"]


def _new_context(args) -> RunContext:
    """读配置、建事件落点、初始化一次运行的全部状态。"""
    song = args.song or Path(args.input).stem
    out_dir = Path(args.out) if args.out else Path("out") / song
    out_dir = out_dir.resolve()
    fmt = args.format
    if fmt == "auto":
        fmt = "human" if sys.stdout.isatty() else "ndjson"
    cfg = load_config_for(args)
    reporter = Reporter(out_dir, fmt)
    # 阻断路径的 run.finished 由 control.block() 发，它拿不到 cfg：把复检阈值挂在
    # Reporter 实例上供 block 读取。动态属性可避免改 Reporter 公共接口（见 delivery.py 兜底常量）。
    reporter.review_threshold = cfg.delivery.review_threshold
    budget = Decimal(cfg.budget.cny_per_8measures)
    return RunContext(
        args=args, cfg=cfg, song=song, out_dir=out_dir, reporter=reporter,
        budget=budget, started=time.monotonic(), guard=CostGuard(budget),
    )


def _run_stages(ctx: RunContext) -> None:
    """按序跑阶段；被 `--until` 截停时后续阶段不再执行。"""
    stage_input(ctx)
    # class-5 帧对齐/去重/拼页只在 `--class 5` 生效；其它 class no-op（见 stage_input.py）。
    stage_class5_align(ctx)
    # 多帧 class-5：装配好的系统带机械拼成一页，定位只吃这一页；单图 no-op。
    stage_class5_stitch(ctx)
    if not ctx.stopped:
        stage_preprocess(ctx)
    if ctx.args.until == "preprocess":
        ctx.stopped = True
    if not ctx.stopped:
        stage_locate(ctx)
    if not ctx.stopped:
        stage_route(ctx)
    if ctx.args.until == "route":
        ctx.stopped = True
    if not ctx.stopped:
        stage_skeleton(ctx)
    if ctx.args.until == "skeleton":
        ctx.stopped = True
    if not ctx.stopped:
        stage_read(ctx)
    if not ctx.stopped:
        stage_verify(ctx)
    if ctx.args.until == "verify":
        ctx.stopped = True
    if not ctx.stopped:
        stage_assemble(ctx)
    if not ctx.stopped:
        stage_write(ctx)
    if not ctx.stopped:
        stage_audit(ctx)


def _ledger(ctx: RunContext) -> dict:
    """本次运行的成本账本；`cnyPer8` 的分母取 IR 小节数（没装配时是 null）。"""
    measures = len(ctx.ir.measures) if ctx.ir is not None else 0
    return cost_ledger(ctx.guard, measures)


def _artifacts(ctx: RunContext) -> list[str]:
    """`run.finished` 的产物清单：只列实际落盘的公开产物（规范 §10.4）。"""
    candidates = [ctx.out_dir / "ir.json", ctx.out_dir / "metrics.json",
                  ctx.out_dir / "events.ndjson"]
    if ctx.gp5_path is not None:
        candidates.append(ctx.gp5_path)
    return [str(path) for path in candidates if path.exists()]


def _summary_data(ctx: RunContext, ledger: dict) -> dict:
    """`metrics.summary` 事件的 data（spec §10.4）：规模 + 成本账本 + 时长 + 报警数。"""
    pageset = getattr(ctx, "pageset", None)
    ir = getattr(ctx, "ir", None)
    results = getattr(ctx, "results", []) or []
    return {
        "systems": sum(len(page.systems) for page in pageset.pages) if pageset else 0,
        "measures": len(ir.measures) if ir is not None else 0,
        "calls": sum(1 for result in results if result.errorCode is None),
        "emptyReturns": sum(
            1 for result in results if result.errorCode is ErrorCode.E_VLM_EMPTY),
        "alarms": len(getattr(ctx, "alarms", []) or []),
        "seconds": round(time.monotonic() - ctx.started, 1),
        **ledger,
    }


def run_command(args) -> int:
    """执行 `run` 子命令；返回进程退出码。"""
    try:
        ctx = _new_context(args)
    except ConfigError as exc:
        print(f"配置错误：{exc}", file=sys.stderr)
        return 2
    reporter = ctx.reporter
    # 阻断路径的成本账本由 control.block() 发（它拿不到 ctx）：把 guard 与"当前小节数"
    # 取数器挂到 Reporter 上（动态属性，不改公共接口；见 control.block 的延迟导入）。
    reporter.guard = ctx.guard
    reporter.cost_measures = lambda: len(ctx.ir.measures) if ctx.ir is not None else 0
    # 阻断路径的 run.finished 由 control.block() 发，它拿不到 ctx 的开始时刻：同样挂在
    # Reporter 上（动态属性，避免改 Reporter 公共接口）。
    reporter.started = ctx.started
    try:
        reporter.emit(
            "run", "run.started", input=args.input, class_=args.input_class, song=ctx.song,
            provider=ctx.cfg.provider.name, outDir=str(ctx.out_dir),
        )
        try:
            _run_stages(ctx)
        except Blocked as blocked:
            return blocked.exit_code
        warnings = ["E_AUDIT"] if ctx.audit_failed else []
        # spec §7：delivered 只看 status=ok 且 .gp5 已写出；--until 提前停下算未交付。
        delivered = (
            not ctx.stopped and ctx.gp5_path is not None and ctx.gp5_path.exists()
        )
        status = "stopped" if ctx.stopped else "ok"
        cost = {}
        if status == "ok":
            ledger = _ledger(ctx)
            reporter.emit("run", "metrics.summary", **_summary_data(ctx, ledger))
            cost = ledger
        gp5 = str(ctx.gp5_path) if ctx.gp5_path is not None and ctx.gp5_path.exists() else None
        reporter.emit(
            "run", "run.finished",
            level="warn" if warnings else "info",
            status=status, exitCode=0,
            gp5=gp5,
            seconds=round(time.monotonic() - ctx.started, 1),
            artifacts=_artifacts(ctx),
            warnings=warnings,
            delivery=from_context(ctx, delivered=delivered, warnings=warnings),
            **cost,
            durationMs=int((time.monotonic() - ctx.started) * 1000), outDir=str(ctx.out_dir),
        )
        return 0
    except KeyboardInterrupt:
        (ctx.out_dir / "run.log").write_text("interrupted by user\n", encoding="utf-8")
        reporter.emit(
            "run", "run.finished", level="warn", status="aborted", exitCode=130,
            gp5=None,
            seconds=round(time.monotonic() - ctx.started, 1),
            artifacts=_artifacts(ctx),
            delivery=undelivered(),
            **_ledger(ctx),
            durationMs=int((time.monotonic() - ctx.started) * 1000),
        )
        return 130
    finally:
        reporter.close()


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="aiaomr", description="贝斯谱图片 → gp5")
    sub = parser.add_subparsers(dest="command", required=True)
    run = sub.add_parser("run", help="跑完整流程")
    run.add_argument("--input", required=True, help="图片或图片目录")
    run.add_argument("--class", dest="input_class", type=int, default=3, choices=(1, 3, 5, 6))
    run.add_argument("--song", default=None, help="曲名（默认取文件名）")
    run.add_argument("--out", default=None, help="输出目录（默认 out/<song>）")
    run.add_argument("--provider", default=DEFAULT_PROVIDER)
    run.add_argument("--api-key", default=None, help="仅测试用；正常从环境变量读（见 provider README）")
    run.add_argument("--format", default="auto", choices=("auto", "human", "ndjson"))
    run.add_argument("--until", default="audit", choices=STAGES)
    run.add_argument("--strict", action="store_true",
                     help="审计未通过时按 E_AUDIT 阻断（默认写出并记报警，退出码 0）")
    run.add_argument("--resume", action="store_true", help="复用已有中间产物，已付钱的调用不重复付")
    run.add_argument("--force", nargs="*", default=[], help="强制重跑某几个阶段")
    run.add_argument("-v", "--verbose", action="count", default=0)
    run.add_argument("--quiet", action="store_true")
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    if args.command == "run":
        return run_command(args)
    parser.error(f"未知命令：{args.command}")
    return 2
