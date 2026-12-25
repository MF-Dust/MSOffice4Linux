# 历史测试脚本归档（Legacy）

本目录保留 M0–M4.5 时期的里程碑回归驱动脚本，仅供历史追溯与复核，**不再作为日常测试入口**。

唯一主测试入口为上层 [run_tests.sh](../run_tests.sh)：

```bash
tests/run_tests.sh --fast    # 日常回归（~39s，单热容器运行全部 M0–M9 测试 + 三应用冒烟）
tests/run_tests.sh --full    # 全量回归（追加 Mach-O 静态扫描、M1/M2 差异与 slim 运行层冒烟）
tests/run_tests.sh --soak    # 压力测试（Word 10× / PowerPoint 10×）
```

| 归档脚本 | 原阶段 | 替代方案 |
|---|---|---|
| `run_runtime_tests.sh` | M0 | `tests/run_tests.sh --fast` |
| `run_m2.sh` | M2 | `tests/run_tests.sh --fast` / `--full` |
| `run_m3.sh` | M3 | `tests/run_tests.sh --fast` / `--full` |
| `run_m4.sh` | M4 | `tests/run_tests.sh --fast` / `--full` |
| `run_m4_5.sh` | M4.5 | `tests/run_tests.sh --fast` / `--full` / `--soak` |
| `m4_doc_open.sh` | M4 | `tests/run_tests.sh --soak` |

> 活跃单元测试源码（`tests/guest/`、`tests/m3/`–`tests/m9/`）全部保留在原位置并由 `tests/run_tests.sh` 统一编译至 `tests/build/`。
