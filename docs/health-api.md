# 局域网健康同步接口

以下路径相对于开发板根地址。接口使用局域网 HTTP，尚未提供认证，只适用于受信任网络。

| 方法与路径 | 用途 |
| --- | --- |
| `GET /api/health/status` | 返回 `ready`、`inProgress`、`needsReview`、`hasSynced` 布尔状态 |
| `POST /api/health/claim` | 领取最早的一条尚未确认的非删除记录；空请求体 |
| `POST /api/health/ack` | 健康写入后，以表单字段 `ticket` 确认 |
| `POST /api/health/review` | 领取超过 120 秒后，以表单 `action=confirmed` 或 `action=retry` 核对处理 |

领取成功时 `ready=true`、`result=record`，并返回 `weight`（kg）、`date`（原始称重 UTC ISO 8601，带 `Z`）及随机 `ticket`。没有待同步记录时 `result=empty`；已有未确认领取时返回 `busy` 或 `review`。这些非记录响应不提供体重和日期。

客户端必须显式判断 **`result == record`** 再处理记录，不能仅凭 ticket 变量是否“有值”判断；快捷指令对空内容的判断可能与预期不同。日期解析失败时不写入、不确认。

领取状态先持久化到 NVS，才返回记录。健康写入成功后才提交 ack；重复提交最近一次成功的 ticket 可幂等确认，错误 ticket 返回 409。发生歧义中断时保留领取状态，等待使用者在健康 App 核对。不要为探测连通性调用 claim；状态探测使用 GET status。

本实现面向单个 iPhone / 单套健康记录游标，不支持为多个用户分别维护独立同步进度。一次快捷指令最多同步 5 条记录。
