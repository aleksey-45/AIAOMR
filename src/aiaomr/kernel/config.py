"""读配置：`configs/default.toml` → `configs/providers/<name>.toml` → 命令行覆盖。

规格 §5 约定：与 provider 无关的参数进 `configs/default.toml`，provider 专属的策略参数
（并发、thinking、max_tokens）进 `configs/providers/<name>.toml`；厂商能力（模型名、
重试次数、单图字节上限）只在 `providers/<name>/caps.py` 声明，不在两处重复。
本模块只做三件事：找到三个文件、按优先级合并、把值校验成不可变的 `Config`。

固定值（裁片外拓、谱线阈值、编码、记账精度）写死在代码常量里，不做成参数；
参数表只保留真正驱动行为的键（2026-10-19 清理，见 docs/threshold-audit.md §12）。
"""

from __future__ import annotations

from dataclasses import dataclass
from decimal import Decimal, InvalidOperation, ROUND_HALF_UP
from pathlib import Path
from typing import Any, Mapping

try:  # Python 3.11 起 TOML 读在标准库里（§1.4）
    import tomllib
except ModuleNotFoundError:  # pragma: no cover - 3.10 走这里
    import tomli as tomllib


class ConfigError(ValueError):
    """配置不合法：未知参数、类型不对、缺项、provider 文件不存在。

    这是启动期错误。规格 §3.3 没有给配置错误分配错误码，所以这里不伪造错误码，
    继承 `ValueError` 让调用方既能只捕 `ValueError`，也能精确捕 `ConfigError`。
    """


# 钱的量化位数。记账精度固定四位小数（原 `budget.precision` 键已删除，避免两份真相）。
_MONEY_QUANT = Decimal("0.0001")

# provider 专属参数：只许写在 configs/providers/<name>.toml 里（§1.6、§5）。
# provider 文件里用扁平键（`max_concurrency = 16`），合并后落在 `provider.max_concurrency` 上。
# 厂商能力（模型名、重试次数、单图字节上限）只在 providers/<name>/caps.py 声明，不在这里重复。
_PROVIDER_ONLY = frozenset(
    {
        "max_concurrency",
        "thinking",
        "max_tokens_rule",
    }
)


@dataclass(frozen=True)
class ProviderConfig:
    """§5 provider 组。`name` 由 `--provider` 决定，其余来自 provider 文件。"""

    name: str
    max_concurrency: int
    thinking: bool
    max_tokens_rule: str


@dataclass(frozen=True)
class CropConfig:
    """§5 crop 组：裁片像素预算、单次调用小节数。"""

    target_mp_min: float
    target_mp_max: float
    max_measures_per_call: int


@dataclass(frozen=True)
class BudgetConfig:
    """§5 budget 组。成本单位是 `Decimal`，量化到四位小数。"""

    cny_per_8measures: Decimal


@dataclass(frozen=True)
class SkeletonConfig:
    """§5 skeleton 组：各项读不出时的兜底口径（S-01）。"""

    default_tempo: int
    default_key: str
    title_from_filename: bool


@dataclass(frozen=True)
class DeliveryConfig:
    """§5 delivery 组：交付摘要的复检建议阈值（只建议、不阻断交付）。"""

    review_threshold: float


@dataclass(frozen=True)
class ComputeConfig:
    """§5 compute 组：设备策略 `auto|cuda|cpu`（GPU 默认开启、无 GPU 静默回落，§1.8）。"""

    device: str


@dataclass(frozen=True)
class Config:
    """合并后的不可变配置。按 §5 的分组用属性访问，例如 `cfg.crop.target_mp_max`。"""

    provider: ProviderConfig
    crop: CropConfig
    budget: BudgetConfig
    skeleton: SkeletonConfig
    delivery: DeliveryConfig
    compute: ComputeConfig


# 值的形状标签。只描述类型，不带默认值：默认值只在 TOML 里写一份。
_STR = "str"
_INT = "int"
_FLOAT = "float"
_BOOL = "bool"
_DECIMAL = "decimal"

# 参数登记表。逐项对应规格 §5 的参数表：不在表里的名字一律报错，不许静默忽略。
# 2026-10-19 清理：固定值（裁片外拓、谱线阈值、编码、记账精度、重试策略）写死成代码常量，
# 未接线与重复的参数删除；这里只留真正驱动行为的键。详见 docs/threshold-audit.md §12。
_SCHEMA: dict[str, str] = {
    "provider.name": _STR,
    "provider.max_concurrency": _INT,
    "provider.thinking": _BOOL,
    "provider.max_tokens_rule": _STR,
    "crop.target_mp_min": _FLOAT,
    "crop.target_mp_max": _FLOAT,
    "crop.max_measures_per_call": _INT,
    "budget.cny_per_8measures": _DECIMAL,
    "skeleton.default_tempo": _INT,
    "skeleton.default_key": _STR,
    "skeleton.title_from_filename": _BOOL,
    "delivery.review_threshold": _FLOAT,
    "compute.device": _STR,
}

