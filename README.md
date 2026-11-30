# Afu-Link Apple Health

**基于 [xxi-arch/Afu-Link](https://github.com/xxi-arch/Afu-Link) 的扩展 Fork。Afu-Link 原项目及 ESP32-C3 网关基础由原作者 xxi-arch 创作，本仓库保留其提交历史，感谢原作者的工作。**

本分支由 [linzifeng07](https://github.com/linzifeng07) 维护，新增薄荷 B1 体脂秤适配，以及 iPhone 快捷指令同步苹果健康的方案。上游基线为 [`cb20175`](https://github.com/xxi-arch/Afu-Link/commit/cb2017519b436d6c2cebf449e69f05121d15c28f)，原版说明保存在 [UPSTREAM-README](docs/UPSTREAM-README.md)。详细来源见 [致谢与版权说明](NOTICE.md)。

## 这个方案解决什么

称重时由常供电的 ESP32-C3 在本地接收蓝牙数据，不必每次打开阿福 App。iPhone 随后通过快捷指令把记录写入苹果健康，保留原始称重时间。

```mermaid
flowchart LR
    Scale[阿福体脂秤] -->|蓝牙| ESP[ESP32-C3 / 本地历史]
    ESP -->|局域网 HTTP| Phone[iPhone 快捷指令]
    Phone -->|原始称重时间| Health[苹果健康：体重]
```

可选自动化：**每天 21:00 检查手机位置，只在你指定地点周围 200 米内同步；范围外跳过当次运行。** 地点由使用者在自己的 iPhone 上选择。

## 本分支新增

- **薄荷 B1 / BHFC263X**（广播名 `AFU-BH-TZ-B1`）独立协议驱动：FC50 服务、AF45 报文、个人资料握手、历史读取及确认。
- 原始称重时间、记录持久化、历史重放去重。
- 苹果健康 `claim → 写入健康 → ack` 流程，领取状态保存在 NVS。中断后保留待核对状态，避免不确定情况下自动重写。
- 两个可导入的完整快捷指令：普通同步版、指定地点同步版。导入时填写自己的设备地址；定点版还需选择地点。
- 网页下载入口、同步状态及异常核对按钮。
- LuatOS CORE-ESP32C3 Type-C 简易版的 USB CDC 配置。

上游的 AFU-WL / Welland 支持、Web 历史、Home Assistant REST 接入和 OTA 功能保留，说明见 [上游 README](docs/UPSTREAM-README.md)。

## 硬件与已验证范围

| 项目 | 状态 |
| --- | --- |
| LuatOS CORE-ESP32C3，ESP32-C3 / 4 MB Flash | 实机使用 |
| B1 / BHFC263X 连接、称重记录接收 | 实机验证 |
| 原始称重时间、重启后保留、历史重放去重 | 实机验证 |
| iPhone 手动写入苹果健康并确认完成 | 使用者已确认 |
| 通用版快捷指令的地址/地点导入问题 | 文件结构检查通过，待更多 iPhone 验证 |
| 每天 21:00 + 地点条件自动运行 | 已提供方案，手机设置及实测仍需完成 |
| 锁屏定位和写入苹果健康 | **尚未验证，不能保证无人值守执行** |

B1 当前同步的是**体重**，同时保存原始阻抗。尚未实现 B1 官方体脂算法，不套用 Welland 的身体组成公式，也不向苹果健康写入推算的 B1 体脂率。

## 安装固件

需要 Git、Python 和 PlatformIO：

```sh
git clone https://github.com/linzifeng07/Afu-Link-Apple-Health.git
cd Afu-Link-Apple-Health
python -m pip install platformio==6.2.0
```

1. 复制 `src/secrets.example.h` 为 `src/secrets.h`，仅在本地填写 2.4 GHz Wi-Fi 和 OTA 密码。该文件已被 Git 忽略。
2. 连接自己的 ESP32-C3，确认目标芯片及 4 MB Flash，并在覆盖原固件前备份。
3. 编译：`pio run -e usb`。
4. 确认串口后上传：`pio run -e usb -t upload --upload-port COMx`。Windows 的 `COMx` 或 macOS/Linux 的设备路径按实际情况填写。
5. 在路由器或串口日志查看设备 IP，用同一局域网的手机打开设备网页。支持 mDNS 的网络也可尝试 `http://afu-a1.local/`。
6. 在网页保存个人资料；B1 的完整握手需要这些资料。退出手机上可能占用秤蓝牙连接的 App，然后完成一次称重，检查设备网页是否收到记录。

无需把个人资料或 Wi-Fi 密码提交到 GitHub。仓库中的固件源码和快捷指令不包含维护者的本地配置或实际称重记录。此发布不提供带个人 Wi-Fi 信息的预编译固件。

## 导入苹果健康快捷指令

推荐在刷好固件后，从设备网页「苹果健康同步」下载。也可在 iPhone Safari 下载：

- [普通同步版](https://raw.githubusercontent.com/linzifeng07/Afu-Link-Apple-Health/main/web/afu-health.shortcut)
- [指定地点同步版](https://raw.githubusercontent.com/linzifeng07/Afu-Link-Apple-Health/main/web/afu-health-location.shortcut)

添加时填写设备根地址（不带末尾斜杠），例如 `http://afu-a1.local`；mDNS 不可用时填写路由器显示的设备 IP。定点版还会要求选择地点，不要把地点填写到 GitHub Issue 中。

首次手动运行并完成局域网、定位（定点版）和健康写入授权。每次最多同步 5 条；没有新记录则结束。更多步骤、定时设置、异常恢复见 [iPhone 配置指南](docs/apple-health.md)。

**21:00 的个人自动化不能随分享文件自动安装，必须在自己的 iPhone 设置一次。** 运行时手机需能访问开发板，建议为开发板保留固定 DHCP 地址。

## 数据流程与边界

- 秤的采集和历史保存在开发板；iPhone 负责写入苹果健康，开发板不直接访问 HealthKit。
- 设备端保存原始时间和确认游标。已确认记录不会再次领取；写入后未收到确认时需要人工核对，不承诺跨设备事务的绝对“恰好一次”。
- 当前网页及同步接口使用局域网 HTTP，没有访问认证。仅用于受信任的局域网，不应将端口转发到公网。
- 签名快捷指令只包含通用工作流。可审查的未签名 plist、对应 SHA-256 和签名来源位于 [shortcuts/](shortcuts/)。导入后填写的地址、地点和实际健康数据不会交给签名服务。

## 开发与来源

- Web 源码：`web/`，编译时嵌入固件。
- B1 协议和驱动：`src/b1_protocol.h`、`src/b1_receiver.cpp`。
- 健康同步接口：`src/health_sync.cpp`；[接口文档](docs/health-api.md)。
- B1 公共固定报文的编译期检查：`src/b1_protocol_checks.cpp`，不使用个人称重抓包。
- 快捷指令校验：`python scripts/verify_shortcuts.py`。
- [原创项目、协议参考及许可说明](NOTICE.md)。

本分支是社区扩展，与蚂蚁阿福、薄荷健康及 Apple 无官方关联。
