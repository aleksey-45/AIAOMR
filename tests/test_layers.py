"""分层依赖检查：用 ast 扫描 src/aiaomr 下所有 Python 文件的 import 语句。

依据：规格 §2.0 的 LAY-01..LAY-06 与 §1.4（`tomli` 只用来读 TOML）。
规则不是写死的文件清单：扫描的是目录树，将来新增的文件自动纳入检查。
"""

import ast
import sys
from pathlib import Path

PKG = "aiaomr"
SRC_ROOT = Path(__file__).resolve().parents[1] / "src" / PKG

# LAY-02..LAY-06：每一层禁止 import 的层。kernel 单独按 LAY-01 检查。
# LAY-04 额外禁止 score/ import providers/：模型访问只允许在 L2（模型调用收口到 measure/）。
LAYER_FORBIDDEN = {
    "providers": {"measure", "score", "writers", "eval", "cli"},
    "measure": {"score", "writers", "eval", "cli"},
    "score": {"writers", "providers", "eval", "cli"},
    "writers": {"score", "measure", "providers", "eval", "cli"},
}
LAYER_RULE_ID = {
    "providers": "LAY-02",
    "measure": "LAY-03",
    "score": "LAY-04",
    "writers": "LAY-05",
}

# LAY-01：kernel 只许标准库与 pydantic。`tomli` 是规格 §2.0 LAY-01 与 §1.4
# 明写的例外：Python 3.10 上用它在 kernel/config.py 里读 TOML，3.11 起走标准库。
# `tomllib` 在 3.11 起才是标准库，这里按"标准库的一部分"处理。
KERNEL_ALLOWED_EXTERNAL = {"pydantic", "tomli", "tomllib"}

# LAY-03/LAY-04：只有 providers/ 允许直接发 HTTP。
HTTP_CLIENTS = ("requests", "urllib3", "httpx", "aiohttp", "http.client", "urllib.request")

# LAY-07：厂商字面量（模型名 / endpoint / prompt 覆盖标记）只允许出现在 providers/ 与
# configs/providers/。这里只扫源码树；`deepseek` 这个词本身也算（规格 §2.0 LAY-07 的举例），
# 凭据环境变量名由 provider 自己读，CLI 帮助里不许出现。
VENDOR_LITERALS = ("deepseek", "8192", "api.deepseek")



def _module_name(path: Path, root: Path) -> str:
    parts = list(path.relative_to(root.parent).with_suffix("").parts)
    if parts[-1] == "__init__":
        parts.pop()
    return ".".join(parts)


def _import_targets(path: Path, root: Path):
    """返回 (被 import 的绝对模块名, 行号)，相对 import 也解析成绝对名。"""
    module = _module_name(path, root)
    package = module if path.name == "__init__.py" else module.rsplit(".", 1)[0]
    tree = ast.parse(path.read_text(encoding="utf-8"), filename=str(path))
    targets = []
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for alias in node.names:
                targets.append((alias.name, node.lineno))
        elif isinstance(node, ast.ImportFrom):
            if node.level:
                base_parts = package.split(".")
                keep = len(base_parts) - (node.level - 1)
                base = ".".join(base_parts[:keep])
                target = f"{base}.{node.module}" if node.module else base
            else:
                target = node.module or ""
            targets.append((target, node.lineno))
            for alias in node.names:
                if alias.name != "*":
                    # `from aiaomr.score import writers` 这种要能看见 writers。
                    targets.append((f"{target}.{alias.name}", node.lineno))
    return targets


def _is_http_client(target: str) -> bool:
    return any(
        target == client or target.startswith(client + ".") for client in HTTP_CLIENTS
    )


def violations(root: Path = SRC_ROOT):
    """扫一遍源码树，返回所有违反 LAY 规则的说明。合法时返回空列表。"""
    problems = []
    for path in sorted(root.rglob("*.py")):
        rel = path.relative_to(root.parent).as_posix()
        module = _module_name(path, root)
        parts = module.split(".")
        layer = parts[1] if len(parts) > 1 else ""
        for target, lineno in _import_targets(path, root):
            top = target.split(".")[0]
            if layer == "kernel":
                allowed = (
                    top in sys.stdlib_module_names
                    or top in KERNEL_ALLOWED_EXTERNAL
                    or target == PKG
                    or target.startswith(PKG + ".kernel")
                )
                if not allowed:
                    problems.append(
                        f"{rel}:{lineno}: LAY-01 kernel/ 只允许标准库与 pydantic，"
                        f"这里 import 了 {target}"
                    )
                continue
            if target == PKG or target.startswith(PKG + "."):
                target_layer = target.split(".")[1]
                is_entrypoint = rel.endswith("aiaomr/__main__.py")
                same_package = target_layer == layer
                if target_layer in ("eval", "cli") and not is_entrypoint and not same_package:
                    # LAY-06：任何层都不许回头依赖编排与评测；`__main__` 是入口本身，例外。
                    # 包内模块互相 import（如 cli/ 自己的子模块）不是跨层依赖，也不算违规。
                    problems.append(
                        f"{rel}:{lineno}: LAY-06 {layer}/ 禁止 import "
                        f"{target_layer}/（{target}）"
                    )
                elif target_layer in LAYER_FORBIDDEN.get(layer, set()):
                    rule = LAYER_RULE_ID[layer]
                    problems.append(
                        f"{rel}:{lineno}: {rule} {layer}/ 禁止 import "
                        f"{target_layer}/（{target}）"
                    )
            if layer != "providers" and _is_http_client(target):
                problems.append(
                    f"{rel}:{lineno}: LAY-03/LAY-04 只有 providers/ 允许 import "
                    f"HTTP 客户端，这里 import 了 {target}"
                )
    return problems


