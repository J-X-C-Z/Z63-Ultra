# Fenestra 卡包编译与写卡

`make-card-pkg.ps1` 在一条命令内编译 `card-core`、`card-port`、14 个本地化 WLM 和 `debug_bridge`（共 15 个 WLM），再组装卡包。它不运行 host 测试、`check_zh_ui` 或 QEMU，也不触碰 Flash/NVM。

## 生成卡包

在任意目录执行：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\WorkSpace\Z63-Ultra\tools\make-card-pkg.ps1 `
  -Worktree C:\path\to\worktree
```

可选参数：

```powershell
-Out C:\path\to\package   # 默认 <Worktree>\out\card-pkg
-Luts C:\path\to\cubes    # 复制到 FENESTRA\LUTS\
-j 16                     # 并行编译数，默认 CPU 核数
```

脚本沿用 `w1-verify.ps1` 的 Python 3.12、`C:\msys64\mingw64\bin` PATH 和 `eg.bi` 环境：Python、clang、ld.lld、LLVM 工具在 `PATH` 前，`FENESTRA_Z63_ORIGINAL` / `Z63_STOCK_EG_201` / `Z63_STOCK_EG` 指向：

```text
C:\Users\Jxcz2\orca\workspaces\Z63-Ultra\qemu-parity-sim\fixtures\fenestra-c201\eg.bi
```

字体按 `w1-verify.ps1` 的顺序查找，也可用环境变量 `FENESTRA_W1_HIF` 指定 `ZH_CN.HIF`。

生成的卡包结构：

```text
<Out>\
  FENESTRA\
    BOOT.BIN
    PORTS\P_236BBD.BIN
    15 个 *.wlm 和对应 *.manifest.json
    FONTS\ZH_CN.HIF
    LUTS\...              # 仅传入 -Luts 时
  FEATURES.txt             # 30 个条目，状态为 default-on / default-off / hidden
  SHA256SUMS.txt           # 相对路径、SHA-256，标准 sha256sum 格式
```

`FEATURES.txt` 直接从 `<Worktree>\core\extension_gate\z63_feature_catalog.c` 解析；带 `Z63_EXT_FLAG_HIDDEN` 记为 `hidden`（隐藏），否则带 `Z63_EXT_FLAG_DEFAULT_OFF` 记为 `default-off`（默认关），其余按 extension gate 注册逻辑记为 `default-on`（默认开）。

## 增量编译

缓存位于 `<Worktree>\build\card-pkg`。脚本用源码、构建脚本和工具链的内容/版本指纹判断 `core`、`port`、15 个 WLM 是否需要重建；命中时直接复用，未命中只重建对应组件，不删除整个 `build` 目录。首次全量编译目标 5 分钟内，无改动或小改动目标 1 分钟内。

`card-core` 和 `card-port` 的 C/汇编对象编译，以及 14 个 WLM 的模块编译均使用 `-j`（默认 `[Environment]::ProcessorCount`）。

## 写入卡

`write-card.ps1` 只接受包内的 `FENESTRA` 目录，目标限定为驱动器根的 `FENESTRA`：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\WorkSpace\Z63-Ultra\tools\write-card.ps1 `
  -Pkg C:\path\to\package\FENESTRA -Drive E:
```

先加 `-WhatIf` 只查看将替换多少文件，不写入：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File C:\WorkSpace\Z63-Ultra\tools\write-card.ps1 `
  -Pkg C:\path\to\package\FENESTRA -Drive E: -WhatIf
```

写入规则：

- 仅覆盖 `-Pkg` 中存在的对应文件；不删除卡上 `FENESTRA\` 里多出的文件，也不触碰 `FENESTRA\` 以外的任何文件。
- 写入前把每个会被覆盖的现有文件备份到 `<repo>\out\backup-<时间>\FENESTRA\...`，并校验备份哈希。
- 写入后调用 Win32 `FlushFileBuffers` 刷新整个卷，再逐文件比对源文件与卡上文件的 SHA-256；任何不一致都报错。
- 不格式化、不写 Flash、不写 NVM。卷刷新通常需要管理员权限，失败会直接报错而不是静默跳过。
