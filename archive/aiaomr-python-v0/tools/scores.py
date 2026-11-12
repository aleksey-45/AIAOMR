"""乐谱文件/测试样例操作统一入口（dev-only，stdlib-only）。

包装现有 tools/ 脚本，免去记路径与参数；仓库根按本文件位置自动定位，Windows 兼容。
外部命令继承 stdio（不用管道 capture，避免沙箱/Windows 管道问题），退出码原样透传。

用法：
    .venv/Scripts/python.exe tools/scores.py --list
    .venv/Scripts/python.exe tools/scores.py [--dry-run] dump <a.gp|a.gp5> [-o out.json]
    .venv/Scripts/python.exe tools/scores.py [--dry-run] audit <a.gp5> [-- 其他参数]
    .venv/Scripts/python.exe tools/scores.py [--dry-run] truth <truth.json> --out <a.gp5> --song <名>
    .venv/Scripts/python.exe tools/scores.py [--dry-run] gallery {build,check,gp5,verify}
    .venv/Scripts/python.exe tools/scores.py [--dry-run] degrade [其他参数]
    .venv/Scripts/python.exe tools/scores.py [--dry-run] glyphs
    .venv/Scripts/python.exe tools/scores.py [--dry-run] check [root]

`--dry-run` 只打印将要执行的命令行；`--list` 列出子命令（两者都不需要 Node.js）。
`gallery build/gp5`、`truth`、`glyphs` 会写 tracked fixture/资产，重生成前先用
`--dry-run` 预览命令并取得 Lead 批准。
"""

from __future__ import annotations

import shutil
import subprocess
import sys
from collections.abc import Callable
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

USAGE = "用法：python tools/scores.py [--dry-run] [--list] <子命令> [参数...]"
NODE_MISSING = (
    "错误：找不到 node；{script} 需要 Node.js 与 alphaTab，"
    "请安装 Node.js 并确保它在 PATH 里。"
)
DESCRIPTIONS: dict[str, str] = {
    "dump": "把 .gp/.gp5 导成真值 JSON（tools/dump.mjs，需 Node.js + alphaTab）",
    "audit": "用 alphaTab 独立审计 .gp5（tools/audit.mjs，需 Node.js + alphaTab）",
    "truth": "真值 JSON 写成 .gp5 副本（tools/truth_to_gp5.py）",
    "gallery": "五线谱画廊语料：build/check（node）、gp5/verify（python）",
    "degrade": "合成退化语料（tools/make_degraded_corpus.py）",
    "glyphs": "重建字形资产（tools/build_glyph_assets.py）",
    "check": "静态核对测试样例（tools/samples.py）",
}
#: gallery 模式 → (运行时, 脚本, 固定参数)。
GALLERY: dict[str, tuple[str, str, tuple[str, ...]]] = {
    "build": ("node", "tools/corpus/make_staff_gallery.mjs", ()),
    "check": ("node", "tools/corpus/make_staff_gallery.mjs", ("--check",)),
    "gp5": ("python", "tools/corpus/make_staff_gallery_gp5.py", ()),
    "verify": ("python", "tools/corpus/check_gallery_gpif.py", ()),
}


def _usage_error(message: str) -> int:
    print(f"错误：{message}", file=sys.stderr)
    print(USAGE, file=sys.stderr)
    return 2


def _display_argv(kind: str, script: str, args: list[str]) -> list[str]:
    runner = "node" if kind == "node" else sys.executable
    return [runner, script, *args]


def _execute(
    kind: str, script: str, args: list[str], *, out_path: str | None = None, dry_run: bool = False
) -> int:
    """跑一个包装脚本；`dry_run` 只打印命令行，`out_path` 把 stdout 重定向到文件。"""
    if dry_run:
        line = subprocess.list2cmdline(_display_argv(kind, script, args))
        print(f"{line} > {out_path}" if out_path else line)
        return 0
    if kind == "node":
        node = shutil.which("node")
        if node is None:
            print(NODE_MISSING.format(script=script), file=sys.stderr)
            return 2
        argv = [node, str(ROOT / script), *args]
    else:
        argv = [sys.executable, str(ROOT / script), *args]
    if out_path is None:
        return subprocess.run(argv, check=False).returncode
    try:
        with open(out_path, "w", encoding="utf-8") as handle:
            return subprocess.run(argv, check=False, stdout=handle).returncode
    except OSError as exc:
        print(f"错误：无法写入 {out_path}（{exc}）", file=sys.stderr)
        return 1


