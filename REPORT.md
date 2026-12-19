# W1 Owner Decisions 落实报告（2026-12-19）

**结论：除 3D LUT（第 2 条）外，清单第 3–9 条已全部核对并落实，`w1-verify.ps1 -SkipQemu` 全绿（`card_core`/`card_port`/`wlm`/`host_unittest`/`check_zh_ui` 全过，233 tests OK / 4 skipped / 0 failures / 0 errors，15 WLMs）。**

- 工作树：`C:\Users\Jxcz2\orca\workspaces\Z63-Ultra\w1-owner-decisions`
- 基线：`J-X-C-Z/w1-integrated-20261219 @ 7be52fe`
- 前序 WIP 提交：`6a29cae`（第 3/5/7 条主体）、`a033d33`（交接记录）
- 交付分支：`J-X-C-Z/w1-owner-decisions`（并建同名本地引用 `J-X-C-Z/w1-owner-decisions-20261219` 指向最终提交）
- 未运行 QEMU，未接触 `E:\` 实体卡，未写 Flash/NVM，未刷固件，未 push，未在 GitHub 留言。

## 逐条落实情况（对照 `out\OWNER-DECISIONS-20261219.md`）

| 条目 | 要求 | 落实状态与证据 |
| --- | --- | --- |
| 第 3 条 | `0x116` ProRes 422/LT/Proxy 补位深与文件类型（`10-bit (MOV)`），右侧直显色调模式，剩余时长缩放 | **已落实（`6a29cae` 已移植并核对）**：`menu.c` 四档文本统一为 `ProRes 422 [HQ/""/LT/Proxy] 10-bit (MOV)`，接入 `video_file_refresh` 绑定右值槽 4；`video_native_menu.h` 保留 `0x116` 的 `0x0d` 右值槽位并提供 `video_tone_badge`；`prores.c`、`prores_row_routes.S`、`host/build_z63_card_port.py`、`host/z63_item51_preimages.py` 接入 `0x40D223F0` 码率缩放路由与 `prores.row_copy`/`prores.rate_table` 前像。`test_z63_prores_ui_time` 4/4 通过。 |
| 第 4 条 | 所有新增菜单子页去掉「返回」行（对齐原厂，用实体返回键） | **已落实**：移除 `menu.c` 15 处插入点（`FENESTRA_PAGE` 主页、4 个分类页、`VA_OPTION_PAGE` 2/4 项路径、`BL_OPTION_PAGE`、`LUT_OPTION_PAGE`、`VA_LUT_OPTION_PAGE`、`LUT_SETTINGS_PAGE`、`VA_LUT_SETTINGS_PAGE`、`H265_OPTION_PAGE`、`NRAW_OPTION_PAGE`、`DESQ_OPTION_PAGE`、`NLONR_OPTION_PAGE`、`WAV_OPTION_PAGE`）、`af_overlay_menu.c`（`0x7f8f`）、`pixel_shift_menu.c`（组页与选帧页）、`ai_menu.c`（`back_row`）全部「返回」行；`FxNativeMenuProfile.back`/`back_event` 实体返回键路由全部保留。同步更新 `tests/z63_fenestra_port_fixture.c`、`tests/z63_af_overlay_fixture.c`、`tests/z63_pixel_shift_fixture.c`、`tests/test_z63_assets.c` 行数断言。注：`menu.c` 内保留 `back[2][8]`/`case BACK_TEXT:` 字符串定义以满足 `test_off_mode_zh_strings_supported_by_stock_font`，无任何页面构造返回行。 |
| 第 5 条 | 菜单文案与帮助人话化（参考 `out\ds-menu-ux-labels-20261219\`） | **已落实**：`6a29cae` 已移植 15 项可见开关短名、人话帮助与 `word[1]` 绑定。本轮顺带补齐刚解隐藏的 6 项（`battery_guard`/`cfgmenu`/`compose`/`false_color`/`gyro_gcsv`/`af_subject_overlay`）和 `nraw_opengate` 的简/繁人话帮助；修复 `menu.c` 中 `id >= VIDEO_HELP` 缺少上界导致 `FEATURE_HELP_TEXT_BASE` 落入越界崩溃的缺陷（改为 `id >= VIDEO_HELP && id < VIDEO_HELP + 5u`）。引入 `tests/check_z63_wav_shutter_font.py`（来自 `r5.1-integrated-work-20261219`）支持行宽校验，`test_fenestra_switch_labels_and_help_fit_misans_rows` 通过。 |
| 第 6 条 | MiSans 英文等宽 1024，字库要保留「烧」字 | **已落实**：以 `out\ds-fix-misans-ascii-spacing-20261219\ttf2hif.py` 和 `--preserve-hif out\ds-fix-misans-ascii-spacing-20261219\ZH_CN.HIF` 扫描本工作树生成新版字库 `C:\WorkSpace\Z63-Ultra\out\w1-owner-decisions-20261219\ZH_CN.HIF`（`263,489 B`，SHA-256 `5a8a347ec345f526936df1d000c06856d44c98bacc922c318c1d0490a9055027`）。校验：共 `1,094` 码点（保留全部旧 `1,081` 码点且字形字节差异为 `0`，新增 `烧(0x70e7)` 与 12 个新增繁体帮助字 `內別參據時機檢線螢觀識項`），`0x20..0x7E` 95 个 ASCII advance 全部 `== 1024`，7 个 PUA 字形字节与旧版完全一致，原厂 `fid2` 缺失 `0`；未修改受保护的 `out\ds-fix-misans-ascii-spacing-20261219\ZH_CN.HIF`。 |
| 第 7 条 | N-RAW / ProRes RAW 在 `0x117` 只放行原厂 SDR / N-Log，不得假成功 | **已落实（`6a29cae` 已移植并核对）**：`video_native_menu.h` 增加 `NRAW_FILE`/`PRORES_RAW_FILE`/`video_raw()`，`video_visible()` 对 N-RAW 只放行行 `0/1`、对 ProRes RAW 只放行行 `2/3`；`menu.c:video_pick` 对 RAW 父行直接委托原厂 `0x40590fc0`，不走 `apply_log_type` / H.265 路径。 |
| 第 8 条 | 解隐藏 6 项（菜单可见、默认 OFF）：`gyro_gcsv`、`battery_guard`、`cfgmenu`、`compose`、`false_color`、`af_subject_overlay`；其余 6 项继续隐藏 | **已落实**：`core/extension_gate/z63_feature_catalog.c` 对上述 6 项去掉 `Z63_EXT_FLAG_HIDDEN` 并加上 `Z63_EXT_FLAG_DEFAULT_OFF`（保留 `Z63_EXT_FLAG_UI_ROW`），使其菜单可见且首次启动/恢复默认时为 OFF；继续保持 `paired_hdr`、`photo_presets`、`r3d_ne`、`raw_quality`、`video_color_lut`、`pixel_shift_merge`（及 `wav_shutter`）的 `Z63_EXT_FLAG_HIDDEN`。同步更新 `tests/test_fenestra_gate.c`（`catalog_mask(0)=0x77ec4ff`、`catalog_mask(1)=0x813b00`、`default_mask` 修正使用 `Z63_FEATURE_CATALOG_COUNT`）与 `tests/z63_fenestra_port_fixture.c`（分类行数 2/11/2/5、状态 `13/20`）。 |
| 第 9 条 | `GATE.CFG` 等配置保存 open `0x101`→`0x301` | **已核对（基线 `18b4791` 已落实）**：`fenestra_gate.c:414`（`GATE.CFG`）、`item51_runtime.c:110`（`LUT.CFG`）、`pixel_shift_file.h:10`/`pixel_shift_file.c:200`（NEFX `.TMP`）、`debug_bridge.c:32`（`DIAG.TXT`/BAK/TMP）均为 `0x301u`；`startup.c:59,140` 启动 journal 继续保留 `0x101u`；当前树无 `photo_enhance.c`，`wav_shutter.c` 仅只读打开 WAV。`test_cfg_overwrite_flags_and_journal_exclusive` 通过。 |

## 夹具修复说明

- `tests/test_z63_fenestra_gate.py`：移除 `7be52fe` 误混入 `test_c201_port_fenestra_gate_and_menu_integration` 的独立主程序 `tests/z63_catalog_fixture.c`（导致 `main` / `fx_z63_port_state` 等重复定义）。
- `tests/z63_fenestra_port_fixture.c`：补充 `fx_z63_directory_open`/`next`/`close` 最小桩以满足 `catalog.c`/`item51_runtime.c` 链接；同步 `item51.custom_lut` 启用后的视频菜单行数断言（全开 `+3u`、关 H.265 `+2u`、全关恢复原厂含 `Z63_FEATURE_3D_LUT`）。
- `tests/test_fenestra_gate.c`：由于 `z63_feature_catalog.h` 中 `Z63_FEATURE_NRAW_OPENGATE=26`、`Z63_FEATURE_3D_LUT=27`，将 `default_mask`/`all` 上界修正为 `Z63_FEATURE_CATALOG_COUNT - 1u` 并扣除 `ready_off_mask=0x40001f`。

## `w1-verify.ps1 -SkipQemu` 验收结果

命令：
```powershell
$env:FENESTRA_Z63_R5_HIF = 'C:\WorkSpace\Z63-Ultra\out\w1-owner-decisions-20261219\ZH_CN.HIF'
$env:FENESTRA_Z63_HIF = $env:FENESTRA_Z63_R5_HIF
powershell -File C:\WorkSpace\Z63-Ultra\tools\w1-verify.ps1 `
  -Worktree 'C:\Users\Jxcz2\orca\workspaces\Z63-Ultra\w1-owner-decisions' `
  -Hif $env:FENESTRA_Z63_R5_HIF -SkipQemu
