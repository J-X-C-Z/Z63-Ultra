# Z63-Ultra 功能全景清单与版本兼容矩阵（Z6III C2.01）

本文档汇总 **Z63-Ultra**（聚焦 **Nikon Z6III C2.01**）当前已实现的 `.NLB` 功能、来自 `z63patch` 的集成功能（已单独标注）以及来自 `Z-Firmware-Analysis` 逆向仓库的储备功能与远期候选池。

> **状态与来源标注约定**：
> - 🏷️ **`[Z63-Ultra 自研]`**：本仓库自研、无加载器依赖的 `core/` 模块
> - 🏷️ **`[z63patch 集成]`**：源自 `RdWing/z63patch`（`s7-all2`），已封装进 `core/z63patch_c201/` + `Z63P201.BIN`（运行时装入 C2.01 W2 DRAM 拷贝零洞，无需额外刷 NOR）
> - 🏷️ **`[z63patch + Z63-Ultra 重合/互补]`**：两方均有独立实现或逆向互补
> - 🏷️ **`[Z-Firmware-Analysis 储备]`**：已在逆向仓完成原型或 Hook 定位，待迁入 `Z63-Ultra/core/`
> - 🏷️ **`[z63patch 调研池]`**：`z63patch` 规划中的未来调研项

---

## 一、总览统计

| 阶段分类 | 去重数量 | 构成说明 |
|---|---:|---|
| **1. 已编入 `Z63-Ultra` `.NLB` 落地功能** | **19 项** | 原生 `core/` **10 项**（Gyro `.gcsv`、RAW 预拍门控、R3D NE、独立 H.265 Log3G10、N-RAW 40/50/60/70/25 配方 B、对焦峰值菜单解锁、N-RAW 一阶段数字裁切、LiveView 亮线框/准星/IRE 伪色叠加、PC/WB 拍摄预设切换、EXPEED 7 IPU AI 主体识别模型热切换）+ `z63patch` 集成 **10 个功能组 G4–G13**（含 `G1/G2/G3` 自动联动，#2 与 G11 去重） |
| **2. 第二梯队一阶段已落地 / 深化缺口跟踪** | **（归入已落地，余 3 项深化）** | #15/#16/#17 一阶段均已编入 `.NLB` 落地；剩余待硬件/静态补齐深化项：N-RAW 非 16:9 写入式 SNOR 传感器窗口、波形图/电子防抖菜单互斥锁、WB Shift AB/GM setter 与 Fn 绑定键 |
| **3. 第三梯队大工程专项** | **4 项** | #18 BLE 无线时间码同步 + **#19/#20/#21 CEVA #1 DSP 三合一移植专项**（Dehaze 36 / 3D LUT `.cube` 37-38 / FilmGrain 39-40）；原 #22 LiveView 显示表面叠加底座已一阶段落地 |
| **4. 缺硬件/运行期闭环或属大工程（挂起/远期）** | **7 项** | Vslc 轻量黑平衡、肩屏 TopLCD、双原生 ISO/+1 EV、32-bit float `lpcm`、LTC 时码、OZO Audio、自动拍摄 5 预设 |
| **有效核心功能池合计** | **28 项** | （注：#2「独立 H.265 Log3G10」与 `z63patch` G8 在曲线目标上属同域替代关系，去重总计仍为 **28 项**） |
| **已静态证伪 / 路线排除** | **3 + 2 项** | 3 项静态证伪 + 2 项路线明确不投入 |
| **远期调研 / 创意候选池** | **30 项** | `Z-Firmware-Analysis` 对标六大厂商净增 **20 项** + `z63patch` 额外调研项 **10 项** |

---

## 二、版本与加载器兼容矩阵

