# W1 Owner Decisions 落实报告（2026-12-19，含第 2 条与 RED 创意 LUT）

**结论：主人拍板清单第 2–9 条及 RED 创意 LUT 接入已全部到位，`w1-verify.ps1 -SkipQemu` 全绿（`card_core`/`card_port`/`wlm`/`host_unittest`/`check_zh_ui` 全过，233 tests OK / 4 skipped / 0 failures / 0 errors，15 WLMs）。**

- 工作树：`C:\Users\Jxcz2\orca\workspaces\Z63-Ultra\w1-owner-decisions`
- 基线：`J-X-C-Z/w1-integrated-20261219 @ 7be52fe`
- 提交链：
  - `6a29cae` WIP: stage owner decisions items 3,5,7
  - `a033d33` WIP: append handoff progress to REPORT.md before model switch
  - `0b6c4a9` feat(z63-c201): complete owner decisions items 3-9 (excl. 3D LUT)
  - `2016308` fix(z63-c201): place LUT selection under 0x117 and unify 4-way View Assist（rebase 自 `5220fd2`）
  - 本次提交：`feat(z63-c201): load A:\FENESTRA\LUTS cubes with 65^3 and RED paging`（具体 SHA 见 git log / 汇报）
- 交付分支：`J-X-C-Z/w1-owner-decisions`（并同步本地引用 `J-X-C-Z/w1-owner-decisions-20261219`）
- 未运行 QEMU，未接触 `E:\` 实体卡，未写 Flash/NVM，未刷固件，未 push，未在 GitHub 留言。

## 第 2 条核对表（`5220fd2` vs `0b6c4a9` vs barb `55b2afc`）

| 子项 | `5220fd2` 已有 | `0b6c4a9` 已有 | 本轮补齐 / 最终状态 |
| --- | --- | --- | --- |
| View Assist g13 (`0x193`) 只留 4 选 1（关闭 / 仅监看 / 仅烧录 / 监看+烧录），删除 `0x701A` / `0x701C` | 是 | 否（仍留 2/4 双分支与 `0x701A`/`0x701C`） | 已 rebase `5220fd2` → `2016308`；连 `menu.c` 初始占位也统一为 4 选 1 并移除无用 `select_va_off`/`on`；`0x701A`/`0x701C` 显式返回 `0` |
| 视频根页不再重复挂 LUT 行（`sync_layouts.include_lut = 0`），LUT 唯一入口上移到 `0x117` | 是 | 否 | 已通过 `2016308` 合入 |
| `0x117` N-Log / S-Log3 / Log3G10 右箭头 `word[4] |= 0x40` 与右键 `0x2cc/0x2db` → `0x7019` | 是 | 是（与 `55b2afc` 一致） | 已核对，无需改动 |
| 路线① N-Log 公开 OETF 逆 + Rec.709 OETF（定点无浮点）、S-Log3/Log3G10 229 点反演、`curve_a`/`curve_b` 串联、直通恒等 | 是 | 是（与 `55b2afc` 0 行差异） | 已核对，`test_z63_item51` 7/7 通过 |
| `LUT.CFG` `FXLUT2` 152 B（三 Log 分槽 + kind 位图）、`FXLUT1` 88 B 迁移、`0x301` 覆盖写 | 是 | 是 | 已核对，`test_z63_item51` 7/7 通过 |
| `lut_dyn` 独立行缓冲 | 是 | 是 | 已扩展为 `lut_dyn[3 + 4][72]` 完整容纳 46 B RED 长文件名及翻页文本 |
| 路线切换失败回滚与 `custom` 守卫（`item51.c` / `item51_runtime.c`） | 是 | 否 | 已通过 `2016308` 合入 |
| 宿主夹具 `fx_z63_item51_init(&state1.item51)` | — | 漏调（`port.c:43` 正常） | 已在 `tests/z63_fenestra_port_fixture.c` 补齐，与真机初始化路径一致 |
| 无多余「返回」行 | 是（仅 `VA_OPTION_PAGE`） | 是 | 全部新增子页（含 `0x7019` 8 行翻页布局）保持无「返回」行 |

## `A:\FENESTRA\LUTS\`、65³ 与 RED 创意 LUT 接入

- **目录与路径**：`src/platform/z63_c201/lut3d.h` 切换为 `A:\FENESTRA\LUTS\`（用户根目录），新增两个固定白名单子目录 `A:\FENESTRA\LUTS\RED_REC709\`（监看 / 非 Log3G10）与 `A:\FENESTRA\LUTS\RED_CREATIVE\`（Log3G10 输入路线）；`fx_z63_lut3d_load_card` 仅放行这三个固定前缀并拒绝 `\` / `/` / `:` / `..` 穿越。
- **严格 `.cube` 解析（`src/platform/z63_c201/lut3d.c`，参考 `w2-np3cube @ 3819f6b`）**：
  - 支持 `LUT_3D_SIZE` = `17` / `33` / `65`（`65³` 流式仅保留偶下标降采样到 `33³`，零额外 RAM）。
  - 增加 `16 MiB` 文件上限、严格 `TITLE` 位置与去重检查、错误码区分 `ERR_RANGE` / `ERR_LIMIT` / `ERR_FORMAT` / `ERR_IO`。
  - 兼容 RED 官方文件中极小非负科学计数法（如 `1.5259e-05`），仍严格拒绝负数、正指数、`>1`、`NaN`/`Inf`、非 `[0,1]` DOMAIN。
- **多文件扫描与翻页（`item51.h` / `item51_runtime.c` / `menu.c`）**：
  - 最多扫描 `64` 个 `.cube`/`.cub`（支持最长 `63` 字节长文件名，自动跳过 `.` 开头如 `._*` 与子目录），用户根目录文件排在最前，随后按当前 Log 路线加载 `RED_CREATIVE`（Log3G10）或 `RED_REC709`（N-Log / S-Log3）。
  - `LUT_OPTION_PAGE (0x7019)` 为 8 行布局（无「返回」行）：`关闭`、当前页 4 个完整文件名、`上一页 (p/N)`、`下一页 (p/N)`、`3D LUT 设置`；保留 `lut3d_name[0..3]` 与 `FXLUT2` 152 B 向后兼容。
- **RED 素材核验与备包**：
  - 源包：`C:\WorkSpace\Z63-Ultra\ext\luts\RED_CREATIVE_LUTs_v1.0.2_r3.zip`（`16,534,044 B`，141 项，去除 `__MACOSX` 与 `._*` 后共 **64 个有效 33³ `.cube` 文件**：32 个 `RED_REC709` + 32 个 `RED_CREATIVE`）。
  - 备包位置：`C:\WorkSpace\Z63-Ultra\out\w1-owner-decisions-20261219\LUTS\`（含 `RED_REC709\`、`RED_CREATIVE\`、`README.md`、`SHA256SUMS.txt`；未写入 `E:\`，未提交进 git）。
  - 真实 `lut3d.c` 宿主全量测试：**64/64 真实 RED `.cube` 文件 + 合成 65³ 降采样 + 严格拒绝用例 + 路径穿越拒绝全部通过**。

## 第 3–9 条汇总

- 第 3 条（0x116 ProRes 位深/色调/剩余时长）：`6a29cae` 已落实，`test_z63_prores_ui_time` 4/4 通过。
- 第 4 条（新增子页去「返回」行）：`0b6c4a9` 已落实，本轮 `0x7019` 翻页布局与 `0x700B` 四选一均无「返回」行。
- 第 5 条（菜单文案与帮助人话化）：`6a29cae` + `0b6c4a9`（含补齐 6 项解隐藏与 Open Gate 帮助、修复 `VIDEO_HELP` 上界越界崩溃）。
- 第 6 条（MiSans 英文等宽 1024 + 「烧」字）：已更新为 `C:\WorkSpace\Z63-Ultra\out\w1-owner-decisions-20261219\ZH_CN.HIF`（`263,691 B`，SHA-256 `1b037a16a7428772832ea8d70202258d4af8b26d03d44b0087bddf27685a655c`，**1,095** 码点，补齐 `烧(0x70e7)`、`頁(0x9801)` 及 12 个新增繁体帮助字，95/95 ASCII `advance == 1024`，7/7 PUA 与旧 1,081 字形零字节差异）。
- 第 7 条（RAW 0x117 仅原厂 SDR/N-Log）：`6a29cae` 已落实。
- 第 8 条（解隐藏 6 项默认 OFF）：`0b6c4a9` 已落实（其余 6 项及 `wav_shutter` 继续隐藏）。
- 第 9 条（配置保存 open `0x101`→`0x301`）：基线 `18b4791` 已落实，`startup.c` journal 保留 `0x101u`。

## `w1-verify.ps1 -SkipQemu` 验收结果

- `ok`: `true`（耗时 `151s`）
- `card_core`: `pass`（`BOOT.BIN` `ecbb80263149f634dbf0208bfc44d7164d825737828386fabc68f0e4190f3541`）
- `card_port`: `pass`（`P_236BBD.BIN` `df086a5d957296dd63913be38606ddce8a9849b012dbd6d68a3de323830edc87`）
- `wlm`: `pass`（`15` built）
- `host_unittest`: `pass`（`233` ran, `4` skipped, `0` failures, `0` errors）
- `check_zh_ui`: `pass`
- `qemu`: `skip`（`-SkipQemu`）

## 未验证 / 边界

- 长于 31 字节的 `.cube` 文件名（如 `RED_FilmBiasBleachBypass_to_Rec709_BT1886.cube`）本轮可在内存中扫描、翻页、完整显示并加载生效，但为保持 `FXLUT2` 152 B 格式兼容，关机重启持久化暂仅写入 ≤31 字节短文件名（如全部 32 个 `RED_CREATIVE` 文件均 ≤29 字节）。如需持久化 46 字节 `RED_REC709` 文件名，可后续扩展 `FXLUT3`。
- 未运行 QEMU，未上真机验证 `0x117` 右键交互、64 文件翻页滚动、长文件名行宽渲染及 RED 色彩表现；未碰 `E:\`，未写 Flash/NVM，未 push。
