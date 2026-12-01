#!/usr/bin/env python3
"""检查 configs/*.toml 默认值、api.hpp 字段默认值、docs/spec 默认值三方一致（只读）。

只读工具：不改 configs/src/spec，不构建，不跑流水线，不访问网络。

三方来源（每层）：
1. configs/*.toml：优先 tomllib（Python 3.11+）；3.10 回退 tomli；两者都没有时用本文件的
   极简 fallback（只支持本仓库现有的“表头 + 标量键值”子集，遇到数组/内联表/多行值会报限制）。
2. include/aiaomr/<layer>/api.hpp：正则 + 花括号配平解析 struct 字段 `type name{value};`
   （含嵌套 struct，如 SkeletonThresholds::Printed）。
3. docs/spec/*.md：
   - 带“默认/默认值/缺省”列的 markdown 表格（第一列键/字段 → 默认列），这是任务要求的
     “spec 默认值表”；两种注册方式：
     * spec_tables：表格紧邻上文的非空行须含上下文 token（适合单张参数表）；
     * spec_sections：表格所在章节（最近的 `##` 级标题及期间子标题）含上下文 token 即可，
       适合一章内按子段拆成多张表的逐键默认值表（skeleton/measure）；
   - 注册的 ```cpp 代码块里 Options struct 的 `= value` / `{value}` 默认值（spec 的另一种
     默认值表形态，可补 recognition/skeleton 的 options 键）。
   TOML 键→API 字段的映射不手写：从 src/<layer>[/...]/config.cpp 的
   `json_value<T>(..., "key", 目标字段)` / `Reader.get<T>("key", 目标字段)` 调用提取，
   避免引入第四份真相（手写映射表本身就是新的漂移源）。

输出（stdout）：
  ok <config> <key>=<value>
  MISMATCH <config>:<key>: api=... toml=... spec=...
  skip <config> <key>=<value> (原因)
  summary <config>: checked=N ok=N drift=N skip=N spec_covered=N/N
  summary total: configs=N checked=N ok=N drift=N skip=N spec_covered=N/N
退出码：0 三方一致；1 有漂移/孤儿键；2 工具环境或解析错误（无法完成审计）。

已知局限（报告里需一并说明）：
- 只覆盖标量默认值（bool/int/double/float/string/enum）；数组、optional、运行期字段不检查。
- 只有 config.cpp 里确实读取的键才能定位到 API 字段；配置里有、config.cpp 没读的键会被
  报为漂移（孤儿键，值实际未生效）。
- spec 表格只认表头含“默认”的列；没有默认值表的 spec 只能做 api↔toml 两方检查，
  spec_covered 反映覆盖率。spec_sections 是章节级匹配：同一 `##` 章节里的多张“默认”表
  共用上下文 token，便于逐键默认值表按 TOML 子段分组（键名重复时全部来源都参与比较）。
- spec 代码块解析只认注册的 Options struct，且假定代码块与实现同步；spec 内部若两处默认值
  互相矛盾也会报 MISMATCH（spec 列会列出不同来源）。
- 数值用 float 值比较（7 == 7.0），不检查 C++/TOML 类型严格性。
"""

from __future__ import annotations

import argparse
import sys

from check_config_defaults_lib import ROOT
from check_config_defaults_lib.compare import Stats, audit_config
from check_config_defaults_lib.registry import CONFIGS
from check_config_defaults_lib.toml_reader import SimpleTomlError


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(
        description="检查 configs/*.toml 默认值 = api.hpp 字段默认值 = docs/spec 默认值（只读）"
    )
    parser.add_argument("--quiet", action="store_true", help="只打印 drift/skip 与汇总")
    args = parser.parse_args(argv)

    # configs/*.toml 动态发现：未注册的新 config 必须报错，否则三方检查会静默漏检。
    discovered = sorted(path.name for path in (ROOT / "configs").glob("*.toml"))
    registered = {check.name for check in CONFIGS}
    missing = [name for name in discovered if name not in registered]
    if missing:
        print(
            "ERROR: configs 下存在未注册的 config（请在 tools/check_config_defaults.py 的 "
            f"CONFIGS 中注册映射来源）: {missing}",
            file=sys.stderr,
        )
        return 2

    total = Stats()
    failed = False
    for check in CONFIGS:
        if not (ROOT / "configs" / check.name).is_file():
            print(f"note: configs/{check.name} 不存在，跳过", file=sys.stderr)
            continue
        stats, drift_lines = audit_config(check, args.quiet)
        total.checked += stats.checked
        total.ok += stats.ok
        total.drift += stats.drift
        total.skipped += stats.skipped
        total.spec_covered += stats.spec_covered
        failed = failed or bool(drift_lines)
        print(
            f"summary {check.name}: checked={stats.checked} ok={stats.ok} "
            f"drift={stats.drift} skip={stats.skipped} "
            f"spec_covered={stats.spec_covered}/{stats.checked}"
        )
    print(
        f"summary total: configs={len(CONFIGS)} checked={total.checked} ok={total.ok} "
        f"drift={total.drift} skip={total.skipped} "
        f"spec_covered={total.spec_covered}/{total.checked}"
    )
    if not discovered:
        print("ERROR: configs/*.toml 为空，无可审计对象", file=sys.stderr)
        return 2
    if failed:
        print(
            "FAIL: configs/api.hpp/spec 默认值存在漂移（见上方 MISMATCH）",
            file=sys.stderr,
        )
        return 1
    print("PASS: configs/api.hpp/spec 默认值三方一致")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (RuntimeError, SimpleTomlError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(2)
