# Z63 相关仓库开发状态

更新于 2026-12-18。目标基线为 **Nikon Z6III / 固件 C2.01**（另有标明者为参考仓库）。机器可读版本见 [data/status.json](../data/status.json)。

## 判定口径

- **已提交**：存在可核对的 commit；`已提交（公开）`表示在 `origin` 上可见，`已提交（本地）`表示只在本地开发分支或工作树历史中。
- **待整合**：尚未进入公开 `main`；需单独审查后决定是否合并。
- **QEMU 已验**：只在私有、隔离的模拟环境验证。必须同时阅读“验证范围”；QEMU PASS* 不等于真实像素、真实成片或真实相机运行。
- **真机未验**：没有实体 Nikon Z6III C2.01（或对应参考机型）的实测回执。当前所有 Z63-Ultra / Fenestra C2.01 条目均为真机未验。

公开远端目前只有 `main` 与标签 `v0.1.0-c201`。下表其他分支均明确标注为本地开发分支，不声称已经推送到 GitHub。

## 状态总表

| 条目 | 仓库 / 分支 @ 提交 | 机型 / 固件 | 提交与整合 | 验证层级（范围） | 待办 |
|---|---|---|---|---|---|
| 公开插件基线 | `J-X-C-Z/Z63-Ultra` · `main@b18b06162c18584d44be547bc7a67bd9ac7ab9cd`（标签 `v0.1.0-c201@73f9c74aa09d60f9b71dcc40240e445828956326`） | Z6III / C2.01 | 已提交（公开）；已整合 | **离线**：仓库文档记录 5 组宿主测试与静态校验通过，本轮仅同步文档未重编译；**QEMU**：仅早期载荷（37 分片 + CTRL/HOOK→GUARD 注入）；**真机未验** | 实体机菜单、录制、字体与成片验收；后续功能按审核流程整合 |
| 总开关与原生菜单投影 | `Z63-Ultra` 本地 `J-X-C-Z/feat-z6iii-c201-native@c892da7f1b4f3c8d89a7185d4300e5244a7503ad` | Z6III / C2.01 | 已提交（本地）；待整合 | **离线**：提交内宿主单测记录通过；**QEMU 未验**；**真机未验** | 接入 Port；验证 C2.01 原生 descriptor、字体像素与反序回滚 |
| 字体工具回退 | `Z63-Ultra` 本地 `J-X-C-Z/zhfont-misans-ui@00549033658c1407317eba27985a79ba78408e03` | Z6III / C2.01 | 已提交（本地）；待整合 | **离线**：新增 ttf2hif 与 UI 覆盖测试，但未在本次审计复核运行；**QEMU 未验**；**真机未验** | 复核回退测试与扫描覆盖；整合后做菜单字体验证 |
| 本地未提交工作树 | `Z63-Ultra` 本地 `main@73f9c74` 之上的未提交改动 | Z6III / C2.01 | **未提交**；待整合 | 本轮未验证；**QEMU 未验**；**真机未验** | 拆分并提交可公开变更，补齐验证后再进入审核分支 |
| Fenestra C2.01 takeover | 本地 `ext/fenestra-c201-takeover` · `takeover/c201-full-route-20261217@458c48c6d96a4dba9a801a6a2edf197dc503ca7c` | Z6III / C2.01 | 已提交（本地）；待整合 | **离线**：Item 50/52 调试桥宿主夹具、便携 WLM 编译与静态前像校验；**QEMU**：仅有旧 C2.01 基线部分记录，调试桥本身未验；**真机未验** | 对调试桥做私有 QEMU、真实 USB/PTP、菜单渲染与实体机验收；再谈合入 |
| Fenestra C2.01 开发文档 | 本地 `ext/fenestra-c201-docs` · `takeover/c201-dev-docs@84d85ed0e2495a2cce8b00457bdad54f0c1efe09` | Z6III / C2.01 | 已提交（本地）；待整合 | 仅文档；**QEMU / 真机不适用** | 与 takeover 代码同步审阅，不单独当作运行验证 |
| Fenestra C2.01 14-WLM 集成 | 本地 `sprint/all-wlm-qemu-1216@05d1881df6bf8a1b8954e0cea0b69877d567f40d`（父端口基线 `port/z63-c201-v1@7d6fe51aaeed766460b212a10487a91dd342e421`） | Z6III / C2.01 | 已提交（本地）；待整合 | **离线**：宿主 mock 110 次运行与静态包检查通过；**QEMU 已验（限定范围）**：14 个 WLM 的 EL0 加载、UI 描述符发布/事件、Provider 读回、适用项 Boot 2 卡配置冷启；无扫描输出像素与真实传感器输入；**真机未验** | 真实菜单像素、实际成片/视频、传感器、编码器、稳定性与实体机验收 |
| Fenestra RAW NVM 修复 | 本地 `fix/z63-nvm-raw-schema-gate@ea66dcb93f04bfebced7d8d7ea1c05cae0706c5b` | Z6III / C2.01 | 已提交（本地）；待整合 | **离线**：文档记录 133 通过 / 4 跳过，源码清单 570 通过；**QEMU 未复验该修复**；**真机未验** | 复跑 RAW 保存与冷启 QEMU 场景，再验证实体机关机保存 |
| Fenestra 迁移基线 | `Z63-Ultra` 本地 `fw/c201-fenestra-v1@bd5ac2187824898d73d82439cb704663d76126c0` | Z6III / C2.01 | 已提交（本地）；待整合 | **离线**：迁移文档、宿主测试与源码清单记录；**QEMU**：部分功能有独立验证，非整分支完成；**真机未验** | 完成未闭合的 RAW/录像/显示/资源路径；不要以单线结果替代整包验收 |
| HDR / NEF / G11 实验线 | 本地 `out/fenestra-v1-next/capture/fenestra-wt` · `ds-native-capture/ex-capture-eb0144d@406ebe471ad4e428bc685368f54b9f906458505b` | Z6III / C2.01 | 已提交（本地）；待整合 | **离线**：NEF r5 精确输入与候选复现各 12/12 Unicorn，HDR 宿主夹具通过；**QEMU 部分**：HDR 有私有卡 Port/EL0、菜单发布与非零绑定，但同帧 EX 完成未取得；NEF 无 Fenestra Port；G11 无写路由；**真机未验** | HDR 取得同帧 `0x10000000/0x8` EX 完成与快门回执；NEF 补 Port/菜单/写者；G11 先取得独立写者、缓冲与释放证据 |
| 旧真机候选归档 | 本地回归树 `regression/ds-2986507@2986507b12849b3ffc1803038735ae48188bb295`（审阅归档，不含安装件） | Z6III / C2.01 | 已提交（旧树）；审阅归档；待重做 | **离线**：归档成员与 SHA-256 核对；**QEMU 部分**：同组合 `stage=8/result=0`、色彩读回与侧车样例；未达原厂录像入口；**真机未验且暂停上机** | 修复旧色彩动作设置键语义，重新出候选；上机前必须具备已验证兼容的 C2.01 card-boot loader |
| ITEM51 可行性方案 | 本地只读文档 `out/fenestra-c201-takeover/work/plans/ITEM51-FEASIBILITY.md`（2026-12-18） | Z6III / C2.01 | **未提交**；仅方案；待拆分 | **离线**：只读可行性分析，17/17 项均未重新前像校验；**QEMU 未验**；**真机未验** | 先做公共底座；按 H.265 码率、N-RAW 画质、反挤压等顺序实施；每项独立前像、QEMU 与真机闸门 |
| 参考分析仓库 | `Z-Firmware-Analysis` 参考索引 `origin/main@ac702000de3cc9408cd9154574f19a39c0f348d1`（本地检出 `main@fe33a1f`，落后 15 提交且有未提交文件） | 多机型 EXPEED 7 | 参考资料；**不并入本仓库** | 离线文档与静态调研；未将本地未提交探针纳入公开数据；**不继承 QEMU / 真机结论** | 继续作为参考来源；需公开的内容另行脱敏、审核并提交 |

