"""测试样例静态核对：JSON 可解析、manifest 引用的文件存在、.gp5 有 GP 魔数、无密钥字样。

只读文件，不依赖 node/out；`check_samples(root)` 是纯函数，供 `tools/scores.py check`
与 pytest 直接调用。

用法：
    .venv/Scripts/python.exe tools/samples.py [root]
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
#: 参与核对的样例树（相对仓库根；不存在的树跳过）。
SAMPLE_DIRS = ("tests/fixtures", "corpus/truth", "fixtures")
#: JSON 里表示文件路径的键（值是相对 manifest 所在目录或仓库根的路径）。
PATH_KEYS = ("file", "image", "patch")
#: GP3/4/5 文件头魔数；真文件魔数前有一字节版本号，所以按前 64 字节的子串匹配。
GP_MAGIC = b"FICHIER GUITAR PRO"
SECRET = b"DEEPSEEK_API_KEY"


def _rel(path: Path, root: Path) -> str:
    try:
        return path.relative_to(root).as_posix()
    except ValueError:
        return path.as_posix()


def _sample_files(root: Path, name: str):
    """遍历一棵样例树，跳过不存在的树与 __pycache__。"""
    base = root / name
    if not base.is_dir():
        return
    for path in sorted(base.rglob("*")):
        if path.is_file() and "__pycache__" not in path.relative_to(base).parts:
            yield path


def _path_values(node):
    """递归收集 JSON 里 PATH_KEYS 对应的字符串路径；`source` 是来源元数据，不算样例文件。"""
    if isinstance(node, dict):
        for key, value in node.items():
            if key == "source":
                continue
            if key in PATH_KEYS and isinstance(value, str):
                yield value
            else:
                yield from _path_values(value)
    elif isinstance(node, list):
        for item in node:
            yield from _path_values(item)


def _resolve(manifest: Path, root: Path, value: str) -> Path | None:
    """manifest 里的相对路径可能相对自身目录、上一级（staff/manifest.json）或仓库根。"""
    for candidate in (manifest.parent / value, manifest.parent.parent / value, root / value):
        if candidate.exists():
            return candidate
    return None


def _check_json(path: Path, root: Path, problems: list[str]) -> None:
    try:
        payload = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
        problems.append(f"JSON 解析失败: {_rel(path, root)}（{exc}）")
        return
    if path.name != "manifest.json":
        return
    for value in _path_values(payload):
        if _resolve(path, root, value) is None:
            problems.append(f"manifest 引用的文件不存在: {_rel(path, root)} -> {value}")


def _check_gp5(path: Path, root: Path, problems: list[str]) -> None:
    try:
        head = path.read_bytes()[:64]
    except OSError as exc:
        problems.append(f"读取失败: {_rel(path, root)}（{exc}）")
        return
    if GP_MAGIC not in head:
        problems.append(f".gp5 缺少 GP 魔数: {_rel(path, root)}")


def _check_secret(path: Path, root: Path, problems: list[str]) -> None:
    try:
        data = path.read_bytes()
    except OSError as exc:
        problems.append(f"读取失败: {_rel(path, root)}（{exc}）")
        return
    if SECRET in data:
        problems.append(f"样例里出现密钥字样 DEEPSEEK_API_KEY: {_rel(path, root)}")


def check_samples(root) -> list[str]:
    """静态核对样例树，返回问题列表（空列表 = 通过）。"""
    base = Path(root)
    problems: list[str] = []
    for name in SAMPLE_DIRS:
        for path in _sample_files(base, name):
            suffix = path.suffix.lower()
            if suffix == ".json":
                _check_json(path, base, problems)
            elif suffix == ".gp5":
                _check_gp5(path, base, problems)
            _check_secret(path, base, problems)
    return problems


def main(argv: list[str] | None = None) -> int:
    arguments = list(sys.argv[1:] if argv is None else argv)
    root = Path(arguments[0]) if arguments else ROOT
    problems = check_samples(root)
    if not problems:
        print(f"样例核对通过：0 个问题（{root}）")
        return 0
    for problem in problems:
        print(problem)
    print(f"样例核对失败：{len(problems)} 个问题")
    return 1


if __name__ == "__main__":
    sys.exit(main())