#: 枚举型参数：取值必须在闭集里（规格 §5.1）。
_CHOICES: dict[str, frozenset[str]] = {
    "compute.device": frozenset({"auto", "cuda", "cpu"}),
}

#: 有取值范围要求的参数：闭区间 `[下限, 上限]`，越界即启动报错。
_RANGES: dict[str, tuple[float, float]] = {
    "delivery.review_threshold": (0.0, 1.0),
}

_GROUPS: tuple[tuple[str, type], ...] = (
    ("provider", ProviderConfig),
    ("crop", CropConfig),
    ("budget", BudgetConfig),
    ("skeleton", SkeletonConfig),
    ("delivery", DeliveryConfig),
    ("compute", ComputeConfig),
)


def repo_root() -> Path:
    """从本模块位置向上找含 `configs/default.toml` 的仓库根。

    不依赖当前工作目录：从任意 cwd 运行都能找到配置文件。
    """
    module = Path(__file__).resolve()
    for parent in module.parents:
        if (parent / "configs" / "default.toml").is_file():
            return parent
    raise ConfigError(f"从 {module} 向上找不到含 configs/default.toml 的仓库根")


def load_config(provider: str, overrides: Mapping[str, Any] | None = None) -> Config:
    """按 `default.toml` → `providers/<provider>.toml` → `overrides` 的顺序合并配置。

    `overrides` 是命令行覆盖，优先级最高；键用点号写法（`"crop.target_mp_max": 1.2`），
    也可以写成嵌套字典（`{"crop": {"target_mp_max": 1.2}}`）。
    未知参数名、类型不对、缺项、provider 文件不存在都抛 `ConfigError`。
    `--provider` 决定读哪份 provider 文件，并作为 `provider.name` 的取值（不写在 TOML 里）。
    """
    if not isinstance(provider, str) or not provider:
        raise ConfigError(f"provider 必须是非空字符串，拿到 {provider!r}")
    if overrides is None:
        overrides = {}
    if not isinstance(overrides, Mapping):
        raise ConfigError(f"overrides 必须是字典，拿到 {type(overrides).__name__}")

    configs_dir = repo_root() / "configs"
    default_path = configs_dir / "default.toml"
    provider_path = _provider_file(configs_dir, provider)

    merged: dict[str, Any] = {}
    origin: dict[str, str] = {}

    # 第一层：与 provider 无关的参数（§5 表）。
    default_data = _flatten(_read_toml(default_path))
    misplaced = sorted(
        key for key in default_data if key.startswith("provider.") and key[len("provider."):] in _PROVIDER_ONLY
    )
    if misplaced:
        raise ConfigError(
            f"provider 专属参数必须写在 configs/providers/<name>.toml 里，"
            f"不许写进 configs/default.toml：{', '.join(misplaced)}（规格 §5）"
        )
    for key, value in default_data.items():
        merged[key] = value
        origin[key] = str(default_path)

    # 第二层：provider 文件。扁平键映射到 provider 组。
    for key, value in _flatten(_read_toml(provider_path)).items():
        if key not in _PROVIDER_ONLY:
            raise ConfigError(
                f"{provider_path} 里有不该出现的参数：{key!r}；"
                f"provider 文件只允许 {', '.join(sorted(_PROVIDER_ONLY))}（规格 §5）"
            )
        merged[f"provider.{key}"] = value
        origin[f"provider.{key}"] = str(provider_path)

    # --provider 是当前 provider 的权威来源；命令行覆盖仍然可以再压过它。
    merged["provider.name"] = provider
    origin["provider.name"] = "--provider 参数"

    # 第三层：命令行覆盖，优先级最高。
    for key, value in _flatten(overrides).items():
        merged[key] = value
        origin[key] = "overrides"

    unknown = sorted(key for key in merged if key not in _SCHEMA)
    if unknown:
        detail = "；".join(f"{key}（来自 {origin[key]}）" for key in unknown)
        raise ConfigError(f"未知参数：{detail}。规格 §5 的参数表里没有这些名字，不许静默忽略")

    missing = [key for key in _SCHEMA if key not in merged]
    if missing:
        raise ConfigError(f"缺少参数：{', '.join(missing)}（规格 §5 的参数表要求全部存在）")

    values = {
        key: _coerce(kind, merged[key], f"{key}（来自 {origin[key]}）")
        for key, kind in _SCHEMA.items()
    }
    for key, (low, high) in _RANGES.items():
        value = values[key]
        if not low <= value <= high:
            raise ConfigError(
                f"{key}（来自 {origin[key]}）必须在 [{low:g}, {high:g}] 范围内，"
                f"拿到 {value!r}（规格 §5）"
            )
    for key, choices in _CHOICES.items():
        if values[key] not in choices:
            raise ConfigError(
                f"{key}（来自 {origin[key]}）只允许 {', '.join(sorted(choices))}，"
                f"拿到 {values[key]!r}（规格 §5.1）"
            )
    return _build(values)


