# Z63-Ultra

面向 Nikon Z6III **C2.01** 的实验性 NLoader 插件。源码覆盖陀螺仪与 IBIS 导出、视频编码和监看、连拍与画质、拍摄预设、主体识别模型切换，以及实验性的 HIF 字体加载。

本仓库只公开源码、稳定文档与进度数据，不发布固件镜像、安装插件二进制、密钥或私有素材。公开远端当前只有 `main` 与 `v0.1.0-c201` 标签；未发布的开发成果按本地分支标明，不冒充已合入或已上机验证。

## 三个入口

| 入口 | 内容 | 使用说明 |
|---|---|---|
| **① [参考仓库清单](docs/reference-repositories.md)** | 从固件分析资料索引提取并核对的 GitHub 参考仓库、用途与许可证/来源 | 只提供链接，不搬运上游代码、模型或固件；各上游许可证以仓库文件为准。 |
| **② [Z63 相关仓库开发状态](docs/STATUS.md)** | 逐项列出仓库、分支、提交、适用机型/固件、已验证层级与待办 | 网站可直接读取 [data/status.json](data/status.json)；严格区分已提交、待整合、QEMU 已验与真机未验。 |
| **③ [Any Z Cam 插件安装教程](docs/installation-anyzcam.md)** | 基于 Fenestra v1.0 公开文档的安装、停止条件与恢复提示 | 仅覆盖公开支持的 Nikon ZR C1.10 与 Z9 C5.32；未验证实验构建不提供安装指引。 |

### 当前开发状态速览

| 仓库 / 分支 @ 提交 | 机型 / 固件 | 提交与整合 | 已验证层级 | 待办 |
|---|---|---|---|---|
| `J-X-C-Z/Z63-Ultra` · `main@b18b061` | Z6III / C2.01 | 已提交（公开） | 离线：宿主测试与静态校验；QEMU：仅早期载荷；真机未验 | 实体机菜单、录制、字体与成片验收 |
| `Z63-Ultra` · 本地 `J-X-C-Z/feat-z6iii-c201-native@c892da7` | Z6III / C2.01 | 已提交（本地），待整合 | 离线：宿主单测；QEMU / 真机未验 | 接入 Port，验证原生菜单与字体 |
| Fenestra C2.01 takeover · 本地 `takeover/c201-full-route-20261217@458c48c` | Z6III / C2.01 | 已提交（本地），待整合 | 离线：宿主与静态前像；QEMU：旧基线部分，调试桥未验；真机未验 | 调试桥 QEMU、真实 USB/PTP/菜单验收与合入审核 |
| Fenestra C2.01 14-WLM · 本地 `sprint/all-wlm-qemu-1216@05d1881` | Z6III / C2.01 | 已提交（本地），待整合 | 离线：宿主回归；QEMU：14 项 PASS*（EL0、UI 描述符、Provider 读回、卡配置冷启）；真机未验 | 真实菜单像素、录像成片、传感器与硬件验收 |
| Fenestra RAW NVM 修复 · 本地 `fix/z63-nvm-raw-schema-gate@ea66dcb` | Z6III / C2.01 | 已提交（本地），待整合 | 离线：133 通过 / 4 跳过；QEMU 未复验；真机未验 | RAW 保存与冷启 QEMU 回归、实体机关机保存 |
| HDR / NEF / G11 实验线 · 本地 `ds-native-capture/ex-capture-eb0144d@406ebe4` | Z6III / C2.01 | 已提交（本地），待整合 | 离线：NEF 12/12 与 HDR 宿主；QEMU：HDR 部分；G11 无写路由；真机未验 | 同帧 EX 完成回执、NEF Port、G11 写者与缓冲生命周期 |
| 旧真机候选 `2986507` · 本地审阅归档 | Z6III / C2.01 | 已提交（旧树），审阅归档 | QEMU 部分；真机未验且因色彩键问题暂停上机 | 修正语义后重出候选，先满足已验证 Loader 前提 |
| `Z-Firmware-Analysis` · 参考索引 `origin/main@ac70200` | 多机型 EXPEED 7 | 参考资料，不并入本仓库 | 离线文档与静态调研；不继承 QEMU / 真机结论 | 继续提供分析证据；本地未提交探针另行审阅 |

完整条目、验证边界与计划见 [docs/STATUS.md](docs/STATUS.md)；逐项机器可读数据见 [data/status.json](data/status.json)。路线图背景见 [ROADMAP.md](ROADMAP.md)。