## 关键边界

1. **14-WLM PASS* 的含义**：14 个插件为 `battery_guard`、`compose`、`cfgmenu`、`h265_quality`、`nraw_tier`、`prores_ctrl`、`raw_quality`、`photo_presets`、`paired_hdr`、`video_color_lut`、`r3d_ne`、`ai_model_switch`、`gyro_gcsv`、`false_color`。PASS* 只覆盖私有 C2.01 QEMU 的 EL0 加载、UI 描述符/控件发布、注入事件、Provider 读回与适用项的卡配置冷启；该 QEMU 没有扫描输出像素，不能证明真实像素、真实传感器或实体机成片。冷启持久化来自显式卡配置路径，不等于已把原厂 RAM 设置写回机身闪存。
2. **Fenestra C2.01 loader 尚不可发布为安装件**：`out/fenestra-v1-next/realcam/LOADER.md` 记录的 loader 构建为 `flashable=false`、`runtime_verified=false`；旧候选包只含卡载件与审阅材料，不含 `.zplugin` 安装件。任何“已有匹配 loader”的前提都必须由用户事先确认，当前没有实体机已安装兼容 loader 的证据。
3. **旧候选 `2986507` 已暂停上机**：文档记录该 Port 的色彩动作仍使用语义不符的旧设置键，且完整录像链、OSD 写入与 Open Gate 拉伸未纳入该包；物理写卡须单独确认。
4. **Fenestra 公开支持范围仍是 ZR C1.10 / Z9 C5.32**：Z6III C2.01 是本地移植与验证线，不能写成上游已支持或已真机验收。
5. **本地未提交工作树不等于已交付成果**：其中可能包含视频方向、UI/字体扫描与 R3D 验证工具等草稿；本页只披露其存在与未验证状态，不把它们计入公开完成项。

## 数据与来源

- 机器可读数据：[data/status.json](../data/status.json)
- 参考仓库：[docs/reference-repositories.md](reference-repositories.md)
- 安装入口：[docs/installation-anyzcam.md](installation-anyzcam.md)
- 核对依据（均为逻辑来源，不在公开仓库附带原件）：公开 `main` / tag；本地 Fenestra takeover 与 docs 分支；`out/fenestra-v1-next/ACCEPTANCE-74.md`、`ALL-WLM-QEMU-BOARD.md`、`STAGE_2026-12-15.md`、`realcam/` 审阅记录；`ext/fenestra-v1-c201(-sprint)`、`ext/fenestra-v1-prores-review` 与 `capture/fenestra-wt` 的提交与文档；`out/fenestra-c201-acceptance/C201_QEMU_ACCEPTANCE.md`；`out/fenestra-c201-takeover/work/plans/ITEM51-FEASIBILITY.md`；`Z-Firmware-Analysis` 的 `REFERENCES.md`。