def load_thresholds(path: str | Path | None = None) -> dict[str, Any]:
    """读 `configs/thresholds.toml`：验收阈值的唯一来源（§2.9 EV-01）。

    返回扁平键（`corpus_gate.string_fret`、`audit.bar_errors` 等）。语料门/审计实现时
    只许从这里取值；代码里的内联阈值视为违规。
    """
    target = Path(path) if path is not None else repo_root() / "configs" / "thresholds.toml"
    return _flatten(_read_toml(target))


def _provider_file(configs_dir: Path, provider: str) -> Path:
    """定位 `configs/providers/<provider>.toml`；不存在即启动报错（§5）。

    登记名用下划线（§2.3.2、§5），文件名用连字符（§1.5），两种写法都认。
    """
    if "/" in provider or "\\" in provider or provider in {".", ".."}:
        raise ConfigError(f"provider 名字不许带路径分隔符：{provider!r}")
    stems = [provider, provider.replace("_", "-")]
    for stem in dict.fromkeys(stems):  # 去重并保序
        path = configs_dir / "providers" / f"{stem}.toml"
        if path.is_file():
            return path
    tried = "、".join(str(configs_dir / "providers" / f"{stem}.toml") for stem in dict.fromkeys(stems))
    raise ConfigError(f"未登记的 provider：{provider!r}；找不到 {tried}（规格 §5：其余名字启动即报错）")


def _read_toml(path: Path) -> dict[str, Any]:
    """读一份 TOML。Python 3.10 用 tomli，3.11 起用标准库 tomllib。"""
    try:
        with path.open("rb") as handle:
            return tomllib.load(handle)
    except FileNotFoundError as exc:
        raise ConfigError(f"找不到配置文件：{path}") from exc
    except tomllib.TOMLDecodeError as exc:
        raise ConfigError(f"{path} 不是合法的 TOML：{exc}") from exc


def _flatten(data: Mapping[str, Any], prefix: str = "") -> dict[str, Any]:
    """把嵌套字典压成点号键；`overrides` 的两种写法由此统一。"""
    flat: dict[str, Any] = {}
    for key, value in data.items():
        if not isinstance(key, str):
            raise ConfigError(f"参数名必须是字符串，拿到 {key!r}")
        name = f"{prefix}{key}"
        if isinstance(value, Mapping):
            flat.update(_flatten(value, f"{name}."))
        else:
            flat[name] = value
    return flat


def _coerce(kind: str, value: Any, where: str) -> Any:
    """把 TOML 读出来的值校验成目标形状；类型不对一律报错，不做隐式转换。"""
    if kind is _STR:
        if type(value) is not str:
            raise ConfigError(f"{where} 必须是字符串，拿到 {value!r}")
        return value
    if kind is _INT:
        # bool 是 int 的子类，必须显式挡掉。
        if type(value) is not int:
            raise ConfigError(f"{where} 必须是整数，拿到 {value!r}")
        return value
    if kind is _FLOAT:
        if type(value) not in (int, float):
            raise ConfigError(f"{where} 必须是数字，拿到 {value!r}")
        return float(value)
    if kind is _BOOL:
        if type(value) is not bool:
            raise ConfigError(f"{where} 必须是布尔值，拿到 {value!r}")
        return value
    if kind is _DECIMAL:
        if type(value) not in (int, float, str, Decimal):
            raise ConfigError(f"{where} 必须是十进制数，拿到 {value!r}")
        try:
            # 走字符串，避免二进制浮点误差：Decimal(0.015) 不精确。
            return Decimal(str(value)).quantize(_MONEY_QUANT, rounding=ROUND_HALF_UP)
        except InvalidOperation:
            raise ConfigError(f"{where} 不是合法的十进制数：{value!r}") from None
    raise ConfigError(f"内部错误：{where} 的形状 {kind!r} 未登记")


def _build(values: Mapping[str, Any]) -> Config:
    """把点号键的值装进分组数据类。"""
    grouped: dict[str, dict[str, Any]] = {name: {} for name, _ in _GROUPS}
    for key, value in values.items():
        group, _, field = key.partition(".")
        grouped[group][field] = value
    return Config(**{name: cls(**grouped[name]) for name, cls in _GROUPS})


__all__ = [
    "BudgetConfig",
    "ComputeConfig",
    "Config",
    "ConfigError",
    "CropConfig",
    "DeliveryConfig",
    "ProviderConfig",
    "SkeletonConfig",
    "load_config",
    "repo_root",
]