| 目标程序 / 适配层 | 固件版本 | 加载器与 ABI 要求 | UI / 运行时适配策略 | 载荷交付与运行前提 |
|---|---|---|---|---|
| `out/nloader_c201/Z63ULTRA.NLB` | **Z6III C2.01** | NLoader **ABI 5–9**（声明 `min_abi=5, abi_version=5`） | 默认中文 UTF-8（支持 `-DZ63_UI_ZH=0` 切换英文）；ABI 6+ 用 `ui_rows`（11 行主菜单 + 视频编码 / Log 监看与画质 / 连拍预拍 / 拍摄预设 / AI 主体识别模型等二级页及裁切/框线三级页），ABI 5 降级 `ui_list`；ABI 7+ 用 `queue_wait`，ABI 5/6 降级 `input_poll` + `ui_caution` | 原生 10 项核心能力**不依赖 `Z63P201.BIN`**（占 W2 零洞 `0x416F0000..0x416F5000` 及 IPU DRAM 模型池）；IPU AI 模型需在卡目录放置 `NLOADER/MODELS/PCNNP*.BIN`；`z63patch` 功能组运行时流式装入 `APPS/Z63P201.BIN` 至 W2 零洞（`0x41680000..0x416E0140`），支持 `Z63P.CFG` 持久化、激活 / 安全恢复原厂 |
| `out/nloader_c201/Z63PAUTO.NLB` | **Z6III C2.01** | NLoader **ABI 5+**（`resource_extension`，`data=0, bss=0, reloc=0`） | 无界面自启扩展：读取 `APPS/Z63P.CFG`（当 `autoload=1`），装入 `Z63P201.BIN` 并触发 `CTRL(ARM)`（日志写 trace ring + `APPS/Z63PAUTO.LOG`） | 需在 `ENABLED` 中启用 `z63pauto`、卡内存在 `Z63P.CFG` 与 `Z63P201.BIN` |
| `adapters/fenestra/`（预留） | **Z6III C2.01** | Fenestra `.wlm` | 后续实现 `z63_platform_t` 映射即可直接复用 `core/` | 视模块而定 |

---

## 三、已编入 `.NLB` 落地的功能（共 19 项，Z6III C2.01）

### 1. 原生核心模块（`Z63-Ultra` `core/`，不依赖 `Z63P201.BIN`）

