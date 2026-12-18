# 参考仓库清单

更新于 2026-12-18。本清单从 `Z-Firmware-Analysis` 的 `REFERENCES.md`（核对到 `origin/main` `ac70200`）提取，并补充本仓库文档直接引用的模型与安装工具。全部条目已通过 GitHub 公开页面核对可访问性、用途和许可证元数据；默认只提供链接，不搬运上游代码、模型或固件。

许可证以各上游仓库的 `LICENSE`、`NOTICE` 或 `README` 为准。未声明统一许可证的仓库仅列出链接，不表示可以复制其代码或资产。

| 参考仓库 | 主要用途 | 许可证 / 来源备注 |
|---|---|---|
| [Ran-ying/Z63](https://github.com/Ran-ying/Z63) | EXPEED 7 固件容器与解密思路参考 | MIT；`Z-Firmware-Analysis` 索引 |
| [WonderLantern/z63-qemu](https://github.com/WonderLantern/z63-qemu) | Z6III QEMU 补丁与工具链，用于离线模拟和 PTP 调试参考 | 仓库未发现顶层许可证；面向 QEMU 的派生使用须按 QEMU GPL-2.0 核实；`Z-Firmware-Analysis` 索引 |
| [71031123/z63-qemu](https://github.com/71031123/z63-qemu) | `nikon-z63-s31` 全硬件基线、虚拟存储与显示/录制扩展参考 | GPL-2.0；`Z-Firmware-Analysis` 索引 |
| [WonderLantern/nikon-fw-key-tool](https://github.com/WonderLantern/nikon-fw-key-tool) | 早期 Nikon 固件密钥方案对照研究 | GPL-3.0；`Z-Firmware-Analysis` 索引 |
| [RdWing/z63patch](https://github.com/RdWing/z63patch) | Z6III 固件补丁结构、菜单与功能实现参考；上游注明模拟器研究 `DO_NOT_FLASH` | AGPL-3.0-only；`Z-Firmware-Analysis` 索引 |
| [WonderLantern/Fenestra](https://github.com/WonderLantern/Fenestra) | 相机固件扩展运行时、`.wlm` 模块 SDK、AnyZCam 打包与安装文档 | CC BY-NC-SA 4.0，附 `EXCEPTIONS.md` 商业摄影许可；`Z-Firmware-Analysis` 索引 |
| [XinmiaoZhao/NikonFirmwarePatch](https://github.com/XinmiaoZhao/NikonFirmwarePatch) | Z8 C3.11 社区补丁与功能行为参考 | GPL-3.0；`Z-Firmware-Analysis` 索引 |
| [ShiSheng233/NLoader](https://github.com/ShiSheng233/NLoader) | EXPEED 7 扩展加载器、SDK、CLI 与机型配置 | MIT + Commons Clause，属于 source-available 而非 OSI 开源；`Z-Firmware-Analysis` 索引 |
| [ShiSheng233/NLoader-apps](https://github.com/ShiSheng233/NLoader-apps) | NLoader 示例应用与插件 | 当前仓库未声明顶层许可证；仅链接参考；`Z-Firmware-Analysis` 索引 |
| [AnyZcam/ZFlashCore](https://github.com/AnyZcam/ZFlashCore) | AnyZCam 免密钥安装、校验与回滚核心 | CC BY-NC-SA 4.0；`Z-Firmware-Analysis` 索引 |
| [AnyZcam/zplugin-examples](https://github.com/AnyZcam/zplugin-examples) | SAPLUGIN v6/v7 `.zplugin` 格式与示例 | AGPL-3.0；`Z-Firmware-Analysis` 索引 |
| [AnyZcam/ZFlashKit](https://github.com/AnyZcam/ZFlashKit) | ZFlashKit 桌面安装与回退工具 | CC BY-NC-SA 4.0；`Z-Firmware-Analysis` 索引 |
| [AnyZcam/ZFlashCli](https://github.com/AnyZcam/ZFlashCli) | ZFlashCli 命令行安装、信息检查与回退工具 | CC BY-NC-SA 4.0；Fenestra 公开安装文档引用 |
| [AnyZcam/cardtool](https://github.com/AnyZcam/cardtool) | AnyZCam 启动卡工具与 MBR 转换 | CC BY-NC-SA 4.0；Fenestra 公开安装文档引用 |
| [WonderLantern/z30-sapp](https://github.com/WonderLantern/z30-sapp) | Nikon Z30 裸机 SAPP 引导参考 | MIT；`Z-Firmware-Analysis` 索引 |
| [WonderLantern/e7-bird-network](https://github.com/WonderLantern/e7-bird-network) | `resource744` 鸟类识别网络的 CPU 复现与验证参考 | 未声明统一软件许可；`NOTICE` 明确模型资产不附统一许可，仅链接，不复制资产；`Z-Firmware-Analysis` 索引 |
| [WonderLantern/zr-qemu](https://github.com/WonderLantern/zr-qemu) | Nikon ZR 独立 QEMU 仿真器 | GPL-2.0；`Z-Firmware-Analysis` 索引 |
| [RdWing/z8-qemu](https://github.com/RdWing/z8-qemu) | Nikon Z8 C3.11 QEMU 仿真器 | GPL-2.0；`Z-Firmware-Analysis` 索引 |
| [PIPA12344/Fenestra-Z8-C311-source](https://github.com/PIPA12344/Fenestra-Z8-C311-source) | Nikon Z8 C3.11 Fenestra 移植源码与工具链参考 | CC BY-NC-SA 4.0，附商业摄影例外；`Z-Firmware-Analysis` 索引 |
| [QHXWL/zf-burst-precapture](https://github.com/QHXWL/zf-burst-precapture) | Nikon Zf C3.01 Fenestra 连拍/预拍模块参考；原索引 `zf-burst` 已重定向至此 | CC BY-NC-SA 4.0；`Z-Firmware-Analysis` 索引 |
| [QHXWL/zf-topscreen](https://github.com/QHXWL/zf-topscreen) | Nikon Zf C3.01 肩屏电量、连拍与剩余张数模块参考；原 `zf-topbatt` 目前重定向到同一仓库 | CC BY-NC-SA 4.0；`Z-Firmware-Analysis` 索引 |
| [JKWTCN/z7ii-extensions](https://github.com/JKWTCN/z7ii-extensions) | Nikon Z7 II（EXPEED 6）固件扩展参考 | MIT；`Z-Firmware-Analysis` 索引 |
| [PuzzleFF/zfc-patchkit](https://github.com/PuzzleFF/zfc-patchkit) | Nikon Zfc 功能补丁工具参考 | MIT；`Z-Firmware-Analysis` 索引 |
| [YCX81/expeed7-models](https://github.com/YCX81/expeed7-models) | EXPEED 7 主体识别模型研究与模型文件说明 | 仓库未检测到顶层统一许可证；`README` 仅标注 `measurement/` 为 AGPL-3.0-only，模型/权重按上游单独条款处理；Z63-Ultra 文档引用 |

## 使用边界

- 清单不构成代码、模型权重、固件或安装包的再分发许可。
- `z63patch`、`Fenestra`、`NLoader` 等项目的许可条件不同；将上游代码并入本仓库前必须逐文件核对。
- 上游仓库里的固件样例、模型权重、字体、密钥和生成产物均不由本仓库托管，也不得复制进本仓库。