def _cmd_dump(args: list[str], dry_run: bool) -> int:
    target = ""
    out_path = ""
    index = 0
    while index < len(args):
        item = args[index]
        if item in ("-o", "--out"):
            if index + 1 >= len(args):
                return _usage_error("dump：-o 需要跟一个输出文件路径")
            out_path = args[index + 1]
            index += 2
        elif not target and not item.startswith("-"):
            target = item
            index += 1
        else:
            return _usage_error(f"dump：不认识的参数 {item}")
    if not target:
        return _usage_error("dump：缺少输入文件（.gp 或 .gp5）")
    return _execute(
        "node", "tools/dump.mjs", [target], out_path=out_path or None, dry_run=dry_run
    )


def _cmd_audit(args: list[str], dry_run: bool) -> int:
    if not args:
        return _usage_error("audit：缺少输入文件（.gp5）")
    extras = args[1:]
    if extras[:1] == ["--"]:
        extras = extras[1:]
    return _execute("node", "tools/audit.mjs", [args[0], *extras], dry_run=dry_run)


def _cmd_truth(args: list[str], dry_run: bool) -> int:
    truth = ""
    out_path = ""
    song = ""
    index = 0
    while index < len(args):
        item = args[index]
        if item in ("--out", "--song", "--truth") and index + 1 < len(args):
            value = args[index + 1]
            if item == "--out":
                out_path = value
            elif item == "--song":
                song = value
            else:
                truth = value
            index += 2
        elif not truth and not item.startswith("-"):
            truth = item
            index += 1
        else:
            return _usage_error(f"truth：不认识的参数 {item}")
    if not truth or not out_path or not song:
        return _usage_error("truth：需要 truth 文件、--out 与 --song")
    return _execute(
        "python", "tools/truth_to_gp5.py",
        ["--truth", truth, "--out", out_path, "--song", song], dry_run=dry_run,
    )


def _cmd_gallery(args: list[str], dry_run: bool) -> int:
    if not args or args[0] not in GALLERY:
        return _usage_error("gallery：模式必须是 build / check / gp5 / verify 之一")
    kind, script, fixed = GALLERY[args[0]]
    return _execute(kind, script, [*fixed, *args[1:]], dry_run=dry_run)


def _cmd_degrade(args: list[str], dry_run: bool) -> int:
    return _execute("python", "tools/make_degraded_corpus.py", args, dry_run=dry_run)


def _cmd_glyphs(args: list[str], dry_run: bool) -> int:
    return _execute("python", "tools/build_glyph_assets.py", args, dry_run=dry_run)


def _cmd_check(args: list[str], dry_run: bool) -> int:
    return _execute("python", "tools/samples.py", args, dry_run=dry_run)


COMMANDS: dict[str, Callable[[list[str], bool], int]] = {
    "dump": _cmd_dump,
    "audit": _cmd_audit,
    "truth": _cmd_truth,
    "gallery": _cmd_gallery,
    "degrade": _cmd_degrade,
    "glyphs": _cmd_glyphs,
    "check": _cmd_check,
}


def _print_list() -> None:
    print("子命令：")
    for name, summary in DESCRIPTIONS.items():
        print(f"  {name:<8} {summary}")


def main(argv: list[str] | None = None) -> int:
    raw = list(sys.argv[1:] if argv is None else argv)
    dry_run = "--dry-run" in raw
    if dry_run:
        raw = [item for item in raw if item != "--dry-run"]
    if not raw:
        print(USAGE, file=sys.stderr)
        return 2
    if raw[0] in ("-h", "--help"):
        print(USAGE)
        _print_list()
        return 0
    if raw[0] == "--list":
        _print_list()
        return 0
    command, rest = raw[0], raw[1:]
    handler = COMMANDS.get(command)
    if handler is None:
        print(f"错误：未知子命令 {command}", file=sys.stderr)
        print(USAGE, file=sys.stderr)
        return 2
    return handler(rest, dry_run)


if __name__ == "__main__":
    sys.exit(main())