| # | 功能 | 来源标注 | 源码模块 | 目标固件 | 核心能力与现状 |
|---:|---|---|---|:---:|---|
| 1 | **陀螺仪 + IBIS/VR 实时导出（`.gcsv` + `.csv`）** | 🏷️ `[Z63-Ultra 自研]` | `core/gyro_gcsv/` | C2.01 | Hook `Z63_VA_EVR_MSG10` 捕获 `e-VR +0x1210` 12 B（6×`int16`）与状态字段，经 512 槽环形缓冲写出 `Z63ULTRA.GCSV`（Gyroflow）与 `Z63IBIS.CSV`。 |
| #2 归并 | **高速连拍 RAW 预拍摄（`.NEF`）解锁** | 🏷️ `[z63patch 集成]` | `G11` + `core/quality_unlock/` | C2.01 | **`z63patch G11`**：C15/C30 按 `0x06000502` 写出 `.NEF` / `RAW+JPEG`；配合 **`quality_unlock`** 解锁拍摄菜单、次级菜单与 **`i` 菜单**共 20 处图像品质控制点（支持 C15–C120 UI 自由选档）。已删除旧版 7 槽门控 `raw_precapture`。 |
| 12 | **机内直出 R3D NE（`.R3D`）** | 🏷️ `[Z-Firmware-Analysis -> Z63-Ultra 原生]` | `core/r3d_ne/` | C2.01 | 在 W2 零洞 `0x416F0000..0x416F0400` 部署 9 段 ARM64 stub、`NR3D` `0x56` B 模板与 8 项名称表，切换 25 处入口（与 `z63patch` 零地址冲突），TENC `fmt==6` 回到 `0x40E99374` 以便与 N-RAW 高码率组合启用，支持一键关闭并逐字节复原；菜单静态枚举与 R3D 码流实机兼容性仍待真机实录验证。 |
| 13 | **独立版 H.265 Log3G10 + 229 点曲线** | 🏷️ `[Z-Firmware-Analysis -> Z63-Ultra 原生]` | `core/h265_log3g10/` | C2.01 | 在 W2 零洞 `0x416F1000..0x416F1800` 部署 8 段 stub、`RWGLOG3G10`（`0x8003`/PC `502`）模板与 229 点 Q15 Log3G10 LUT（SHA-256 `eead1a55...`），写入六槽 1D 曲线与 `colr/nclc (2/2/2)` 盒（10 处入口与 `z63patch` 零地址冲突），适合不安装 `z63patch G8` 的轻量化路径；RWG 3×3 矩阵与真机编码待后续补齐/实测。 |
| 14 | **N-RAW 40/50/60/70/25 高码率扩展（配方 B）** | 🏷️ `[Z-Firmware-Analysis -> Z63-Ultra 原生]` | `core/nraw_codec_tiers/` | C2.01 | 在 W2 零洞 `0x416F2000..0x416F2400` 部署因子与码率合成 stub：Hook `0x40E99378`（N-RAW `fmt==6`）与 `0x40D2225C`（动态按 `norm + (high - norm)*(factor-15)/15` 重算剩余时间码率行），支持 `Stock`、`40/25`、`50/25`、`60/30 [实验]`、`70/30 [实验]`、`25/15 [紧凑]`，可与 R3D NE 共存（`60/70` 超过 6K30 原厂 3.786G 行标为实验档）。 |
| 15 | **N-RAW 安全一阶段数字裁切（2.39:1 / 1.85:1 / 4:3 / 1:1）** | 🏷️ `[Z-Firmware-Analysis -> Z63-Ultra 原生]` | `core/nraw_crop/` | C2.01 | Hook `0x40D22258`（`Z63_VA_NRAW_ROW_STP`）跳转 W2 零洞 `0x416F3000..0x416F3400`，在原厂传感器描述符宽高上限内按 16px 对齐（且高×宽对称收敛）下发安全帧宽/帧高，**绝不写 SNOR**，可与 `nraw_codec_tiers` 共享链路无缝叠加；非 16:9 真传感器窗口写卡仍待 SNOR 闭环后做二阶段扩展。 |
| 16 | **对焦峰值菜单解锁（一阶段）** | 🏷️ `[Z-Firmware-Analysis -> Z63-Ultra 原生]` | `core/peaking_unlock/` | C2.01 | 经原厂字校验后，将 C2.01 `0x405168BC`（`Z63_VA_PEAKING_SHOW_W1`）与 `0x405168C8`（`Z63_VA_PEAKING_EN_W1`）从原厂 `mov w1, wzr`（`0x2A1F03E1`）原地改写为 `mov w1, #1`（`0x52800021`）以强制释放对焦峰值菜单显隐与使能限制，不写 SNOR，支持一键逐字节还原；波形图与电子防抖菜单互斥锁仍待后续独立定位。 |
| 17 | **拍摄预设快捷切换（PC / WB 一阶段）** | 🏷️ `[Z-Firmware-Analysis -> Z63-Ultra 原生]` | `core/shooting_presets/` | C2.01 | 经 C2.01 跳转原语 `0x403FFCD0`/`0x403FFCD4` 校验后直调 C2.01 跳转原语 `0x403FFCD0`（-> `0x410DF0BC`）/ `0x403FFCD4`（-> `0x410DF3D0`），实时读写优化校准（`0x05000590`）、WB 模式（`0x07000510`）与 WB 子档/色温（`0x07000528`），内置**人像日光 / 阴天柔光 / 室内钨丝 / 手动色温** 4 组一键预设；AB/GM 微调 setter 与自定义 Fn 按键绑定待二阶段补齐。 |
| 22 | **LiveView 实时构图框线、十字准星与 ARRI IRE 伪色叠加** | 🏷️ `[Z-Firmware-Analysis -> Z63-Ultra 原生]` | `core/osd_overlay/` | C2.01 | Hook `0x40E7AA14 -> 0x40CD94C4`（仅拦截 LiveView 显示表面提交，不改动录影/回放流）并在 W2 零洞 `0x416F4000..0x416F5000` 部署实时像素扫描与 256×4B（1024 B）IRE 伪色 LUT，支持 8-bit（`pack_mode==0`）NV12/NV16 表面（非 8-bit 或异常地址自动安全透传），覆盖 `0x0A00000000..0x0A3FFFFFFF` 与 `0x0840000000..0x08BFFFFFFF` 双 DRAM 窗口，提供 `2.39:1 / 1.85:1 / 4:3 / 1:1 / 9:16` 亮线框、中心十字准星、IRE 伪色与 `0x40CAB55C` D-cache 刷出，支持独立关闭还原。 |
| 30 | **EXPEED 7 IPU AI 主体识别优化模型热切换** | 🏷️ `[YCX81/expeed7-models -> Z63-Ultra 原生]` | `core/ipu_models/` | C2.01 | 动态解析 C2.01 IPU 运行时可写 19 MiB DRAM 模型池（`0x0A02FC43F0`/`0x0A02FC4470`/`0x0A02FC4478`，不修改只读 ROM 段），经 `Z8M1` 头/全载荷 IEEE CRC32 两遍校验后在 `MTX_IPUSVC`（`0x0A02FC16C0`）互斥锁与 `0x40D322DC` D-Cache 刷出保护下，从卡内 `NLOADER/MODELS/` 热替换人物（`700`）、动物（`740`）、鸟类（`744 V2/V3`）、车辆（`750`）、飞机（`754`）模型并实时回读 CRC32 检测状态，支持异常自动回滚及免文件从 ROM 还原原厂（关机自动复原）。 |

