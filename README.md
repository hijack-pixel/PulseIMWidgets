# PulseIMWidgets

PulseIMWidgets 是一个基于 Qt 6 的桌面即时通讯原型项目，重点放在本地持久化、实时消息同步、群聊协作，以及面向安全的消息与文件存储。

项目由 Qt Widgets 客户端、轻量级 Node.js WebSocket 服务端、SQLite 本地数据存储、群聊工作流、消息状态跟踪，以及应用层消息/文件加密共同组成。它不是一个“只有界面壳子”的演示，而是尽量往更完整的工程作品方向推进的一套 IM 桌面程序。

## 项目概述

当前版本已经支持：

- 账号注册与登录
- 单聊与群聊
- delivered / read / recall 状态跟踪
- 基于 SQLite 的本地消息持久化
- 通过 WebSocket 回放 room.history
- 聊天记录搜索
- 消息与文件的加密存储
- 多窗口联调、自动重连与发布版运行

## 技术栈

- 客户端：C++17、Qt 6 Widgets、Qt SQL、Qt WebSockets
- 服务端：Node.js、`ws`
- 数据库：SQLite
- 密码安全：Argon2id
- 消息加密：AES-256-GCM
- 构建系统：CMake + MSBuild / Visual Studio Generator
- 目标平台：Windows

## 架构设计

项目已经从早期较重的 `MainWindow` 结构逐步拆分为更清晰的客户端模块。

### 客户端模块

- `mainwindow.*`
  - 负责界面协调、事件绑定、视图更新和整体交互流程
- `network/websocketclient.*`
  - 负责 WebSocket 连接管理与 JSON 消息收发
- `services/databasemanager.*`
  - 负责 SQLite 连接初始化与表结构迁移
- `services/messagerepository.*`
  - 负责消息、草稿、会话 key 等高频持久化读写
- `services/userrepository.*`
  - 负责登录、注册、用户查询与密码哈希迁移
- `services/grouprepository.*`
  - 负责建群、成员管理、群主查询与群数据持久化
- `services/cryptoservice.*`
  - 负责 Argon2id 哈希以及 AES-GCM / 旧版密文兼容处理
- `services/fileservice.*`
  - 负责文件内容加密、文件名保护、临时解密文件清理
- `services/chatservice.*`
  - 负责聊天业务规则，例如状态文案、会话预览、room 映射、解密展示文本

### 服务端模块

- `server/server.js`
  - WebSocket 服务端
  - room 加入 / 离开
  - room.history 回放
  - 在线状态快照
  - 群成员同步
  - 每个 room 的 session key 分发

### 数据文件

- `data/pulseim_widgets.db`
  - 客户端本地 SQLite 数据库
- `data/room_histories.json`
  - 服务端持久化的 room 历史记录
- `data/room_keys.json`
  - 服务端持久化的 room 级 session key
- `data/uploads/`
  - 加密后的上传文件二进制内容

## 核心功能

### 1. 账号系统

- 基于本地 SQLite 的账号登录
- 新用户注册与输入校验
- 默认演示账号支持
- `userId` 与 `displayName` 分离

默认测试账号：

- `Lin / 123456`
- `Alex / 123456`
- `Cindy / 123456`
- `pulseim / 123456`

### 2. 单聊功能

- 本地发送消息并持久化
- 基于 WebSocket 的实时消息同步
- 正在输入提示（typing）
- delivered 回执
- read 回执
- 失败消息重发
- 消息撤回

### 3. 群聊功能

- 默认群与用户自建群
- 群成员关系持久化
- 添加成员 / 移除成员
- 退群
- 解散群
- 群系统消息
- 在线客户端群成员同步
- 服务端群访问权限检查

### 4. 消息状态机

发送消息支持比较完整的状态流转：

`sending -> success -> delivered -> read`

额外状态还包括：

- `failed`
- `recalled`

这些状态会存进 SQLite，并在应用重启后恢复显示。

### 5. 搜索功能

- 联系人 / 会话列表过滤
- 当前会话内消息搜索
- 按消息命中进行全局会话筛选
- 消息气泡内关键词高亮

## 安全设计

这个项目已经引入了比较实用的安全增强，但也明确保持边界清晰：它比一般课程演示更扎实，但还不是像 Signal 那样完整的生产级端到端加密协议。

### 密码存储

用户密码使用 **Argon2id** 存储。

客户端会把标准编码后的哈希串写入 `users.password_hash`，例如：

```text
$argon2id$v=19$m=65536,t=3,p=1$...
```

这个编码串中已经包含：

- 算法标识
- 版本
- 内存成本
- 时间成本
- 并行度
- salt
- hash

旧账号仍然可以兼容验证，并在合适时迁移到新格式。

### 消息加密

文本消息在客户端侧使用 **AES-256-GCM** 加密。

特点如下：

- 每条消息使用新的随机 nonce
- 密文包含认证信息
- 存储格式带版本前缀（`aead1:...`）
- 服务端只转发密文
- SQLite 中存储的是密文消息体，而不是明文正文

旧版 `cipher:...` 消息仍然可以通过兼容逻辑继续读取。

### Room Session Key

服务端会为每个 room 维护一把随机 session key。

- 按 room 生成
- 持久化到 `data/room_keys.json`
- 在 `room.joined` 和 `room.history` 中发给客户端
- 客户端本地存入 `conversation_keys` 表

这比早期直接从会话标识派生 key 的方式更合理，也使每个会话拥有稳定的随机密钥。

### 文件安全

文件链路也做了保护：

- 文件内容在落盘前加密
- 加密后的上传内容以随机 `.bin` 文件保存
- 显示文件名在写数据库前会加密
- 打开文件时才临时解密
- 应用退出时会清理临时解密文件

### 日志脱敏