def _write_source(root: Path, rel: str, source: str) -> None:
    path = root / rel
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(source, encoding="utf-8")


def _violations_of(tmp_path: Path, rel: str, source: str):
    src = tmp_path / "src"
    _write_source(src, rel, source)
    return violations(src / PKG)


def test_source_tree_respects_layer_rules():
    assert violations() == []


def test_providers_may_not_import_measure(tmp_path):
    problems = _violations_of(
        tmp_path, "aiaomr/providers/x.py", "from aiaomr.measure import read\n"
    )
    assert any("LAY-02" in problem for problem in problems)


def test_providers_may_import_http_clients(tmp_path):
    problems = _violations_of(
        tmp_path,
        "aiaomr/providers/deepseek_flash/client.py",
        "import requests\nimport urllib3\n",
    )
    assert problems == []


def test_measure_may_not_import_score_or_writers(tmp_path):
    problems = _violations_of(
        tmp_path, "aiaomr/measure/read.py", "from aiaomr.score import assemble\n"
    )
    assert any("LAY-03" in problem for problem in problems)
    problems = _violations_of(
        tmp_path, "aiaomr/measure/read.py", "import aiaomr.writers.gp5.writer\n"
    )
    assert any("LAY-03" in problem for problem in problems)


def test_measure_may_not_import_requests(tmp_path):
    problems = _violations_of(tmp_path, "aiaomr/measure/read.py", "import requests\n")
    assert any("HTTP 客户端" in problem for problem in problems)


def test_measure_may_import_providers(tmp_path):
    problems = _violations_of(
        tmp_path, "aiaomr/measure/read.py", "from aiaomr.providers import base\n"
    )
    assert problems == []


def test_score_may_not_import_writers(tmp_path):
    problems = _violations_of(
        tmp_path,
        "aiaomr/score/assemble/assemble.py",
        "from ...writers.gp5 import writer\n",
    )
    assert any("LAY-04" in problem for problem in problems)


def test_score_may_not_import_providers(tmp_path):
    """LAY-04：模型访问只允许在 L2；score/ 不得直接 import providers/。"""
    problems = _violations_of(
        tmp_path,
        "aiaomr/score/skeleton/read.py",
        "from ...providers import base\n",
    )
    assert any("LAY-04" in problem for problem in problems)


def test_writers_may_not_import_score(tmp_path):
    problems = _violations_of(
        tmp_path, "aiaomr/writers/gp5/writer.py", "from aiaomr.score import assemble\n"
    )
    assert any("LAY-05" in problem for problem in problems)


def test_kernel_only_imports_stdlib_pydantic_and_tomli(tmp_path):
    problems = _violations_of(
        tmp_path,
        "aiaomr/kernel/config.py",
        "import json\nimport tomli\nfrom pydantic import BaseModel\n",
    )
    assert problems == []
    problems = _violations_of(tmp_path, "aiaomr/kernel/ir.py", "import numpy\nimport requests\n")
    assert len([problem for problem in problems if "LAY-01" in problem]) == 2


def test_layers_may_not_import_eval_or_cli(tmp_path):
    problems = _violations_of(
        tmp_path, "aiaomr/score/assemble/assemble.py", "import aiaomr.eval.score\n"
    )
    assert any("LAY-06" in problem for problem in problems)
    problems = _violations_of(tmp_path, "aiaomr/kernel/ir.py", "from aiaomr.cli import run\n")
    assert any("LAY-01" in problem for problem in problems)


def test_entrypoint_package_may_import_its_own_modules(tmp_path):
    """`cli/` 拆成包之后，包内模块互相 import 不算 LAY-06 的跨层依赖。"""
    src = tmp_path / "src"
    _write_source(src, "aiaomr/cli/run.py", "from .context import RunContext\n")
    _write_source(src, "aiaomr/cli/__init__.py", "from .run import main\n")
    _write_source(src, "aiaomr/cli/context.py", "VALUE = 1\n")
    assert violations(src / PKG) == []
    # 其它层 import cli 仍然算违规。
    _write_source(src, "aiaomr/score/x.py", "from aiaomr.cli import run\n")
    problems = violations(src / PKG)
    assert any("LAY-06" in problem for problem in problems)


def _vendor_literal_problems(root: Path) -> list[str]:
    """LAY-07：providers/ 以外的源码里不许出现厂商字面量。"""
    problems: list[str] = []
    for path in sorted(root.rglob("*.py")):
        rel = path.relative_to(root.parent).as_posix()
        if rel.startswith("aiaomr/providers/"):
            continue
        text = path.read_text(encoding="utf-8").lower()
        for literal in VENDOR_LITERALS:
            if literal in text:
                problems.append(f"{rel}: 出现厂商字面量 {literal}（LAY-07 只允许 providers/）")
    return problems


def test_vendor_literals_only_in_providers():
    assert _vendor_literal_problems(SRC_ROOT) == []


def test_vendor_literal_outside_providers_is_reported(tmp_path):
    src = tmp_path / "src"
    _write_source(src, "aiaomr/cli/run.py", 'DEFAULT = "deepseek_flash"\n')
    assert any("LAY-07" in problem for problem in _vendor_literal_problems(src / PKG))