### 2. `z63patch` 集成开关组（`core/z63patch_c201/` + `Z63P201.BIN`，Z6III C2.01）

> 注：完整包含 `gate.c` 引擎、资产、派生表与克隆并重定位至 W2 DRAM 拷贝零洞 `0x41680000..0x416E0140`，不再依赖 `0x401A0000` NOR 预刷；基础支撑组 `G0/G1 (marker)`、`G2 (menu_all2, 11 条)`、`G3 (indicators_all2, 12 条)` 由 `z63p_request_arm()` 依依赖图自动联动展开并由 `gate.c` 统一控制生命周期。

| # | 功能 | 来源标注 | Group | 记录数 | 依赖 | 状态与补充说明 |
|---:|---|---|---|---:|---|---|
| 3 | **ProRes 422 档位（HQ / Standard / LT / Proxy）与 ProRes RAW 低码率** | 🏷️ `[z63patch + Z63-Ultra 重合/互补]` | `G4` | 11 | `G2` | `z63patch` 菜单与指示器在模拟器已通（待真机实录）；`Z-Firmware-Analysis` 补齐控制面同构验证与配方 A（确认低码率仍为降因子 `aprh`）。 |
| 4 | **H.265 码率 5 档（100% / 60% / 45% / 30% / 20%）** | 🏷️ `[z63patch + Z63-Ultra 重合/互补]` | `G5` | 2 | — | `z63patch` 模拟器已验证 100%/60% 码率切换；逆向仓已闭合 `AHevcDriver` 底座。 |
| 5 | **N-RAW 画质档位（High / Fine / Normal / Basic + 6K OG 2.5 bpp）** | 🏷️ `[z63patch + Z63-Ultra 重合/互补]` | `G6` | 7（含 5 条共享 `G10`） | — | `z63patch` 已实现 1.0/1.5/2.0/2.5/3.0 bpp 四档；逆向仓额外定位 4.0/5.0/6.0/7.0 档位配方 B。 |
| 6 | **变形宽银幕反挤压（1.25×～2.00×）** | 🏷️ `[z63patch + Z63-Ultra 重合/互补]` | `G7` | 40（含 21 条共享 `G10`） | `G2` | `z63patch` 实时取景已通（可叠加 Open Gate RAW/H.265；回放已建未测，EVF 待真机）。 |
| 7 | **多 Log 曲线与色彩空间（S-Log3 / S-Gamut3.Cine & Log3G10 / RWG）** | 🏷️ `[z63patch + Z63-Ultra 重合/互补]` | `G8` | 18 | `G2 + G3` | `z63patch` 模拟器已验证录影元数据与曲线；逆向仓另出独立 C2.01 H.265 Log3G10 `.zplugin` 原型（47/47 独立校验）。 |
| 8 | **Log 监看辅助（View Assist）** | 🏷️ `[z63patch 集成]` | `G9` | 12 | `G8 + G2 + G3` | 为 `G8` 的 S-Log3 / Log3G10 / N-Log 提供对应监看还原（在 NLB UI 中与 `G7/G8` 组合为 `G7-9` 开关）。 |
| 9 | **Open Gate 3:2（6K/4K N-RAW & 3:2 H.265）** | 🏷️ `[z63patch + Z63-Ultra 重合/互补]` | `G10` | 225（含 5 条共享 `G6`、21 条共享 `G7`） | `G2` | `z63patch` 已开放 6K/4K 3:2 N-RAW 24–60p 与 3:2 H.265（`3840×2560` / `4800×3200` 24–30p）；逆向仓补齐读出极限结论（50p 余量 1.8%，全幅 60p 超行率/带宽上限，4K 3:2 60p 需 DX 窄读出）。 |
| 10 | **N-Log 下解锁高感降噪（High ISO NR in N-Log）** | 🏷️ `[z63patch 集成]` | `G12` | 8 | — | 移植 ZR 2.00 N-Log 降噪表并解锁 H.265 / ProRes 422 HQ 菜单灰显限制。 |
| 11 | **黑电平闪烁修复（Black level flicker fix）** | 🏷️ `[z63patch 集成]` | `G13` | 6 | — | 移植 ZR 2.00 传感器快/慢稳态序列，抑制视频暗部黑电平跳变与偏色（附静照开关）。 |