---

## 架构与实现

采用 **「核心逻辑（`core/`）与加载器适配层（`adapters/`）解耦」** 的架构：
- **统一平台抽象**：通过 `include/z63_platform.h`（`z63_platform_t`、`z63_mem_io_t` 与 `Z63_CAP_*` 能力位）隔离具体加载器接口。
- **NLoader ABI**：所有 `.NLB` 声明 `min_abi: 5`、`abi_version: 5`，运行时按 `api->abi` 探测扩展能力并降级：
  - **UI 层**：优先使用 ABI 6 原生开关列表 `ui_rows`（支持 `NLR_ROW_SWITCH` / `NLR_ROW_ON` 与光标保持），旧版 ABI 5 或 `-NLR_API_ENOSYS` 时自动降级为 `ui_list` + `[ON] / [OFF] / [--]` 前缀；出错时若具备 ABI 6 `ui_caution` 则弹窗提示。
  - **采样循环**：ABI 7+ 走 `queue_wait` + `timer_start`，ABI 5/6 自动降级为 `input_poll` + `sleep_ms`。
- **后续扩展（Fenestra `.wlm`）**：`core/` 模块不直接依赖 `nlr.h`，后续在 `adapters/fenestra/` 实现 `z63_platform_t` 映射即可复用到 `.wlm`。

> 完整功能统计、来源区分（自研 / `z63patch` 集成 / `Z-Firmware-Analysis` 储备）与兼容矩阵见 [FEATURES.md](FEATURES.md)。

---

## 目录结构

| 目录 / 文件 | 说明 |
|---|---|
| `include/z63_fw_addrs.h` | Z6III **C2.01** 固件虚拟地址宏、W2 零洞分配与 UI 编码开关（`Z63_FW_VERSION`、`Z63_UI_ZH`） |
| `include/z63_a64_emit.h` | 纯整数 AArch64 机器码发射、分支回填与 W2 zero-cave 原位验证辅助函数 |
| `include/z63_platform.h` | 与加载器无关的平台抽象（`z63_platform_t`、`z63_mem_io_t`、`Z63_CAP_*`） |
| `core/gyro_gcsv/` | 陀螺仪 + IBIS/VR 采样环形缓冲与 Gyroflow `.gcsv` / 诊断 `.csv` 格式化 |
| `core/quality_unlock/` | 解锁拍摄菜单、次级菜单与 `i` 菜单 20 处图像品质控制点（`0x06000502` 原位切换 `mov w0, wzr`） |
| `core/r3d_ne/` | 机内直出 R3D NE（`.R3D`）25 槽入口 + W2 零洞（`0x416F0000`）9 段 stub 与 `NR3D` 模板 |
| `core/h265_log3g10/` | 独立版 H.265 Log3G10 + 229 点 Q15 曲线 + `RWGLOG3G10`/`colr`（W2 零洞 `0x416F1000`） |
| `core/nraw_codec_tiers/` | N-RAW 40/50/60/70/25 高码率扩展（配方 B）因子与码率行动态合成（W2 零洞 `0x416F2000`） |
| `core/nraw_crop/` | N-RAW 安全一阶段数字裁切（`<= 传感器描述符`、16px 对齐，`2.39:1 / 1.85:1 / 4:3 / 1:1`，W2 零洞 `0x416F3000`） |
| `core/osd_overlay/` | LiveView 显示表面实时叠加：构图亮线框、中心十字准星与 ARRI IRE 伪色 256×4B LUT（W2 零洞 `0x416F4000`） |
| `core/peaking_unlock/` | 对焦峰值菜单解锁（`0x405168BC`/`0x405168C8` 原厂字校验与 `mov w0,#1; ret` 原位切换） |
| `core/shooting_presets/` | 优化校准（`0x05000590`）与白平衡模式/子档（`0x07000510`/`0x07000528`）快捷预设切换 |
| `core/z63patch_c201/` | `z63patch` `s7-all2`（G1–G13）C2.01 载荷控制引擎：流式装入 `Z63P201.BIN` 至 W2 零洞、`Z63P.CFG` 编解码、激活 / 退场 / 同开机二次 re-arm |
| `adapters/nloader/` | NLoader 统一适配层（`nloader_adapter.c`、`nlr_z63p_bridge.{h,c}`、`z63patch_auto.c`、`z63ultra.json`、`z63pauto.json`、`build.sh`） |
| `core/zh_font/`、`adapters/nloader_zhfont/` | 实验性 HIF 字体加载、恢复及独立 `ZHFONT.NLB` 适配层 |
| `adapters/fenestra/` | Fenestra `.wlm` 预留适配层 |
| `tools/` | `build_z63patch_payload.py`（从 `z63patch` 与原厂 C2.01 EG 只读重定位并打包 `Z63P201.BIN`，生成 `z63patch_c201_layout.h`）、`c201_utf8_shim.c`（中文菜单 UTF-8 垫片） |
| `scripts/build_all.ps1` | Windows 一键生成/校验载荷 + 宿主机单测 + 单目录 `.NLB` 产物与头/`MANIFEST` 校验脚本 |
| `tests/` | 宿主机单元测试：`test_gcsv.c`、`test_z63patch_c201.c`、`test_tier2_modules.c`、`test_p1_modules.c`、`test_ipu_models.c` |

