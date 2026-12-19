"""C3 协议脚本：固定种子的 LOO / 扰动 / 消融 / 敏感性分析（只读生产代码与阈值）。

入口（各脚本独立运行）：

    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/baseline.py --help
    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/perturb.py --help
    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/multiscale_grid.py --help
    .\\.venv\\Scripts\\python.exe tools/assessment/protocols/report.py --help

脚本复用 ``python/aiaomr_assess`` 的既有评分函数；不修改生产代码、阈值或判定，
不跑真实网络；扰动输入只从 ``assessment/`` 原图派生到 ``build/tmp/c3``。

本目录不再保留单元自测：原 ``tests/test_protocols.py`` 已随 2026-12-19 测试清理删除，
仓库不提供该目录的 pytest 入口。
"""
