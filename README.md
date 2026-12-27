# tgAutoCheckin

Windows 托盘版 Telegram 定时签到工具，使用 C++17 与 Win32 API，本地直接连接 Telegram DC，不依赖 BotFather 或 Telegram API 申请。

## 功能

- 托盘常驻，关闭主窗口只隐藏到托盘
- 自定义目标用户名、消息内容、每日发送时间（24 小时制 `HH:MM`）
- 用 Telegram 官方客户端扫码登录，内置 Telegram Desktop 客户端凭据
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
  config.*      配置、状态、会话持久化
  worker.*      后台线程：连接、扫码登录、定时发送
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

`-DTGC_BUILD_TESTS=ON`（默认）会额外构建 `tg-selftest`：

```bat
build\tg-selftest.exe unit
build\tg-selftest.exe net
```

`unit` 验证 SHA1、SHA256、PBKDF2、AES-IGE 向量与模幂；`net` 需要能直连 Telegram DC，用来自测握手、`GetConfig`、`GetState` 与二维码登录令牌导出。

## 使用

1. 运行 `tgAutoCheckin.exe`，主窗口列出目标用户名、消息内容、发送时间，默认 `@zakadeep_bot`、`/checkin`、`09:00`。
2. 点“扫码登录”，弹出二维码窗口。用已登录 Telegram 账号的手机客户端扫码并确认。
3. 二维码过期会自动刷新；登录成功后状态栏显示账号。
4. 修改目标用户名、消息、发送时间后点“保存设置”。
5. 关闭窗口只隐藏到托盘。右键托盘图标可打开主界面、立即发送、重新扫码登录或退出。
6. “立即发送”不受每日定时限制，发送成功会写入 `state.json` 的 `last_send_date`，当天定时任务不会再重复发送。

## 定时规则

- 按本机本地时间每天 `HH:MM` 触发；目标用户名、消息、时间可在界面修改。
- 同一自然日只自动发送一次。
- 启动时如果已通过设定时间且当天未发送，会立即补发一次。
- 仅当会话有效时执行定时发送；会话失效会在日志显示“未登录”，需要重新扫码。

## 配置文件

位置：`%LOCALAPPDATA%\tgAutoCheckin\`

- `config.json`：`target`、`message`、`send_time`（`HH:MM`）
- `state.json`：`last_send_date`、`logged_in`、`self_username`、`self_name`
- `session.json`：MTProto auth key、DC 信息、数据中心列表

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
