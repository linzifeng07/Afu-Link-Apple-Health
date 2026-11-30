# 来源、致谢与版权说明

## 原创项目

本仓库是 **[xxi-arch/Afu-Link](https://github.com/xxi-arch/Afu-Link)** 的 Fork，保留原始 Git 提交历史。ESP32-C3 网关基础、AFU-WL / Welland 协议支持、身体组成估算、Web 界面、历史存储、Home Assistant 接入及 OTA 基础来自上游，应归功于原作者及其贡献者。

扩展基线：`cb2017519b436d6c2cebf449e69f05121d15c28f`。上游原 README 保存在 [docs/UPSTREAM-README.md](docs/UPSTREAM-README.md)。本分支不将上述已有工作宣称为自己的原创。

本分支由 [linzifeng07](https://github.com/linzifeng07) 维护，新增 B1 适配、苹果健康同步接口及快捷指令、指定地点条件与每日定时配置说明。新增工作不代表上游作者认可或维护本分支。

## B1 协议参考

薄荷 B1 的协议与会话实现参考 **[BruceZhang1993/OHealthDeviceBridge](https://github.com/BruceZhang1993/OHealthDeviceBridge)** 的协议研究。原项目采用 MIT 许可证，对应版权及许可全文保存在 [licenses/OHealthDeviceBridge-MIT.txt](licenses/OHealthDeviceBridge-MIT.txt)，适用于相应引用和改编部分。

亦参考 [oliexdev/openScale](https://github.com/oliexdev/openScale) 中 Afu B1 的协议行为说明；本分支未复制其 GPL 驱动实现。

## 快捷指令工具

工作流初始构造使用 [Hyunki6040/shortcut-forge](https://github.com/Hyunki6040/shortcut-forge) 的构建工具，发布的工作流内容可在 `shortcuts/*.unsigned.plist` 审查。

可导入文件由 [Shortcuty 签名服务](https://sign.shortcuty.app) 签名。签名时只有通用工作流，地址与地点由接收者在自己的 iPhone 添加时填写。签名服务不接收实际称重记录、健康资料、Wi-Fi 密码或使用者选择的地点。

## 许可范围

截至本分支发布时，上游基线没有仓库级 LICENSE。本 Fork 保留上游版权和来源，不为上游代码另行授予 MIT 或其他仓库级许可；不要将本仓库理解为对全部上游代码的重新授权。依赖及引用项目各自的许可仍适用于其对应部分。