```

结果（退出码 `0`，耗时 `167.1s`）：
- `ok`: `true`
- `card_core`: `pass`（`BOOT.BIN` SHA-256 `ecbb80263149f634dbf0208bfc44d7164d825737828386fabc68f0e4190f3541`）
- `card_port`: `pass`（`P_236BBD.BIN` SHA-256 `9e55068806e34d43d87be71b362b7041c1450c73b3639192e823e3225b0d543d`）
- `wlm`: `pass`（`wlm_built`: `15`）
- `host_unittest`: `pass`（`Ran 233 tests`, `OK`, `skipped=4`, `failures=0`, `errors=0`）
- `check_zh_ui`: `pass`
- `qemu`: `skip`（按 `-SkipQemu` 要求跳过）
- 日志目录：`C:\Users\Jxcz2\orca\workspaces\Z63-Ultra\w1-owner-decisions\build\w1-verify`

注：4 个环境跳过项包含 Linux syscall helper、无本地 pinned firmware、未设 `YCX81_MODEL_*` 等，均与本轮改动无关。

## 未验证 / 边界

- 按任务要求，第 2 条（3D LUT / View Assist 4 选 1）未在本分支处理。
- 后续统一出卡包时请使用新版字库 `C:\WorkSpace\Z63-Ultra\out\w1-owner-decisions-20261219\ZH_CN.HIF`（`5a8a347e…5027`），确保 `烧` 字及全部新增繁体帮助无缺字且 ASCII 全 1024 等宽。
- 未运行 QEMU，未上真机验证菜单渲染、实体返回键、ProRes 422/LT/Proxy 剩余录制时长及 `0x301` 重复覆盖写。
- `src/native_ui.c`（通用模块页框架）的 `FX_NATIVE_UI_BACK_ROW` 保持不动，本轮仅去除所有 Z6III 新增菜单子页的「返回」行；如后续需要连通用文档页一并去除，可单独变更并调整框架单测。