---

## 构建产物（Z6III C2.01，统一交付至 `out/nloader_c201/`）

| 目标产物 | 清单 / 类型 | 包含模块与说明 |
|---|---|---|
| `out/nloader_c201/Z63ULTRA.NLB` | `z63ultra` / `foreground` | 视频编码、监看、连拍预拍、拍摄预设、Gyro+IBIS 导出与载荷控制（日志 `Z63STAT.TXT`） |
| `out/nloader_c201/Z63PAUTO.NLB` | `z63pauto` / `resource_extension` | 零 `.data`/`.bss`/重定位开机自启扩展，随 NLoader 初始化自动装入并激活已保存配置（结果写入 `api->log` 与 `APPS/Z63PAUTO.LOG`） |
| `out/nloader_c201/Z63P201.BIN` | `Z63PBIN1` 分段载荷容器 | 当前复现版本为 38 个分片、353 条记录，容器大小 264,608 B |
| `out/nloader_c201/MANIFEST` | NLoader 清单 | 已自动合并 `z63ultra` 与 `z63pauto` 条目 |
| `out/nloader_zhfont/ZHFONT.NLB` | `zhfont` / `foreground` | 独立的实验性字体加载工具 |

---

## 构建与测试

### 一键测试与全量打包（Windows PowerShell）

完整构建需要 MSYS2 Bash、支持 AArch64 的 Clang、Python 3、NLoader SDK 和已构建的 `nloader` CLI。默认从 `../NLoader` 查找 SDK 和 CLI，可通过 `NLOADER`、`SDK`、`NLOADER_CLI` 环境变量指定。已用 NLoader `27ba61ca6570fdbfa7ecfb8cd3c3ea3a8e991d40` 验证构建，该依赖目前需要上游仓库访问权限。

