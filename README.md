# tgAutoCheckin

Windows 托盘版 Telegram 定时签到工具，使用 C++17 与 Win32 API，本地直接连接 Telegram DC，不依赖 BotFather 或 Telegram API 申请。

## 功能

- 托盘常驻，关闭主窗口只隐藏到托盘
- 多个签到条目：每个条目有独立的目标用户名、消息内容、发送方式、时区和每日发送记录
- 固定时间（24 小时制 `HH:MM`）或指定范围 `[开始, 结束]` 内随机取一个分钟，只在范围内触发
- 每条可选择 IANA 时区（如 `Asia/Shanghai`、`America/New_York`、`UTC`），时间按所选时区计算，支持夏令时
- 用 Telegram 官方客户端扫码登录，内置 Telegram Desktop 客户端凭据
- 首次启动且没有 C++ 会话时，自动只读导入旧版 Python TUI 的 Telethon 会话（`%LOCALAPPDATA%\TGCheckin\<session_name>.session`）
- 二维码过期自动刷新，支持登录令牌跨数据中心迁移
- 支持两步验证密码（SRP）
- 每日同一时间只发送一次，当天已发送则跳过
- 账号密码仅用于本次两步验证，不落盘；会话文件与配置保存在 `%LOCALAPPDATA%\tgAutoCheckin`
- 界面、二维码、日志全部使用 Unicode（Wide API + UTF-8 源码）

## 目录结构

```
src/
  util.*        基础工具与 UTF-8/Wide 转换
  crypto.cpp    AES-IGE、SHA、PBKDF2、大整数模幂
  tl.*          TL 序列化/反序列化基础
  mtproto.*     MTProto TCP full 传输、DH 握手、加密消息、RPC
  telegram.*    Telegram API 请求构造与响应解析
  config.*      多条目配置、账号状态、会话持久化
  scheduler.*   时区映射、UTC 规划与范围内随机时间
  worker.*      后台线程：连接、扫码登录、按条目定时发送
  qrwnd.*       二维码窗口（GDI 绘制）
  gui.*         Win32 主窗口与托盘
  winmain.cpp   入口
  resource.rc   图标与版本信息
res/
  app.ico       托盘图标
tests/
  selftest.cpp  加密单元自测与网络握手自测
third_party/    第三方库（mbedtls、zlib、qrcodegen、nlohmann json）
```

## 构建

需要 Visual Studio 2022（MSVC v143）与 CMake 3.20+。

```bat
call "D:\software\VisualStudio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target tgAutoCheckin
```

生成 `build/tgAutoCheckin.exe`（Windows GUI 子系统）。

推送 `v*` 标签或手动触发 `build-release` 工作流时，GitHub Actions 会用 MSVC 构建并运行单元测试，把 `tgAutoCheckin.exe`、压缩包和 `SHA256SUMS.txt` 上传到对应 Release 附件；手动触发的构建只上传工作流产物，不创建 Release。

`-DTGC_BUILD_TESTS=ON`（默认）会额外构建 `tg-selftest`：

```bat
build\tg-selftest.exe unit
build\tg-selftest.exe net
```

`unit` 验证 SHA1、SHA256、PBKDF2、AES-IGE 向量、模幂、时区换算、夏令时、固定/随机时间规划和每条每日去重；`net` 需要能直连 Telegram DC，用来自测握手、`GetConfig`、`GetState` 与二维码登录令牌导出。

## 使用

1. 运行 `tgAutoCheckin.exe`，主窗口左侧列出所有条目。首次启动默认一个条目：`@zakadeep_bot`、`/checkin`、固定时间 `09:00`、`Asia/Shanghai`。
2. 点“扫码登录”，弹出二维码窗口。用已登录 Telegram 账号的手机客户端扫码并确认。
3. 二维码过期会自动刷新；登录成功后状态栏显示账号。
4. 左侧“添加条目”/“删除条目”管理多个条目；选中某条后在右侧修改目标用户名、消息、发送方式、时间和时区，再点“保存设置”。切换条目时未保存的修改会先记在本次界面会话中，点保存后写入配置。
5. “固定时间”只使用发送时间；“范围内随机”使用开始时间和结束时间，结束不能早于开始。
6. 关闭窗口只隐藏到托盘。右键托盘图标可打开主界面、立即发送、重新扫码登录或退出。
7. “立即发送”发送当前选中条目的目标与消息，不受每日定时限制，也不会改变该条目的每日定时记录。

## 定时规则

- 每个条目按自己的时区每天安排一次；固定时间落在夏令时跳过的时段时顺延到下一个有效分钟。
- 固定时间到点触发；随机时间在 `[开始, 结束]` 内随机取一个分钟，只在该分钟触发。错过随机窗口时顺延到下一天，不会在范围外补发。
- 随机结果在生成时写入 `config.json` 的 `planned_utc`，重启后保持同一发送时间。
- 每个条目按自己的时区同一自然日只发送一次；发送成功记录在该条目的 `last_send_date`。
- 固定时间启动时如果已过设定时间且当天未发送，会立即补发一次。
- 仅当会话有效时执行定时发送；会话失效会在日志显示“未登录”，需要重新扫码。
- 启动时遇到网络异常只保留本地会话等待重试，只有 Telegram 明确返回 `AUTH_KEY_UNREGISTERED` 或 `AUTH_KEY_INVALID` 才清除会话。

## 配置文件

位置：`%LOCALAPPDATA%\tgAutoCheckin\`

- `config.json`：`entries` 数组，每项含 `id`、`target`、`message`、`random_time`、`start_time`、`end_time`、`zone`（IANA 时区名）、`last_send_date`、`planned_utc`（当前计划的 UTC 秒）
- `state.json`：`logged_in`、`self_username`、`self_name`
- `session.json`：MTProto auth key、DC 信息、数据中心列表

旧版单条配置（`target`、`message`、`send_time`）可读取，会自动转为默认本机时区的单条目配置。旧版 Python TUI 会话若服务器仍然认可则直接复用，不需要重新扫码；已被服务器吊销的会话仍然需要扫码。

删除 `session.json` 后重启即可退出登录，需要重新扫码。

## 网络与协议

- 直接用 TCP full 连接 Telegram 数据中心，默认 DC2 `149.154.167.51:443`，握手后从 `help.GetConfig` 读取 DC 列表，扫码登录需要迁移时按目标 DC 重新握手。
- MTProto 2.0：AES-256-IGE、SHA-256 密钥派生、gzip 解压、RPC 错误解析。
- 登录令牌使用 `auth.ExportLoginToken` / `auth.ImportLoginToken`；两步验证使用 `account.GetPassword` 与 `auth.CheckPassword`。
- 发送使用 `contacts.ResolveUsername` + `messages.SendMessage`。

## 已知限制

- 仅支持 Windows 10/11 x64 与 MSVC 构建。
- 不处理 Telegram 推送更新，仅做请求-响应收发；长时间空闲靠 `PingDelayDisconnect` 与断线重连维持。
- 目标只按用户名解析为 Telegram 用户（含机器人）；群组/频道暂不提供入口。
- 二维码窗口与主界面为原生 Win32 控件，无高 DPI 适配缩放之外的多显示器适配。

## 许可

Apache License 2.0，见 [LICENSE](LICENSE)。第三方组件许可见 [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt)。
