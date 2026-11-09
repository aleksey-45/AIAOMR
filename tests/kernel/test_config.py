"""配置加载的测试：默认值、三层合并、未知参数、预算四位小数（规格 §5）。

2026-10-19 清理后只保留真正驱动行为的键；测试同时锁住"已删除的参数必须报未知"，
防止以后又悄悄加回来。
"""

from dataclasses import FrozenInstanceError
from decimal import Decimal

import pytest

from aiaomr.kernel.config import ConfigError, load_config, load_thresholds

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


def test_provider_file_overrides_default_and_cli_overrides_provider():
    """优先级从低到高：default.toml → providers/<name>.toml → overrides。"""
    cfg = load_config("deepseek_flash")
    # provider 专属参数由 provider 文件提供
    assert cfg.provider.max_concurrency == 16

    overridden = load_config(
        "deepseek_flash",
        overrides={
            "provider.max_concurrency": 4,
            "crop.target_mp_max": 1.2,
        },
    )
    # 命令行覆盖能压过 provider 文件
    assert overridden.provider.max_concurrency == 4
    # 也能压过 default.toml
    assert overridden.crop.target_mp_max == 1.2

    # 嵌套写法的覆盖等价于点号写法
    nested = load_config("deepseek_flash", overrides={"crop": {"max_measures_per_call": 4}})
    assert nested.crop.max_measures_per_call == 4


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


def test_deleted_keys_are_rejected_as_unknown():
    """已删除的参数必须报"未知参数"，不能被静默接受（清理的回归门）。"""
    for key in _DELETED_KEYS:
        with pytest.raises(ConfigError) as excinfo:
            load_config("deepseek_flash", overrides={key: 1})
        assert key in str(excinfo.value), key


def test_provider_specific_keys_may_not_live_in_default_toml():
    """provider 专属参数写在 default.toml 里必须在启动期报错（§5）。"""
    from aiaomr.kernel import config as config_module

    original = config_module._read_toml

    def fake_read(path):
        data = original(path)
        if path.name == "default.toml":
            data = dict(data)
            data["provider"] = {"thinking": True}
        return data

    config_module._read_toml = fake_read
    try:
        with pytest.raises(ConfigError):
            load_config("deepseek_flash")
    finally:
        config_module._read_toml = original


def test_delivery_review_threshold_is_configurable_and_ranged():
    """I4：`delivery.review_threshold` 可被覆盖，且必须是 0–1 的数字（§5.1）。"""
    overridden = load_config("deepseek_flash",
                             overrides={"delivery.review_threshold": 0.75})
    assert overridden.delivery.review_threshold == 0.75

    nested = load_config("deepseek_flash", overrides={"delivery": {"review_threshold": 1}})
    assert nested.delivery.review_threshold == 1.0

    for bad in (1.5, -0.1):
        with pytest.raises(ConfigError) as excinfo:
            load_config("deepseek_flash",
                        overrides={"delivery.review_threshold": bad})
        assert "delivery.review_threshold" in str(excinfo.value)

    with pytest.raises(ConfigError):
        load_config("deepseek_flash", overrides={"delivery.review_threshold": "0.5"})

    with pytest.raises(ConfigError):
        load_config("deepseek_flash", overrides={"delivery.review_treshold": 0.5})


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


def test_load_thresholds_reports_missing_file(tmp_path):
    with pytest.raises(ConfigError):
        load_thresholds(tmp_path / "missing.toml")


# --- G2：compute.device（GPU 默认 auto，spec §1.8/§5.1） ---------------------


def test_compute_device_defaults_to_auto():
    """默认设备策略是 `auto`（有 GPU 用 GPU、没有静默回落 CPU）。"""
    cfg = load_config("deepseek_flash")

    assert cfg.compute.device == "auto"
    with pytest.raises(FrozenInstanceError):
        cfg.compute.device = "cpu"


def test_compute_device_accepts_known_values_and_rejects_unknown():
    """`compute.device` 只接受 auto/cuda/cpu；未知取值启动即报配置错误。"""
    for value in ("auto", "cuda", "cpu"):
        cfg = load_config("deepseek_flash", overrides={"compute.device": value})
        assert cfg.compute.device == value

    nested = load_config("deepseek_flash", overrides={"compute": {"device": "cpu"}})
    assert nested.compute.device == "cpu"

    for bad in ("gpu", "AUTO", "", "cuda:0", 1, True):
        with pytest.raises(ConfigError) as excinfo:
            load_config("deepseek_flash", overrides={"compute.device": bad})
        assert "compute.device" in str(excinfo.value)
