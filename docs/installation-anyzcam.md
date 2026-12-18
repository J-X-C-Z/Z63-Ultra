# Any Z Cam 插件安装教程

本教程依据 Fenestra v1.0 的公开安装文档整理，只覆盖上游明确支持的 **Nikon ZR C1.10** 与 **Nikon Z9 C5.32**。本仓库不托管任何 `.zplugin`、固件镜像、密钥或卡镜像；具体发布文件、版本说明和哈希以 AnyZCam / Fenestra 上游发布为准。

> **未验证实验构建不提供安装指引。** Nikon Z6III C2.01 的 Fenestra card-boot loader 当前仅为本地实验/归档候选，构建记录标注 `flashable=false`、`runtime_verified=false`，没有可交给用户的已验证安装件。若你的目标是 Z6III C2.01，请停止在本页流程之外尝试刷入，先按 [开发状态](STATUS.md) 完成独立验证。

## 1. 支持版本

| 项目 | 公开支持范围 | 说明 |
|---|---|---|
| 机身 / 固件 | Nikon ZR **C1.10**、Nikon Z9 **C5.32** | 其他机型或其他固件版本需要各自经过验证的 profile，不能套用本教程。 |
| 安装方式 | AnyZCam **ZFlashKit**（GUI）或 **ZFlashCli**（CLI），配合 **ZFlashCore** | 使用上游正式发布、与目标机身及原厂固件 SHA-256 匹配的 Fenestra v1.0 发行件。 |
| 推荐模式 | Card-boot：`*-loader.zplugin` + 同版 `FENESTRA/` 目录 | NOR 改动较少，Core / Port / 模块可在卡上升级；带 Safe Format 与 NVM 保护的版本按上游说明使用。 |
| 安装前提 | 使用与原厂固件匹配的 AnyZCam 安装件和启动卡 | 安装过程不使用固件更新包，也不需要用户提供密钥。 |

Z63-Ultra 的 NLoader 插件与 Fenestra / AnyZCam 是两条不同加载路线。不要把 NLoader 文件当作 AnyZCam 插件安装，也不要在同一启动区叠加两条加载路线。

## 2. 何时不要安装

- 机型或固件并非 **ZR C1.10** 或 **Z9 C5.32**。
- 目标属于 Z6III C2.01 实验移植、`2986507` 旧候选归档、或任何标注 `flashable=false` / `runtime_verified=false` 的构建。这类构建没有本教程所指的已验证安装件。
- 没有与目标机型、固件版本和 release 匹配的 `*-loader.zplugin`、`BOOT.BIN` 与 `PORTS/P_<TAG6>.BIN`；不要混用不同构建的 Core、Port 或 loader。
- 启动卡不是 **MBR**、容量超过 2 TB、不是 FAT32/exFAT，或不是 512–2048 B 逻辑扇区；ZR/Z9 服务启动需要 CFexpress 2.0（PCIe 3.0）Type B，CFexpress 4.0 与 4 TB 卡不在支持范围内。
- 电池未充满、无法确认 USB 服务模式、不能接受刷机风险，或没有可用的回退与数据备份。
- 你只想在机内运行会改视频/拍摄设置的模块，却准备使用功能更少的 standalone embedded 方案；上游建议这类情况优先使用 card-boot 模式。

## 3. 正常安装步骤（仅支持目标）