首次构建时，使用 [z63patch v0.2.1-c201](https://github.com/RdWing/z63patch/tree/v0.2.1-c201)（`9ccef1092237865dd7c9237cfd51b9210c7da987`）与从原厂 C2.01 包解出的 `eg2010_0201i0.bi` 生成本地载荷：

```powershell
powershell -ExecutionPolicy Bypass -File scripts\build_all.ps1 `
  -Z63PatchDir <path\to\z63patch> `
  -EgPath <path\to\eg2010_0201i0.bi>
```

脚本会自动执行：
1. 若指定了 `-Z63PatchDir` 与 `-EgPath`（或对应环境变量），调用 `tools/build_z63patch_payload.py` 只读生成 `Z63P201.BIN` 与 `core/z63patch_c201/z63patch_c201_layout.h`。
2. 以 `-Wall -Wextra -Werror -O2` 编译并运行全部宿主机单元测试（`test_gcsv`、`test_z63patch_c201`、`test_tier2_modules`、`test_p1_modules`、`test_ipu_models`）。
3. 调用 MSYS2 bash 编译生成 `out/nloader_c201/Z63ULTRA.NLB`、`out/nloader_c201/Z63PAUTO.NLB` 与合并 `MANIFEST`。
4. 校验主插件和自启模块的 `.NLB` 二进制头、`MANIFEST` 与 `Z63P201.BIN`。

本地已有与布局头匹配的 `out/nloader_c201/Z63P201.BIN` 时，可以省略载荷生成参数。

### 单独构建（MSYS2 / Linux Shell）

```sh
# 统一构建 C2.01 版 Z63ULTRA.NLB + Z63PAUTO.NLB（默认向上级目录查找 ../NLoader，或通过 NLOADER=... 指定）
sh adapters/nloader/build.sh
sh adapters/nloader_zhfont/build.sh
```

字体工具依赖 `fonttools`，使用有权使用的输入字体和自行解包的原厂 EG。卡上文件路径由加载器根目录下的 `FONTS/ZH_CN.HIF` 指定。

```sh
python tools/ttf2hif.py --ttf path/to/font.ttf --eg path/to/eg2010_0201i0.bi
```

---

## 部署与安全边界

1. **无需额外刷写 `z63patch` NOR 固件，与 NLoader 零地址冲突**：
   - 运行插件需要已有可用的 C2.01 NLoader 环境。C2.01 NLoader 的安装和恢复仍以其上游验证状态为准。
   - `Z63P201.BIN` 的代码、资产、派生表与 install table 全部重定位至 C2.01 固件 W2 DRAM 拷贝全零洞 `0x41680000..0x416E0140`（`REBASE_DELTA = +0x014E0000`），运行时通过 NLoader `code_patch` 原子写入，不接触 `0x401A0000..0x401FFFFF`。
2. **存储卡文件清单（直接从 `out/nloader_c201/` 复制到卡内 `B:\NLOADER\` 下）**：
   - `APPS/Z63ULTRA.NLB`：统一前景控制程序（主菜单 + 3 个功能域二级子菜单）；
   - `APPS/Z63P201.BIN`（也支持回退置于 `B:\NLOADER\Z63P201.BIN`）：`z63patch` 重定位运行载荷容器；
   - `APPS/Z63PAUTO.NLB`（可选）：开机自动装载并激活已保存配置的 `resource_extension`；
   - `MANIFEST`：合并 `out/nloader_c201/MANIFEST` 中的 `z63ultra` / `z63pauto` 条目；
   - `ENABLED`：若使用开机自启，在其中加入一行 `z63pauto`。
3. **运行时控制与保护流程（按摄影功能域分级菜单操作）**：
   - 主菜单顶部行 0 实时展示 `z63patch` 运行状态，单屏 9 行提供 4 个功能域二级入口：**「视频录制与编码 >」**（`G4` ProRes、`G5` H.265 码率、`G6` N-RAW 画质、`G10` OpenGate 3:2，以及原生即时直补 **「R3D NE 直出 (.R3D) [即时]」**、**「N-RAW 高码率扩展 >」** 与 **「N-RAW 数字裁切 >」** 子菜单）、**「Log、监看与画质修复 >」**（`G7-9` 变形宽屏+Log监看、`G12` N-Log 高感降噪、`G13` 黑电平闪烁修复，以及原生即时直补 **「独立 H.265 Log3G10 [即时]」**、**「实时构图框线 >」**、**「IRE 伪色监看 [即时]」** 与 **「对焦峰值菜单解锁 [即时]」**）、**「连拍与 RAW 预拍摄 >」**（`G11` RAW 预拍摄落盘与 `i` 菜单/全档画质解锁）与 **「拍摄预设快捷切换 >」**（PC / WB 模式与子档快捷预设），一级直达「陀螺仪+减震导出 (GCSV)」、开机自启开关（保存至 `APPS/Z63P.CFG`，16 B 含 CRC-32）、激活与恢复原厂；
   - 选择 **「应用已选功能(装载激活)」** 时会校验目标 W2 零洞、分片和整段 CRC-32，再请求实时取景中的固件路径激活载荷。
   - 选择 **「安全关闭并恢复原厂」**：同步恢复原厂图像品质限制、`N-RAW` 码率扩展、`N-RAW` 数字裁切、`R3D NE`、`H.265 Log3G10`、`LiveView` 叠加与对焦峰值菜单限制（均撤回原厂指令并清零对应 W2 零洞 `0x416F0000..0x416F5000`），同时对 `z63patch` 执行安全退场（`GUARD` 阶段即时回退原厂 `HOOK` `0x9400004D`，已 `LIVE` 则下发 `CTRL.cmd = 2` 经 `DRAINING -> RESTORING -> STOCK` 优雅还原，并在同一次开机内保留经指纹校验的状态堆页以支持二次 re-arm）；
   - `core/gyro_gcsv`、`core/quality_unlock`、`core/r3d_ne`、`core/h265_log3g10`、`core/nraw_codec_tiers`、`core/nraw_crop`、`core/osd_overlay`、`core/peaking_unlock` 与 `core/shooting_presets` 均为原生运行时能力，**不依赖** `Z63P201.BIN`（W2 零洞模块各自占用 `0x416F0000..0x416F5000`，与 `z63patch` `0x41680000..0x416E0140` 完全错开，并为后续 `CEVA #1` 保留 `>= 0x416F8000` 空间）。

---

## 当前验证状态与边界

1. **宿主机单元测试（5 组套全通）**：`test_gcsv`、`test_z63patch_c201`（覆盖依赖图、CRC 配置编解码、NLoader `0x401A0000` 占位防误判、W2 占洞拒绝、损坏 chunk 拒绝、7 字节分片流式装入与幂等，以及 `ARM -> 早停 DISARM -> re-ARM -> LIVE -> DISARM -> STOCK -> 二次 re-ARM` 完整状态机）、`test_tier2_modules`（覆盖 `r3d_ne`、`h265_log3g10`、`nraw_codec_tiers` 并发启用、独立撤回及错字安全拒绝）、`test_p1_modules`（覆盖 `peaking_unlock`、`quality_unlock` 20 处 UI/`i` 菜单位点、`nraw_crop`、`osd_overlay`、`shooting_presets` 并发启用、全撤销、错字拒绝及与 `nraw_codec_tiers` 叠加）与 `test_ipu_models`。
   - 同时以原厂 C2.01 `eg2010_0201i0.bi`（88,830,367 B）副本配合 Capstone 完成全原生 W2 零洞 / 原位模块的 emitted AArch64 指令反汇编校验与逐字节 `OFF -> ARMED -> STOCK` 复原验证。
2. **构建期静态校验**：当前载荷的 `build_id=0x5D69499401EE523E`、`crc32=0x5E4A1CE5`，共 38 个互不重叠的分片。`build_all.ps1` 校验主插件 `data=0`、自启模块 `data=0, bss=0, reloc=0` 及两者的清单和 ABI 声明。
3. **早期载荷的 QEMU Z6III C2.01（`nikon-z63`）隔离记录**：
   - 将 `Z63P201.BIN` 37 分片 + `CTRL` + `HOOK->GUARD` 注入 C2.01 `eg2010_0201i0.bi` 副本后可正常引导并稳定运行不崩溃。
   - `-d exec` 指令追踪实测确认重定位执行链在 Cortex-A53 上真实闭环运行：`0x4032768c (HOOK) -> 0x416e0000 (GUARD) -> 0x41680000 (z63_entry) -> 0x403277c0 (stock_poll) -> 0x41680010 (step)`。
   - 页表实测确认 W2 零洞位于 `L2[11] = 0x0000000a170007cd`（DRAM 与别名 `0x0e170e00f0` 成立）；由于 QEMU 缺少实机 `loader_0x40000000-0x40160000.bin` 且 `WAKE_FLAG=1`，初始 `L2[1..5]` 停在 NOR 映射 `0x402007cd`，`gate.c` 的 `code_alias(HOOK)` 主动拦截写入以保护 NOR。
   - 使用 GDB RSP 写入 `L2[1..5]`（`0x0a15c007cd..0x0a164007cd`）模拟实机 loader 的 W1 映射后，`ANCHOR @ 0x416e00f0` 实测写入 `magic=0x5a41`、状态跃迁至 `S_OBSERVE (1)`、`reason=0`（零页表/CRC/表校验错误），`ANCHOR+8` 计数器在 2 秒内自 `0x2382a049` 递增至 `0x266809c3`；因模拟环境尚未进入取景/录影管线（`PIPELINE_STATE=0`），`step()` 合法保持 `S_OBSERVE` 等待画面就绪。
4. **待真机验证范围**：**尚未在实体 Nikon Z6III（C2.01 + NLoader + SD 卡）上完成真实菜单触发与 `LIVE` 实拍/录影实测**。

---

## 版权与开源许可边界

- `Z63P201.BIN` 生成时使用 RdWing 的 `z63patch` 状态机和功能组。本项目的构建脚本在本地生成 W2 重定位及菜单适配。上游许可和第三方致谢见 [z63patch NOTICE](https://github.com/RdWing/z63patch/blob/v0.2.1-c201/NOTICE.md)。
- NLoader SDK 和 CLI 的条款见其上游许可。IPU 模型工具使用 [YCX81/expeed7-models](https://github.com/YCX81/expeed7-models) 提供的文件。固件、第三方模型、字体与生成的二进制均由使用者在本地准备。
- 仓库可公开浏览。项目自有源码当前尚未声明通用开源许可证。