*(注：若将 `z63patch` 的 Open Gate RAW 与 Open Gate H.265 拆开，以及把 `G7/G8/G9` 拆开，则 `z63patch` 自身表内共有 G4–G13 共 **10 个功能组** / 11 个用户可见特性。)*

### 3. 当前验证状态（实事求是）

- **宿主机单元测试（5 组套全通）**：`test_gcsv`、`test_z63patch_c201`、`test_tier2_modules`、`test_p1_modules` 与 `test_ipu_models` 覆盖依赖扩展、CRC 配置读写、NLoader `0x401A0000` 占位防误判、W2 占洞安全拒绝、损坏分片拒绝、分片流式装入与幂等、`ARM -> 早停 DISARM -> re-ARM -> LIVE -> DISARM -> STOCK -> 二次 re-ARM` 全生命周期，全部 W2/原位可独立撤回原生模块并发启用、独立撤回与错字安全拒绝（含 `quality_unlock` 20 处 UI/`i` 菜单位点），以及 `ipu_models` 的真实 `Z8M1` 头向量校验、19 MiB 池防护、非对齐/512B 栈回退往返、Pass-2 断盘自动回滚、Mutex 忙碌与重试恢复；另结合真实 `eg2010_0201i0.bi` 与官方 6 个 `PCNNP*.BIN`（`700`/`740`/`744 V2/V3`/`750`/`754`）通过端到端加载/检测/还原验证。
- **早期原厂镜像静态校验**：在原厂 C2.01 EG 副本上验证了原生补丁入口、W2 零洞、AArch64 反汇编和撤回路径，所用 `Z63P201.BIN` 为 344 条记录的早期版本。
- **当前构建检查**：`Z63P201.BIN` 含 38 个互不重叠的分片和 353 条记录，容器大小 264,608 B。主插件与自启模块的二进制头和 `MANIFEST` 通过 `build_all.ps1` 检查。
- **QEMU C2.01（`nikon-z63`）隔离实测**：`-d exec` 证实重定位执行链 `HOOK (0x4032768c) -> GUARD (0x416e0000) -> z63_entry (0x41680000) -> stock_poll (0x403277c0) -> step (0x41680010)` 已真实闭环执行；`L2[11]` DRAM 映射与别名校验成立，且在未补 W1 页表时 `code_alias(HOOK)` 主动保护 NOR；通过 GDB RSP 补齐 `L2[1..5]` 模拟实机 loader 后，`ANCHOR (0x416e00f0)` 实测出现 `0x5a41`、`S_OBSERVE (1)`、`reason=0` 且 `ANCHOR+8` 计时器持续推进，因 QEMU 尚未运行完整取景/录影管线（`PIPELINE_STATE=0`）而合法停在 `S_OBSERVE` 等待。
- **尚未验证项**：暂未在实体 Nikon Z6III C2.01 机身上经 NLoader + `LaMainApp` 实拍/录影与实景取景叠加验证（含 R3D `.R3D` 解码兼容性、Log3G10 色域、N-RAW 60/70 持续写卡极限、N-RAW 裁切真机录制、`osd_overlay` EVF/LCD 实画面伪色与框线效果及 `shooting_presets` 真机属性切档）。