日志中对敏感内容做了脱敏处理：

- 不记录 session key
- 不记录明文消息正文
- 文件传输事件中不记录原始文件名

## WebSocket 协议亮点

当前协议基于 JSON，主要消息类型包括：

- `hello`
- `hello.ack`
- `room.join`
- `room.joined`
- `room.leave`
- `room.history`
- `chat.message`
- `chat.ack`
- `chat.typing`
- `chat.delivered`
- `chat.read`
- `chat.recall`
- `group.membership`
- `presence.snapshot`

几个比较有代表性的协议设计点：

- 消息双 ID 机制
  - `localId`：客户端本地待确认跟踪
  - `messageId`：服务端下发的稳定消息 ID
- 进入 room 后自动回放历史
- 服务端按 room 分发 session key
- 群聊支持基于成员关系的访问控制

## 本地数据库设计

客户端本地数据库核心表包括：

- `messages`
- `conversation_drafts`
- `conversation_keys`
- `users`
- `groups`
- `group_members`

### `messages` 表主要保存

- 会话 ID
- 发送者 ID 和显示名
- 加密后的消息正文
- 加密后的文件名
- 文件路径
- 消息类型
- 本地消息 ID
- 服务端消息 ID
- 状态
- delivered 时间
- read 时间
- 撤回状态
- 已读状态
- 创建时间

## 构建与运行

### 运行环境

- Qt 6（至少包含以下模块）
  - Widgets
  - Sql
  - WebSockets
- CMake 3.16+
- Visual Studio / MSBuild（Windows）
- 源码运行服务端时需要 Node.js

### 构建客户端

在项目根目录执行：

```powershell
cmake -S . -B build
cmake --build build --config Debug
```

客户端调试版可执行文件位置：

```text
build/Debug/PulseIMWidgets.exe
```

### 构建 Release 版本

项目已提供辅助脚本：

```powershell
.\scripts\build_release.ps1
```

生成位置：

```text
build-release/Release/PulseIMWidgets.exe
```

当前脚本使用项目本机配置好的 Qt 6.9.3 MSVC 工具链：

```text
E:\QT\6.9.3\msvc2022_64
```

### 源码方式运行服务端

在项目根目录执行：

```powershell
cd server
node server.js
```

默认服务端地址：

```text
ws://127.0.0.1:8765
```

### 源码方式运行客户端

在项目根目录执行：

```powershell
.\build\Debug\PulseIMWidgets.exe
```

如果要做多窗口联调，可以重复打开客户端 exe。

## Windows 打包发布

为了生成可分发的 Windows 运行目录，可以执行：

```powershell
.\scripts\package_release.ps1
```

这个脚本会完成以下工作：

1. 构建 Release 客户端
2. 创建 `dist/PulseIMWidgets`
3. 复制 `PulseIMWidgets.exe`
4. 运行 `windeployqt`
5. 打包服务端为 `PulseIMServer.exe`
6. 复制 `server/` 目录作为后备运行资源
7. 复制 `data/` 目录
8. 生成辅助脚本：
   - `run_server.ps1`
   - `run_client.ps1`

### 发布目录

打包完成后，发布目录为：

```text
dist/PulseIMWidgets
```

### 发布版运行方式

进入发布目录后可以这样运行：

```powershell
cd .\dist\PulseIMWidgets
.\run_server.ps1
.\run_client.ps1
```

在发布版中：

- `run_server.ps1` 会优先启动 `PulseIMServer.exe`
- 因此终端用户**不需要单独安装 Node.js**

此外，当前客户端也支持在发布目录下自动尝试拉起本地 `PulseIMServer.exe`，从而提升直接双击客户端 exe 的体验。

## 建议测试流程

### 基础聊天

1. 启动服务端
2. 打开两个客户端窗口
3. 使用两个不同账号登录
4. 双向发送私聊消息
5. 验证 delivered / read 状态变化

### 群聊流程

1. 建立群聊
2. 添加成员
3. 发送群消息
4. 移除成员
5. 确认被移除成员失去访问权限
6. 测试退群 / 解散群行为

### 安全验证

1. 注册新用户并查看 `users.password_hash`
2. 查看 `messages.body`，确认存储的是密文
3. 查看 `data/uploads/`，确认保存的是加密 `.bin` 文件
4. 查看 `data/room_keys.json`，确认每个 room 都有 session key

### 搜索验证

1. 使用左侧搜索框筛联系人、会话名或历史消息关键词
2. 使用聊天头部搜索框在当前会话内搜索
3. 确认消息气泡中的命中关键词高亮

## 当前限制

虽然项目已经比普通演示版更完整，但目前仍有一些边界：

- 还不是完整的公钥型端到端加密协议
- room session key 由服务端分发，而不是点对点协商
- 当前全局搜索依赖客户端侧解密与扫描，而不是专门的加密索引
- 历史消息分页尚未实现
- 发布版双击即连通体验虽然已增强，但仍需要继续做更多健壮性验证

## 后续可优化方向

- 历史消息分页与懒加载
- 独立的全局搜索结果面板
- 更完整的发布版自启动与运行体验
- README 截图、架构图、数据库结构图补充
- 客户端 / 服务端一键总启动入口
- 更正式的端到端密钥协商设计

## 项目目标

PulseIMWidgets 希望展示的是：一个 Qt 桌面 IM 项目可以不止停留在“界面能跑”，而是逐步演进成一套更像工程作品的系统，具备：

- 本地持久化
- 实时通信协议
- 群聊工作流
- 安全感知型存储
- 服务层 / 仓库层 / 网络层分离

如果你要从代码开始阅读，建议按这个顺序看：

1. `mainwindow.cpp`
2. `services/`
3. `network/websocketclient.*`
4. `server/server.js`
