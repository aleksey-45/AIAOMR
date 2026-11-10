"""配置、provider 构造与阻断出口：所有阶段共用的控制流小工具。"""

from __future__ import annotations

from datetime import datetime, timezone
from pathlib import Path
import time

from ..kernel.config import Config, load_config
from ..kernel.errors import ERROR_EXIT_CODE, ErrorCode
from ..providers.registry import DEFAULT_PROVIDER, get_provider
from .delivery import undelivered
from .reporter import Reporter


class Blocked(Exception):
    """阶段里触发阻断时抛出，`run_command` 统一转成退出码（§7.1）。

    阻断事件（`block` + `run.finished`）由 `block()` 先发完再抛，所以这里只带退出码。
    """

    def __init__(self, exit_code: int) -> None:
        super().__init__(f"blocked with exit code {exit_code}")
        self.exit_code = exit_code


def load_config_for(args) -> Config:
    """`--provider stub` 用默认 provider 的配置（离线回放只是换了调用端）。"""
    name = DEFAULT_PROVIDER if args.provider == "stub" else args.provider
    return load_config(name)


def make_provider(args, out_dir: Path):
    """按 provider 名建调用端：stub 读 `calls/` 回放，真实 provider 写 `calls/`。"""
    replay = out_dir / "calls"
    return get_provider(
        args.provider,
        api_key=args.api_key,
        offline_dir=replay if args.provider == "stub" else None,
        record_dir=None if args.provider == "stub" else replay,
    )


def block(
    reporter: Reporter,
    out_dir: Path,
    stage: str,
    code: ErrorCode,
    message: str,
    delivery: dict | None = None,
) -> int:
    """阻断：留下阻断信息、run.log、events、产物，返回退出码（§7.1）。

    `delivery` 是阻断前的交付摘要；不传时按"未交付、置信度 0"保守记（§7 交付策略）。
    """
    # 退出码只有一个来源：kernel/errors.py 的 ERROR_EXIT_CODE（系统级错误不登记，按 2 兜底）。
    exit_code = ERROR_EXIT_CODE.get(code, 2)
    (out_dir / "run.log").write_text(
        f"{datetime.now(timezone.utc).isoformat()} BLOCKED at {stage}: {code.value} {message}\n",
        encoding="utf-8",
    )
    # 成本账本：run.py 在 ctx 建好后把 guard 与小节数取数器挂到 Reporter 上（动态属性，
    # 不改 Reporter 公共接口）；没挂时按"零花费、无小节"上报。延迟导入避免 budget↔control 循环。
    from .budget import cost_ledger

    measure_of = getattr(reporter, "cost_measures", None)
    measures = int(measure_of()) if callable(measure_of) else 0
    ledger = cost_ledger(getattr(reporter, "guard", None), measures)
    artifacts = [str(path) for path in (
        out_dir / "ir.json", out_dir / "metrics.json", out_dir / "events.ndjson")
        if path.exists()]
    started = getattr(reporter, "started", None)
    elapsed = {} if started is None else {"seconds": round(time.monotonic() - started, 1)}
    reporter.emit(
        stage,
        "block",
        level="error",
        code=code.value,
        message=message,
        artifacts=artifacts,
        resumable=True,
    )
    reporter.emit(
        "run",
        "run.finished",
        level="error",
        status="failed",
        stage=stage,
        exitCode=exit_code,
        code=code.value,
        message=message,
        gp5=None,
        artifacts=artifacts,
        block={"stage": stage, "error": code.value, "reason": message,
               "location": str(out_dir), "suggestions": []},
        delivery=(
            delivery
            if delivery is not None
            else undelivered(review_threshold=getattr(reporter, "review_threshold", None))
        ),
        spentCny=ledger["cny"],
        spentCnyPer8=ledger["cnyPer8"],
        spentCnyActual=ledger["cnyActual"],
        outDir=str(out_dir),
        **elapsed,
    )
    return exit_code


def budget_block(reporter: Reporter, out_dir: Path, message: str, stage: str = "read") -> int:
    return block(reporter, out_dir, stage, ErrorCode.E_BUDGET_EXCEEDED, message)