---

## 四、在研储备功能（来自 `Z-Firmware-Analysis`，目标 C2.01）

### 1. 原第二梯队二阶段深化跟踪（一阶段已编入 `.NLB` 落地，余项需补充静态/硬件闭环）

| # | 功能 | 来源标注 | 一阶段已落地范围 / 二阶段深化缺口 |
|---:|---|---|---|
| 15 | **N-RAW 自定义裁切比例** | 🏷️ `[Z-Firmware-Analysis 储备]` | **一阶段已落地**（`core/nraw_crop/`，`<= sensor desc` + 16px 对齐）；**二阶段缺口**：非 16:9 写入式 SNOR `0x63` 传感器窗口、`ImageFrame->area` 字节映射与多机型安全写卡边界闭合。 |
| 16 | **解除波形图 / 电子防抖菜单互斥** | 🏷️ `[Z-Firmware-Analysis 储备]` | **一阶段已落地**（对焦峰值菜单解锁 `core/peaking_unlock/`）；**二阶段缺口**：波形图与电子防抖各自真正的灰显/互斥判定点及选项表联动（区别于页面重绘分支）。 |
| 17 | **WB Shift (AB/GM) & 自定义 Fn 绑定键** | 🏷️ `[Z-Firmware-Analysis 储备]` | **一阶段已落地**（`core/shooting_presets/`：PC `0x05000590` + WB 模式 `0x07000510` + WB 子档 `0x07000528`）；**二阶段缺口**：`WbAdjustAutoAB` 最终 setter 与自定义 Fn 按键触发链闭合。 |

### 2. 第三梯队大工程专项

| # | 功能 | 来源标注 | 关键进度与专项状态 |
|---:|---|---|---|
| 18 | **BLE 无线时间码同步** | 🏷️ `[Z-Firmware-Analysis 储备]` | 定位 C2.01 注册函数 `0x4076FD10` 与 1000 ms 周期回调 `0x40770EEC`，待闭合 BLE 收包注入到 `0xA047F0554` 链路与字节布局。 |
| 19–21 | **CEVA #1 DSP 三合一移植专项（Dehaze 36 / 3D LUT `.cube` 37-38 / FilmGrain 39-40）** | 🏷️ `[Z-Firmware-Analysis 储备]` | 研究范围包括 Zf CEVA #1 内核迁移、任务分派表、W2 预留区、`.cube` 存储卡装载与 UI。 |
| 22 | **LiveView 显示表面叠加（亮线框 / 十字准星 / 伪色）** | 🏷️ `[Z63-Ultra 原生落地]` | 已基于 `0x40E7AA14 -> 0x40CD94C4` + `0x40CAB55C` 一阶段落地于 `core/osd_overlay/`；后续可按需求补充独立 4 层 OSD（`0x40754410`）文字/矢量 UI 扩展。 |

