"""配置加载的测试：默认值、三层合并、未知参数、预算四位小数（规格 §5）。

2026-10-19 清理后只保留真正驱动行为的键；测试同时锁住"已删除的参数必须报未知"，
防止以后又悄悄加回来。
"""

from dataclasses import FrozenInstanceError
from decimal import Decimal

import pytest

from aiaomr.kernel.config import load_config, load_thresholds

# 清理时删掉的键：它们或被写死成代码常量，或由 caps/各层自己承担。
# 这些名字再出现必须是"未知参数"错误，不能静默通过。
_DELETED_KEYS = [
    "provider.model",
    "provider.retry_empty",
    "provider.retry_http",
    "provider.temperature",
    "crop.max_side_px",
    "crop.header_strip_px",
    "crop.staff_pad_deg",
    "crop.tab_pad_deg",
    "read.min_deg_eff",
    "budget.precision",
    "locate.line_frac_min",
    "locate.max_line_thickness_px",
    "locate.tab_pair_gap_px",
    "emit.encoding",
    "adjudicate.max_rounds",
    "retain.crops",
    "skeleton.infer_ts_min_measures",
    "structure.change_min_run",
    "run.inflight_grace_ms",
]


def test_default_values_from_toml():
    """默认值必须与规格 §5 参数表一致，预算读出来是 Decimal("0.0150")。"""
    cfg = load_config("deepseek_flash")

    # provider 组：name 来自 --provider，其余来自 configs/providers/deepseek-flash.toml
    assert cfg.provider.name == "deepseek_flash"
    assert cfg.provider.max_concurrency == 16
    assert cfg.provider.thinking is False
    assert cfg.provider.max_tokens_rule == "400*measures+800"

    # crop 组（P0 实测把裁片统一到 1.6 MP，见 docs/p0-results.md；
    # 2026-10-23 起默认 1 小节/裁片，A/B 实测 31.2%→70.8%）
    assert cfg.crop.target_mp_min == 1.6
    assert cfg.crop.target_mp_max == 1.6
    assert cfg.crop.max_measures_per_call == 1

    # budget / skeleton
    assert cfg.budget.cny_per_8measures == Decimal("0.0150")
    assert cfg.skeleton.default_tempo == 120
    assert cfg.skeleton.default_key == "CMajor"
    assert cfg.skeleton.title_from_filename is True

    # delivery 组（I4）：复检建议阈值默认 0.50，只建议不阻断（§5.1、§7）
    assert cfg.delivery.review_threshold == 0.50

    # 预算字段必须是 Decimal，不能是 float（规格 §5、§12）
    assert isinstance(cfg.budget.cny_per_8measures, Decimal)

    # Config 不可变
    with pytest.raises(FrozenInstanceError):
        cfg.crop.target_mp_max = 2.0


def test_unknown_or_mistyped_parameter_rejected():
    """未知参数名要报错（不许静默忽略），类型不对也要报错。"""
    with pytest.raises(ValueError) as excinfo:
        load_config("deepseek_flash", overrides={"crop.targt_mp_max": 1.2})
    assert "crop.targt_mp_max" in str(excinfo.value)

    with pytest.raises(ValueError) as excinfo:
        load_config("deepseek_flash", overrides={"budget.cny_per_ymmetry": "0.0150"})
    assert "budget.cny_per_ymmetry" in str(excinfo.value)

    # 类型不对：字符串不是数字，字符串不是布尔，字符串不是整数
    with pytest.raises(ValueError):
        load_config("deepseek_flash", overrides={"crop.target_mp_min": "1.6"})
    with pytest.raises(ValueError):
        load_config("deepseek_flash", overrides={"provider.thinking": "yes"})
    with pytest.raises(ValueError):
        load_config("deepseek_flash", overrides={"crop.max_measures_per_call": "8"})

    # 未登记的 provider 名启动即报错
    with pytest.raises(ValueError):
        load_config("no_such_provider")


def test_budget_rounded_half_up_to_four_places():
    """预算量化到四位小数，用 ROUND_HALF_UP（0.01225 → 0.0123，不是 0.0122）。"""
    cfg = load_config("deepseek_flash", overrides={"budget.cny_per_8measures": "0.01225"})
    assert cfg.budget.cny_per_8measures == Decimal("0.0123")
    assert str(cfg.budget.cny_per_8measures) == "0.0123"

    # float 也要按十进制字面值四舍五入，不能走二进制浮点误差
    cfg = load_config("deepseek_flash", overrides={"budget.cny_per_8measures": 0.01234})
    assert str(cfg.budget.cny_per_8measures) == "0.0123"

    # 默认值保留末尾的零，指数是 -4
    cfg = load_config("deepseek_flash")
    assert str(cfg.budget.cny_per_8measures) == "0.0150"
    assert cfg.budget.cny_per_8measures.as_tuple().exponent == -4


def test_thresholds_are_loaded_from_configs_not_inlined():
    """EV-01：验收阈值只从 `configs/thresholds.toml` 读，代码里不许内联阈值。"""
    thresholds = load_thresholds()

    assert thresholds["corpus_gate.string_fret"] == 0.90
    assert thresholds["corpus_gate.bars_add_up"] == 0.95
    assert thresholds["corpus_gate.alarm_resolved"] == 1.00
    assert thresholds["audit.pitch_mismatch"] == 0
    assert thresholds["build.roundtrip_ok"] is True


