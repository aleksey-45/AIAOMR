# AIAOMR — C++ 重写起点

旧 Python 版（v0）已整体归档在 [archive/aiaomr-python-v0/](archive/aiaomr-python-v0/)（含 README-ARCHIVE.md、src/tests/tools/docs/corpus）。

本仓库根目录现在留给 **C++ 重写**，尚无代码。

## 下一步（待定稿）

1. 确定 C++ 工程骨架：CMake + vcpkg/Conan（OpenCV、nlohmann/json、libspng、libcurl；可选 Eigen）；
2. 第一里程碑：图片 → 系统/小节/TAB 线/数字块证据 JSON（用旧 Python 版 `corpus/` 语料做对照）；
3. GP5 写出暂用 Python sidecar（PyGuitarPro）或后续再移植；
4. 沿用旧版正确性口径：不变量审计、明确 abstain、已知回归清单。

## 归档参考

- `archive/aiaomr-python-v0/corpus/`：统一后的乐谱图片 + 真相
- `archive/aiaomr-python-v0/README-ARCHIVE.md`：旧版依赖、运行方式、设计提示
- 旧版 git tag：`pre-archive-staff-inmeasure`、`3c798a3` 等