### 3. 挂起 / 缺硬件闭环 / 大工程（7 项）

23. **轻量黑平衡优化（Vslc 任务 2/4 行列 + 温度插值，区别于 `z63patch G13`）** — 🏷️ `[Z-Firmware-Analysis 储备]`
24. **肩屏 TopLCD 定制显示（电量 / 剩余张数 / 速率）** — 🏷️ `[Z-Firmware-Analysis 储备]`
25. **双原生 ISO / Sensor +1 EV 增益锁定** — 🏷️ `[Z-Firmware-Analysis 储备]`（`z63patch` 调研池同列）
26. **32-bit float `lpcm` 录音封装** — 🏷️ `[Z-Firmware-Analysis 储备]`（待确认硬件是否双 ADC）
27. **LTC 有线输入时码** — 🏷️ `[Z-Firmware-Analysis 储备]`
28. **OZO Audio 内置麦克风（指向性 / 双耳）** — 🏷️ `[Z-Firmware-Analysis 储备]`
29. **自动拍摄 5 组用户预设** — 🏷️ `[Z-Firmware-Analysis 储备]`

---

## 五、已静态证伪 / 路线排除项

| 类型 | 项目 | 结论 |
|---|---|---|
| 静态证伪 | **FX 全幅 14-bit RAW 60fps（C60 FX 14-bit）** | 行率上限 50.9 fps、数字带宽上限 43.65 fps 且 66 MiB RAW 缓冲不足，双重不可行（仅 DX 14-bit 60fps 传感器可行）。 |
| 静态证伪 | **从 Z8 移植机内像素偏移合成 `.NEFX`** | Z8 3.12 自身亦无机内合成，`.NEFX` 系 NX Studio 桌面输出格式。 |
| 静态证伪 | **直接解锁 Non-HQ ProRes RAW（`aprn`）** | 全镜像无 `aprn` 模板与 profile，降因子仅输出低码率 `aprh`。 |
| 路线排除 | **机内用 C1 软件管线替代硬件 RAW 管线** | 受限于专用 ASIC ISP 与 TicoRAW 硬核，不投入。 |
| 路线排除 | **硬改 `NikonBVR` 底层机械伺服 PID** | 物理撞框/过流风险高，防抖增强优先走 `.gcsv` 导出与上层电子补偿。 |

---

## 六、远期调研 / 创意候选池（共 30 项）

- **🏷️ `[Z-Firmware-Analysis 六大厂商对标池]`（净增 20 项）**：
  - 松下系（5）：实时 LUT 烧录进成片与双 LUT 混合、Live View 实时合成、0.1 Hz 同步扫描精细快门、A→B→C 平滑拉焦、手持多帧高像素/降噪合成。
  - 索尼系（4）：副厂镜头呼吸补偿、AI 自动构图跟拍、机内电子自动水平校正、无线多机同步触发。
  - 富士系（2）：DR200/DR400 高光宽容度直出、Color Chrome 高饱和压暗（“胶片配方”系统已归入 FilmGrain + 3D LUT + WB Shift）。
  - 佳能系（3）：IRE 伪色监看、手动对焦偏移图形向导（Focus Guide）、预拍单帧快捷抽帧标记。
  - 徕卡系（3）：旁轴数字亮线框（Digital Frame）、高光保护测光 & 点测联动增强、极简零干扰取景模式。
  - 哈苏 / C1 系（3）：C1 逼近 LUT、HNCS 自然色彩预设、自定义触控手势快捷键。
- **🏷️ `[z63patch 调研池]`（额外独有 10 项）**：
  - 优化 N-Log +1~2 EV 曲线、ProRes RAW 镜头畸变元数据、双卡同时录像、IBIS 视频卡顿排查与消除、DGO 双增益输出、持续 C30/C60 RAW 连拍、SDR RAW+HEIF、静照实时取景斑马纹、回放界面显示 N-RAW 质量名、多语言菜单翻译 & AF/主体/眼控追踪增强。
