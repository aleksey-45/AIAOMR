# AIAOMR — Python 版整体归档（v0）

2026-11-12 归档。用户在决定用 **C++ 重写**后要求"整个项目全部归档"，
Python 版代码/文档/语料/工具全部移入本目录，仓库根目录留作 C++ 新项目起点。

## 这是什么

原 `aiaomr` CLI 项目：把贝斯谱图片识别成 Guitar Pro 5 文件的 Python 实现（约 3 万行 src）。
包含四层结构 `providers/measure/score/writers` + `kernel/events/cli`，TAB/五线谱双证据、
不变量审计、abstain 交付策略、结构打分/互相举证等（截至 P4 轮）。

## 目录内容

- `src/`、`tests/`、`tools/`、`scripts/`、`configs/`、`docs/`、`legacy/`、`assets/`、`finals/`、`.github/`
- `corpus/`：统一的乐谱图片+真相目录（`corpus/<song>/{images,truth}`，2026-11-12 整理）
- `pyproject.toml`：Python 依赖清单（pillow、numpy、opencv-python-headless、requests、pydantic、PyGuitarPro、imagecodecs；dev: pytest/ruff；perf: numba/scipy）
- `AGENTS.md`、`README.md`：原项目说明与 AI 协作规则

## 运行方式（归档前）

```powershell
# Python >=3.10；虚拟环境根目录 .venv（仓库根，未归档）
.venv\Scripts\python.exe -m aiaomr --help
.venv\Scripts\python.exe -m pytest -q
```

注意：仓库根目录的 `.venv/`、`out/` 未移入归档（虚拟环境/运行证据）。

## 相关 tags（归档前历史）

- `pre-archive-staff-inmeasure`：五线谱小节内读谱未被归档前的一版
- 归档前 HEAD：`3c798a3`（staff 接口保留、corpus 统一后的状态）

## 重写提示（C++）

- 计算密集在 numpy/OpenCV（87 处 import），C++ 用 OpenCV 可 1:1 替换；
- GP5 写出目前依赖 `PyGuitarPro`，C++ 需自实现或保留 Python sidecar；
- 外部审计用 Node + alphaTab（`tools/audit.mjs`），可继续作为独立校验器；
- 契约/IR/配置由 pydantic 定义，C++ 侧建议 struct + JSON（nlohmann）+ 手写校验；
- 正确性口径可沿用：不变量审计、明确 abstain、已知回归清单。
