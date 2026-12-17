"""config 注册表：config 文件 -> config.cpp 映射来源 + spec 默认值来源。"""

from __future__ import annotations

from dataclasses import dataclass, field

# ---------------------------------------------------------------------------
# 注册表：每个 config 文件 → 映射来源（config.cpp）+ spec 默认值来源。
# 新增 config 时必须在这里注册；未注册的 configs/*.toml 会让工具报错而不是静默跳过。
# ---------------------------------------------------------------------------


@dataclass
class MappingSource:
    """一个 config.cpp：从 TOML 键到 API 字段的映射来源。"""

    path: str  # 仓库相对路径（正斜杠）
    section: tuple[str, ...]  # TOML 段前缀；键在该前缀下才用本文件的映射
    roots: dict[str, str]  # config.cpp 局部变量名 → api.hpp struct 名
    # key → ("field", root_var, path) 或 ("skip", reason)；用于覆盖非字段 fallback。
    overrides: dict[str, tuple] = field(default_factory=dict)


@dataclass
class ConfigCheck:
    name: str
    sections: list[MappingSource]  # 具体段在前（最长前缀优先）
    spec_tables: list[tuple[str, str]] = field(
        default_factory=list
    )  # (spec 文件, 上下文 token)：表格紧邻上文的非空行须含 token
    spec_sections: list[tuple[str, str]] = field(
        default_factory=list
    )  # (spec 文件, 章节 token)：整章（## 标题及子标题）含 token 的“默认”表都算
    spec_code: list[tuple[str, str]] = field(
        default_factory=list
    )  # (spec 文件, struct 名)
    skip_keys: dict[str, str] = field(default_factory=dict)  # 键 → 跳过原因


CONFIGS: list[ConfigCheck] = [
    ConfigCheck(
        name="recognition.toml",
        sections=[
            MappingSource(
                path="src/recognition/config.cpp",
                section=("recognition",),
                roots={"options": "RecognizeOptions"},
                overrides={
                    # 可选 hint：TOML 的 string_count 映射到 string_count_hint，无 struct 默认值。
                    "string_count": (
                        "skip",
                        "映射到 optional string_count_hint（无 struct 默认值）",
                    ),
                },
            ),
        ],
        # string_count 是 optional hint（无 struct 标量默认值），spec 表补语义覆盖，
        # 三方值比较仍由 overrides 显式 skip（config_test 覆盖 0/4..12/1..3 行为）。
        spec_tables=[("docs/spec/recognition_spec.md", "recognition")],
        spec_code=[("docs/spec/recognition_spec.md", "RecognizeOptions")],
    ),
    ConfigCheck(
        name="purify.toml",
        sections=[
            MappingSource(
                path="src/purify/config.cpp",
                section=("purify",),
                roots={"options": "PurifyOptions"},
                overrides={
                    # 字符串形式配置：局部变量 domain 解析后赋给 options.stitch_domain。
                    "stitch_domain": ("field", "options", ("stitch_domain",)),
                },
            ),
        ],
        spec_tables=[
            ("docs/spec/purify_spec.md", "purify"),
            ("docs/spec/purify_system_contract_spec.md", "PurifyOptions"),
        ],
        spec_code=[("docs/spec/purify_spec.md", "PurifyOptions")],
    ),
    ConfigCheck(
        name="skeleton.toml",
        sections=[
            MappingSource(
                path="src/skeleton/config.cpp",
                section=("skeleton",),
                roots={"t": "SkeletonThresholds", "options": "SkeletonOptions"},
            ),
        ],
        spec_tables=[("docs/spec/purify_system_contract_spec.md", "SkeletonOptions")],
        spec_code=[("docs/spec/skeleton_spec.md", "SkeletonOptions")],
        # skeleton_spec.md §4.1：按 [skeleton.<module>] 子段分组的逐键默认值表。
        spec_sections=[("docs/spec/skeleton_spec.md", "SkeletonOptions")],
    ),
    ConfigCheck(
        name="measure.toml",
        sections=[
            MappingSource(
                path="src/measure/staff/rest/rest_config.cpp",
                section=("measure", "rests"),
                roots={"global": "Global"},
            ),
            MappingSource(
                path="src/measure/config.cpp",
                section=("measure",),
                roots={"t": "MeasureThresholds", "options": "ReadOptions"},
            ),
        ],
        # measure_spec.md 末尾“配置默认值（configs/measure.toml）”章：逐键默认值表
        # （[measure.rests] 9 键；ReadOptions 无 TOML 键）。用章节标题里的 config 文件名做
        # 上下文 token，避免与章内实际映射的 RestOptions/RestThresholds::Global 不一致。
        spec_sections=[("docs/spec/measure_spec.md", "configs/measure.toml")],
    ),
]
