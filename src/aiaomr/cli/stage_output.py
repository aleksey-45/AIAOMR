"""assemble / write / audit：把读数装配成 IR、写 `.gp5`、独立审计并落最终指标。"""

from __future__ import annotations

from datetime import datetime, timezone

from ..kernel.errors import ErrorCode
from ..kernel.ir import SCHEMA_VERSION, Audit, Build, Meta, Source
from ..measure.prompt_registry import version_for
from ..score.assemble.assemble import assemble
from ..writers.audit import audit, audit_passed
from ..writers.base import WriterError
from ..writers.registry import get_writer
from .budget import cost_ledger
from .context import RunContext
from .control import Blocked, block
from .delivery import from_context
from .helpers import write_json


def stage_assemble(ctx: RunContext) -> None:
    start = ctx.stage_begin("assemble")
    source = Source(**{"class": ctx.args.input_class}, kind="image", files=ctx.pages,
                     inputSha256=ctx.sha)
    # 模型名以 provider 的能力声明为准（caps 是唯一真相；配置里不再重复）。
    meta = Meta(
        provider=ctx.cfg.provider.name,
        model=ctx.provider.caps.model,
        promptVersion=version_for("system"),
        schemaVersion=SCHEMA_VERSION,
        generatedAt=datetime.now(timezone.utc),
    )
    ir = assemble(
        ctx.reads, ctx.skeleton, ctx.alarms,
        source=source, meta=meta, class_=ctx.args.input_class,
    )
    ctx.reporter.emit("assemble", "assemble.done", measures=len(ir.measures))
    ctx.stage_end("assemble", start, measures=len(ir.measures))
    ctx.ir = ir
    if ctx.args.until == "assemble":
        ctx.stopped = True


def stage_write(ctx: RunContext) -> None:
    start = ctx.stage_begin("write")
    writer = get_writer("gp5")
    gp5_path = ctx.out_dir / f"{ctx.song}.gp5"
    try:
        report = writer.write(ctx.ir, str(gp5_path))
    except WriterError as exc:
        raise Blocked(
            block(
                ctx.reporter, ctx.out_dir, "write", exc.code,
                f"{exc}: {'; '.join(exc.details[:5])}",
                delivery=from_context(ctx, delivered=False),
            )
        ) from exc
    ctx.reporter.emit("write", "build.written", path=str(gp5_path), bytes=report.bytes,
                      roundtrip=report.roundtrip)
    ctx.stage_end("write", start, bytes=report.bytes)
    ctx.gp5_path = gp5_path
    if ctx.args.until == "write":
        ctx.stopped = True


def stage_audit(ctx: RunContext) -> None:
    """审计结论分两档：默认「写出 + 标记 + 警告」，`--strict` 才按 E_AUDIT 阻断。"""
    start = ctx.stage_begin("audit")
    audit_result = audit(ctx.gp5_path)
    passed = audit_passed(audit_result)
    failed = bool(audit_result.get("available")) and not passed
    ctx.reporter.emit("audit", "audit.result", **audit_result)
    ir = ctx.ir.model_copy(update={
        "build": Build(
            gp5=str(ctx.gp5_path),
            roundtrip="OK",
            audit=Audit(
                pitchMismatch=int(audit_result.get("pitchMismatch", 0)),
                barErrors=int(audit_result.get("barErrors", 0)),
                failed=failed,
            ),
        )
    })
    # 无论是否阻断，产物与指标都必须先落盘（§7.1：阻断不丢弃产物）。
    ir.to_json(ctx.out_dir / "ir.json")
    ledger = cost_ledger(ctx.guard, len(ir.measures))
    write_json(ctx.out_dir / "metrics.json", {
        "stagesMs": ctx.stage_ms,
        "measures": len(ir.measures),
        "calls": sum(1 for result in ctx.results if result.errorCode is None),
        "alarms": len(ctx.alarms),
        "auditFailed": failed,
        "cny": ledger["cny"],
        "cnyPer8": ledger["cnyPer8"],
        "cnyActual": ledger["cnyActual"],
        "audit": {key: audit_result.get(key) for key in ("available", "pitchMismatch", "barErrors")},
    })
    ctx.ir = ir
    ctx.audit_available = bool(audit_result.get("available"))
    ctx.stage_end("audit", start)
    if not failed:
        return
    if ctx.args.strict:
        raise Blocked(
            block(
                ctx.reporter, ctx.out_dir, "audit", ErrorCode.E_AUDIT,
                f"审计未通过：{audit_result}",
                delivery=from_context(ctx, delivered=False, warnings=["E_AUDIT"]),
            )
        )
    ctx.audit_failed = True
    ctx.reporter.emit(
        "audit", "audit.failed", level="warn",
        pitchMismatch=int(audit_result.get("pitchMismatch", 0)),
        barErrors=int(audit_result.get("barErrors", 0)),
        message="文件已写出，但独立审计未通过；用 --strict 可改为阻断",
    )
