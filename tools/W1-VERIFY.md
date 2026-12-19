# W1 统一验收脚本（Z6III C2.01）

位置：`C:\WorkSpace\Z63-Ultra\tools\w1-verify.ps1`

## 用法

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\WorkSpace\Z63-Ultra\tools\w1-verify.ps1 -Worktree <工作树路径>
```

跳过 QEMU（其余 5 步照跑，JSON 里 `qemu.verdict=skipped`，不影响退出码）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\WorkSpace\Z63-Ultra\tools\w1-verify.ps1 -Worktree <工作树路径> -SkipQemu
```

可选参数：`-QemuTimeoutSec 90`（单次 QEMU 探测超时）、`-LockTimeoutSec 1800`（QEMU 锁等待上限，默认 30 分钟）、`-Hif <ZH_CN.HIF>`（或环境变量 `FENESTRA_W1_HIF`）。

## 脚本执行内容

脚本把 `%LOCALAPPDATA%\Programs\Python\Python312` 与 `C:\msys64\mingw64\bin` 放到 `PATH` 最前，并设置 `FENESTRA_CLANG`、`FENESTRA_LLD`、`FENESTRA_Z63_ORIGINAL`、`Z63_STOCK_EG_201`、`Z63_STOCK_EG`（指向 `qemu-parity-sim\fixtures\fenestra-c201\eg.bi`）、`PYTHONUTF8=1`；`ZFLASHCORE_HOST` 存在时也一并设置。

按顺序执行，日志写入 `<Worktree>\build\w1-verify\`：

1. `card-core` → `core\FENESTRA\BOOT.BIN`、`card-core.log`
2. `card-port --target z63-c201 --firmware eg.bi` → `port\FENESTRA\PORTS\P_236BBD.BIN`、`card-port.log`
3. 全部 WLM：`wlm-src\build_wlm.py` 构建 14 个本地化模块；若存在 `modules\debug_bridge\module.c` 则用 `--emit-manifest` 额外构建 `debug_bridge.wlm` 及 manifest，共 15 个 → `card\FENESTRA\`、`wlm-build.log`、`wlm-debug-bridge.log`、`wlm-verify.log`。同时把 BOOT/Port 与 MiSans `ZH_CN.HIF` 放入 `card\FENESTRA\`，并镜像到测试约定的 `build\c201-integrated\card\FENESTRA\`（`test-card-mirror.log`）。
4. 宿主全量 unittest：`python -B -m unittest discover -s tests -v` → `host-unittest.log`
5. `check_zh_ui.py --card-dir <card>\FENESTRA --wlm-src <Worktree>\wlm-src` → `check-zh-ui.log`
6. QEMU 冷启一次：用 `C:\WorkSpace\Z63-Ultra\qemu.lock` 互斥（最多等 30 分钟，结束必删自己的锁）。以夹具 `eg.bi` + `loader.zplugin` + `S_236BBD.0` + `GYRO.ON` 和刚构建的 FENESTRA 目录生成独立虚拟卡，调用 `qemu-parity-sim\scripts\fenestra_flow.py`（`--style default`）与 `C:\WorkSpace\qemu-z63-wt-parity\build\qemu-system-aarch64.exe` 冷启，记录 `qemu-install.log`、`qemu-card.log`、`qemu-run.log`、`qemu-judge.log` 与 `qemu\run\result.json`。

QEMU 判定：`phase == 4` 且 `result == 0` 且 `worker_count > 0`。通过后删除虚拟卡的 `card.raw`、`eg.installed.bin`、`plugin-store.bin`、`snor.bin`、`nand.img` 大文件，保留 `result.json` 与日志；失败时保留现场便于排查。

## 输出

最后一行是单行 JSON，例如：

```json
{"ok":true,"worktree":"...","branch":"...","head":"...","steps":{"card_core":"pass","card_port":"pass","wlm":"pass","host_unittest":"pass","check_zh_ui":"pass","qemu":"pass"},"host_unittest":{"status":"OK","ran":226,"skipped":4,"failures":0,"errors":0},"wlm_built":15,"boot_sha256":"ecbb8026...","port_sha256":"29a515dd...","qemu":{"phase":4,"result":0,"worker_count":3,"stage":8,"ready_seconds":6.5,"verdict":"pass","lock_waited_seconds":0,"lock_removed":true},"logs":"...","duration_seconds":...}
```

所有非跳过步骤通过时退出码 0，否则 1。`BOOT/Port SHA` 为本轮新构建文件的 SHA-256。

## 验收记录（2026-12-19）

在 `C:\WorkSpace\Z63-Ultra\w1-verify-acceptance-20261219`（`git worktree add --detach`，基于 `cc35389b68d46b297946d2d64ac0865fd767f9c5`，未改原整合工作树）执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\WorkSpace\Z63-Ultra\tools\w1-verify.ps1 -Worktree C:\WorkSpace\Z63-Ultra\w1-verify-acceptance-20261219
```

结果：`ok=true`，6 步全部 `pass`；宿主 `Ran 226 tests` / `OK (skipped=4)`；`wlm_built=15`；QEMU `phase=4 result=0 worker_count=3 stage=8`，`lock_removed=true`；BOOT SHA-256 `ecbb80263149f634dbf0208bfc44d7164d825737828386fabc68f0e4190f3541`，Port SHA-256 `29a515ddef95aeb24a4433b1f028225106653b48869c0b6aaa300db76520ec59`。通过后大体积 QEMU 临时文件已清理，只保留 `result.json`、`qemu.err.log` 与各步日志（约 6 MB）。

## 夹具与边界

- 字体 `ZH_CN.HIF` 不入库：默认取 `C:\WorkSpace\Z63-Ultra\out\c201-integrated-20261219\FENESTRA\FONTS\ZH_CN.HIF`（或工作树内同名产物），也可用 `-Hif` / `FENESTRA_W1_HIF` 覆盖。
- 固定夹具：`C:\Users\Jxcz2\orca\workspaces\Z63-Ultra\qemu-parity-sim\fixtures\fenestra-c201\`；固定 QEMU：`C:\WorkSpace\qemu-z63-wt-parity\build\qemu-system-aarch64.exe`。
- 脚本拒绝 `E:\` 路径，不读写实体卡、不写 Flash/NVM、不 push；QEMU 仅操作 `<Worktree>\build\w1-verify\qemu\` 下的私有虚拟盘与 NOR 副本。