1. **取得官方工具与匹配发行件**

   从 [AnyZcam](https://github.com/AnyZcam) 获取 ZFlashKit / ZFlashCli，并从 WonderLantern/Fenestra 的正式发布取得与 ZR C1.10 或 Z9 C5.32 精确匹配的 v1.0 发行件。记录发布版本、原厂固件 SHA-256 与文件哈希，不使用来源不明的安装包。

2. **准备启动卡**

   使用满电电池和兼容的主槽位卡。用 ZFlashKit 的 **Prepare Card**（或上游 `cardtool`）准备 MBR 卡并写入 `SAPPLED.BIN`。服务启动卡使用主槽位；后续 Fenestra card-boot 只从物理槽 0（`A:`）的 `A:\FENESTRA\` 读取，不从副卡槽 `B:` 读取。

3. **进入 AnyZCam 服务模式**

   将准备好的卡插入相机，通过 USB 连接电脑，按 ZFlashKit 提示进入服务模式（USB VID:PID `1209:0001`）。

4. **安装匹配的 card-boot loader**

   选择对应目标的 `*-loader.zplugin`：

   - Nikon ZR C1.10：`zr-fenestra-c110-loader.zplugin`
   - Nikon Z9 C5.32：`z9-fenestra-c532-loader.zplugin`

   用 ZFlashKit 的 **Install Plugin** 或 `ZFlashCli install <path>` 安装。

5. **复制同版卡载目录**

   断电后，把同一发布包中的整个 `FENESTRA/` 目录复制到启动卡根目录，至少包含共享 `BOOT.BIN` 和与当前机身匹配的 `PORTS/P_<TAG6>.BIN`；需要模块时把 `.wlm` 放入 `A:\FENESTRA\`（FAT32 卡的文件名主干不超过 8 个字符）。不要把不同版本的 Core 与 Port 混用。

6. **首次启动只验证原厂行为**

   正常情况下 Fenestra 的 `Enable` 默认为 `Off`。先确认相机保留原厂菜单、拍摄与关机行为；随后在 `Modules` 中只启用需要的模块，将 `Enable` 切到下次启动生效并重启。不要在录制中启用或修改模块开关。

7. **升级与模式选择**

   同一 v1.0 card-boot 合约下的 Core / Port / 模块可按上游说明进行卡上更新；从 pre-v1.0 升级时须按上游发布说明成对更新 loader、`BOOT.BIN` 与 Port。需要动态卡启动、Safe Format 或设置保护时使用 card-boot，不要改用功能较弱的 standalone embedded 包。

## 4. 已验证范围

- 上游 Fenestra v1.0 公开了宿主机测试、源码清单校验、Unicorn 平台检查与 `.zplugin` 离线重建/回放校验；`zplugin-inspect` 可核对原厂前像、改动区、CRC-32 与重建后的整幅镜像 SHA-256。
- 上游同时明确：完整实体硬件子系统验收仍在进行中。离线重建、宿主测试与模拟器结果都不等于所有实体机子系统已完成验收。
- 本仓库本次仅为文档与进度同步，没有执行任何刷写、写卡、真实 USB 服务模式或实体机验收，也不把上游测试结果扩展成 Z6III C2.01 的完成结论。

## 5. 恢复与异常处理

- **card-boot 原厂回退**：无卡启动，或卡上缺少有效的 `FENESTRA/BOOT.BIN` 与匹配的 `PORTS/P_<TAG6>.BIN` 时，上游 loader 会绕过扩展并运行原厂固件。
- **AnyZCam Revert**：ZFlashCore 在写入 NOR 前会校验原厂前像 CRC，并在 NAND 回滚日志中记录被触碰扇区的逆操作。出现异常时，按上游说明进入服务模式，用 ZFlashKit 的 **Revert** 或 `ZFlashCli revert` 恢复原厂 NOR。
- **异常关机 / Safe mode**：若卡上残留 `B_<TAG6>.FLG`，下次启动会进入 Safe mode；先确认状态，再通过 Fenestra 菜单清除异常标志。不要手工删除不认识的设置或日志文件。
- **Safe format 不是修卡工具**：card-boot 模式的 `Safe format: On` 只清理媒体目录并保留 `A:\FENESTRA\`；它不是文件系统修复或分区重建。需要真正原厂格式化时按上游说明关闭该选项，但这会删除卡内数据。
- 保留原发布包、`FENESTRA/` 目录与 SHA-256 记录；不要上传包含本地路径、固件或密钥的构建目录。

## 6. 上游依据

- [AnyZCam 安装与 `.zplugin` 交付说明（Fenestra v1.0）](https://github.com/WonderLantern/Fenestra/blob/c88c51d0710f84f50798f618972809796ac30c93/docs/anyzcam.md)
- [Getting started（Fenestra v1.0）](https://github.com/WonderLantern/Fenestra/blob/c88c51d0710f84f50798f618972809796ac30c93/docs/getting-started.md)
- [Testing and compatibility（Fenestra v1.0）](https://github.com/WonderLantern/Fenestra/blob/c88c51d0710f84f50798f618972809796ac30c93/docs/validation.md)
- [Contributing and releases（Fenestra v1.0）](https://github.com/WonderLantern/Fenestra/blob/c88c51d0710f84f50798f618972809796ac30c93/docs/publication.md)
