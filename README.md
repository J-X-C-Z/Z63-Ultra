# Z63-Ultra

Nikon Z6III（EXPEED 7，支持 **C2.00** / **C2.01**）自研扩展插件仓库。

采用 **「核心逻辑（`core/`）与加载器适配层（`adapters/`）完全解耦」** 的架构：
- **现阶段（C2.00）**：通过 `adapters/nloader/` 编译打包为 **`.nlb`**，直接在当前机身已安装的 `NLoader`（`z6iii-nloader-c200.zplugin`）上运行与实测。
- **后续（C2.01 / Fenestra 大版本）**：核心代码无需重写，只需切换到 `adapters/fenestra/` 重打包为 **`.wlm`**（或配合 `AnyZcam/ZFlashCore` 打成 `.zplugin`）。

## 目录结构

| 目录 | 说明 |
|---|---|
| `include/z63_fw_addrs.h` | Z6III **C2.00 / C2.01** 双版本固件地址宏（通过 `-DZ63_FW_200` 或 `-DZ63_FW_201` 切换） |
| `include/z63_platform.h` | 与加载器无关的统一平台接口（日志、卡文件读写、UI、时间、Hook） |
| `core/gyro_gcsv/` | 陀螺仪 / IBIS `.gcsv` 伴随文件编码器与 `e-VR +0x1210` 12B 数据块解析 |
| `core/c30_nef/` | C30 / C15 高速连拍开放 NEF 预拍摄控制逻辑与运行时补丁描述 |
| `adapters/nloader/` | NLoader `.nlb` 适配入口与构建脚本（对接 `C:\WorkSpace\NLoader\sdk`） |
| `adapters/fenestra/` | Fenestra `.wlm` 预留适配层 |
| `tests/` | 宿主机单元测试（不依赖真机即可验证 `core/` 业务逻辑） |

## 切换固件版本

编译时通过宏选择目标固件版本：
- `-DZ63_FW_200`：目标为 **Z6III C2.00**（当前 `NLoader` 默认实机环境）
- `-DZ63_FW_201`：目标为 **Z6III C2.01**（后续对齐 `z63patch` 环境）
