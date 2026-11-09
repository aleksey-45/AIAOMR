"""`python -m aiaomr` 的入口。

`from .cli import main` 必须留在 `__main__` 守卫里：`python -m aiaomr` 的 spawn 子进程会按
`init_main_from_name("aiaomr.__main__")` 重新执行入口模块，顶层导入会让每个 worker 把整个
CLI（stages/providers/measure/writers）重导入一遍（P0-1）。
"""

from __future__ import annotations

import sys

if __name__ == "__main__":
    from .cli import main

    sys.exit(main())

