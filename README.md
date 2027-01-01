# tgAutoCheckin

Telegram 定时签到工具，C++17 编写，本地直接连接 Telegram DC，不依赖 BotFather 或 Telegram API 申请。Windows 提供托盘 GUI 与 TUI，Linux 提供 GTK3 GUI 与无头 TUI，共用同一套 MTProto 协议、调度和配置实现。

## 产物

| 平台 | 程序 | 说明 |
|---|---|---|
| Windows | `tgAutoCheckin.exe` | Win32 托盘 GUI |
| Windows | `tgAutoCheckin-tui.exe` | 终端 TUI，适合命令行/服务器或 SSH |
| Linux | `tgAutoCheckin-gui` | GTK3 图形界面，打包在 `tgAutoCheckin-linux-gui.tar.gz` |
| Linux | `tgAutoCheckin-tui` | 无头 TUI，GNOME Terminal / SSH / systemd 下可用，打包在 `tgAutoCheckin-linux-tui.tar.gz` |

## 功能

- 托盘常驻，关闭主窗口只隐藏到托盘（Windows GUI）
- 多个签到条目：每个条目有独立的目标用户名、消息内容、发送方式、时区和每日发送记录
- 多账号并行：每个账号有独立的 Telegram 会话、配置、定时计划和后台 Worker 线程，同时在线，互不影响；在 GUI 或 TUI 中切换查看的账号，后台所有账号继续运行
- 模板：把当前条目的目标、消息、发送方式和时区保存为共享模板，之后可在任意账号逐一添加；删除模板不会删除账号里已添加的条目
- 固定时间（24 小时制 `HH:MM`）或指定范围 `[开始, 结束]` 内随机取一个分钟，只在范围内触发
- 每条可选择 IANA 时区（如 `Asia/Shanghai`、`America/New_York`、`UTC`），时间按所选时区计算，支持夏令时
- 用 Telegram 官方客户端扫码登录，内置 Telegram Desktop 客户端凭据
- 首次启动且没有 C++ 会话时，自动只读导入旧版 Python TUI 的 Telethon 会话（`%LOCALAPPDATA%\TGCheckin\<session_name>.session`）
- 二维码过期自动刷新，支持登录令牌跨数据中心迁移
- 支持两步验证密码（SRP）
- 每日同一时间只发送一次，当天已发送则跳过
- 账号密码仅用于本次两步验证，不落盘；会话文件与配置保存在 `%LOCALAPPDATA%\tgAutoCheckin`
- 界面、二维码、日志全部使用 Unicode（Windows GUI 用 Wide API，Linux 用 UTF-8 + 宽字符）
- TUI 支持完整键盘操作：扫码登录、两步验证、立即发送、条目新增/删除/修改；二维码在终端内以半块字符绘制，同时显示登录链接
- Linux 下 TUI 在管道或非终端输入时切换为行命令模式，便于脚本和 systemd 管理

## 目录结构

```
src/
  util.*        基础工具与 UTF-8/Wide 转换
  crypto.cpp    AES-IGE、SHA、PBKDF2、大整数模幂
  tl.*          TL 序列化/反序列化基础
  mtproto.*     MTProto TCP full 传输、DH 握手、加密消息、RPC
  telegram.*    Telegram API 请求构造与响应解析
  config.*      多条目配置、账号状态、会话持久化
  profile.*     账号注册表、共享模板与多账号 AccountManager
  scheduler.*   时区映射、UTC 规划与范围内随机时间
  worker.*      后台线程：连接、扫码登录、按条目定时发送
  qrwnd.*       二维码窗口（GDI 绘制）
  gui.*         Win32 主窗口与托盘
  gui_gtk.cpp   Linux GTK3 图形界面
  tui.cpp       终端 TUI（Windows/Linux 共用）
  winmain.cpp   Windows GUI 入口
  resource.rc   图标与版本信息
res/
  app.ico       托盘图标
tests/
  selftest.cpp  加密单元自测与网络握手自测
third_party/    第三方库（mbedtls、zlib、qrcodegen、nlohmann json）
```

## 构建

### Windows

需要 Visual Studio 2022（MSVC v143）与 CMake 3.20+。

```bat
call "D:\software\VisualStudio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target tgAutoCheckin tgAutoCheckin-tui tg-selftest
```

生成 `build/tgAutoCheckin.exe`（Win32 GUI）、`build/tgAutoCheckin-tui.exe`（终端版）和 `build/tg-selftest.exe`。

### Linux

需要 g++（C++17）、CMake 3.20+ 与 GTK3 开发包；需要 TUI 但不构建 GUI 时可加 `-DTGC_BUILD_LINUX_GUI=OFF`。

```bash
sudo apt-get install -y build-essential cmake pkg-config libgtk-3-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DTGC_BUILD_TESTS=ON
cmake --build build -j4 --target tgAutoCheckin-gui tgAutoCheckin-tui tg-selftest
./build/tg-selftest unit
```

生成 `build/tgAutoCheckin-gui`（GTK3，需要 X11/Wayland 与 GTK3 运行库）和 `build/tgAutoCheckin-tui`（无头模式，只依赖 glibc 与 tzdata）。

### CI

推送 `v*` 标签后 `.github/workflows/release.yml` 会并行运行两个 job：

- `windows`（windows-2022）：MSVC 构建 GUI、TUI 与 selftest，运行 `tg-selftest unit`，上传 `tgAutoCheckin.exe`、`tgAutoCheckin-tui.exe`
- `linux`（ubuntu-22.04）：安装 `libgtk-3-dev`，构建 GNU/Linux 的 GUI 与 TUI，运行 `tg-selftest unit`，打包 `tgAutoCheckin-linux-tui.tar.gz`、`tgAutoCheckin-linux-gui.tar.gz`

两者成功后 `release` job 创建或更新对应 Release，把四个产物与合并的 `SHA256SUMS.txt` 一起上传。手动触发的构建只上传工作流 artifact（`windows-dist` / `linux-dist`），不创建 Release。

`-DTGC_BUILD_TESTS=ON`（默认）会额外构建 `tg-selftest`；Linux 还可用 `-DTGC_BUILD_TUI=OFF` 或 `-DTGC_BUILD_LINUX_GUI=OFF` 关闭对应目标。

```bat
build\tg-selftest.exe unit
build\tg-selftest.exe net
```

`unit` 验证 SHA1、SHA256、PBKDF2、AES-IGE 向量、模幂、时区换算、夏令时、固定/随机时间规划、每条每日去重，以及多账号目录隔离、模板保存/应用/删除；`net` 需要能直连 Telegram DC，用来自测握手、`GetConfig`、`GetState` 与二维码登录令牌导出。

## 使用 TUI（Windows / Linux 无头）

TUI 在 Windows 与 Linux 上为同一份源码，运行：

```bash
# Linux
./tgAutoCheckin-tui

# Windows
tgAutoCheckin-tui.exe
```

交互按键：

| 按键 | 功能 |
|---|---|
| `l` | 扫码登录；二维码显示在终端并同时给出 `tg://login?...` 链接 |
| `e` | 修改当前条目：目标、消息、固定/随机、时间、时区 |
| `a` | 新增条目并进入编辑 |
| `d` | 删除当前条目 |
| `s` | 立即发送当前条目（不受每日定时限制） |
| `p` | 输入两步验证密码 |
| `↑` / `↓` | 切换条目 |
| `Tab` | 切换到下一个账号（每个账号独立登录、独立条目） |
| `n` | 新建账号并切换过去 |
| `m` | 重命名当前账号 |
| `x` | 删除当前账号（主账号不可删除，本地数据保留为备份） |
| `t` | 把当前选中的条目保存为共享模板 |
| `u` | 从共享模板选择编号，在当前账号添加一个条目 |
| `v` | 删除共享模板（已添加的条目保留） |
| `q` | 退出 |

无头服务器或 SSH 场景下，TUI 只需要终端即可运行；在 systemd 这类没有 TTY 的环境里可直接以行命令模式运行（stdin 为标准输入）：

```bash
printf 'accounts\nentries\nquit\n' | ./tgAutoCheckin-tui
```

支持的行命令：

| 命令 | 功能 |
|---|---|
| `status` | 当前账号连接、登录状态与下次定时 |
| `accounts` | 列出全部账号及状态 |
| `use <序号>` | 切换当前操作的账号 |
| `account-add [名称]` | 新建账号并切换过去 |
| `account-rename <名称>` | 重命名当前账号 |
| `account-delete` | 删除当前非主账号，本地数据保留为备份 |
| `entries` | 列出当前账号的条目 |
| `templates` | 列出共享模板 |
| `template-save <条目序号> <名称>` | 把当前账号的指定条目保存为模板 |
| `template-add <模板序号>` | 把模板添加到当前账号 |
| `template-delete <模板序号>` | 删除共享模板 |
| `log` | 当前账号的运行日志 |
| `login` | 当前账号扫码登录 |
| `send <条目序号>` | 当前账号立即发送指定条目 |
| `password <密码>` | 当前账号两步验证密码 |
| `quit` | 退出 |

`--offline` 只读写本地账号、条目和模板，不连接 Telegram，可用于在服务器上先配置模板与条目。

Linux 数据目录为 `$XDG_CONFIG_HOME/tgAutoCheckin`（未设置时为 `~/.config/tgAutoCheckin`）；`session.json` 权限为 `0600`。Linux 不自动导入旧版 Python TUI 的会话；原 Windows 目录下 `session.json` 可手工复制到 Linux 数据目录复用（如服务器仍认可该会话）。

## 使用 GUI

### Windows（`tgAutoCheckin.exe`）

1. 运行 `tgAutoCheckin.exe`。顶部“当前账号”下拉框列出全部账号，右侧“新建账号 / 重命名 / 删除账号”维护账号；主账号不可删除。首次启动默认一个条目：`@zakadeep_bot`、`/checkin`、固定时间 `09:00`、`Asia/Shanghai`。
2. 点“扫码登录”，弹出二维码窗口。用已登录 Telegram 账号的手机客户端扫码并确认。每个账号扫码登录自己的会话，互不共用。
3. 二维码过期会自动刷新；登录成功后状态栏显示当前账号。
4. 左侧“添加条目”/“删除条目”管理当前账号的多个条目；选中某条后在右侧修改目标用户名、消息、发送方式、时间和时区，再点“保存设置”。切换条目时未保存的修改会先记在本次界面会话中，点保存后写入配置。
5. “固定时间”只使用发送时间；“范围内随机”使用开始时间和结束时间，结束不能早于开始。
6. 右侧“模板”区域：选中条目后点“条目存为模板”，输入名称保存；在“模板”下拉框选一个模板，再点“添加到账号”，会在当前账号生成一个条目；“删除模板”只删除模板，不影响账号已有条目。
7. 切换“当前账号”会自动保存切换前界面里的条目修改，后台所有账号的工作线程保持运行。点击“扫码登录 / 立即发送 / 两步验证”只针对当前账号。
8. 关闭窗口只隐藏到托盘。右键托盘图标可打开主界面、立即发送当前条目、扫码登录当前账号或退出。
9. “立即发送”发送当前选中条目的目标与消息，不受每日定时限制，也不会改变该条目的每日定时记录。

### Linux（`tgAutoCheckin-gui`）

顶部“账号”下拉框与“新建账号 / 重命名 / 删除账号”维护多账号；左侧当前账号的条目列表，右侧模板选择与“条目存为模板 / 添加到账号 / 删除模板”。编辑区包含目标/消息/模式/时间/时区、“保存设置 / 扫码登录 / 立即发送”和两步验证输入框，日志区实时滚动。扫码登录时弹出独立窗口显示二维码图片与链接；提示信息出现在右上角浮层并自动消失。关闭主窗口直接退出程序（Linux 版无托盘），后台所有账号同时连接、各自定时发送。

运行依赖：GTK3（Ubuntu/Debian：`sudo apt-get install libgtk-3-0`）。

## 定时规则

- 每个条目按自己的时区每天安排一次；固定时间落在夏令时跳过的时段时顺延到下一个有效分钟。
- 固定时间到点触发；随机时间在 `[开始, 结束]` 内随机取一个分钟，只在该分钟触发。错过随机窗口时顺延到下一天，不会在范围外补发。
- 随机结果在生成时写入 `config.json` 的 `planned_utc`，重启后保持同一发送时间。
- 每个条目按自己的时区同一自然日只发送一次；发送成功记录在该条目的 `last_send_date`。
- 固定时间启动时如果已过设定时间且当天未发送，会立即补发一次。
- 仅当会话有效时执行定时发送；会话失效会在日志显示“未登录”，需要重新扫码。
- 启动时遇到网络异常只保留本地会话等待重试，只有 Telegram 明确返回 `AUTH_KEY_UNREGISTERED` 或 `AUTH_KEY_INVALID` 才清除会话。

## 配置文件

Windows：`%LOCALAPPDATA%\tgAutoCheckin\`；Linux：`$XDG_CONFIG_HOME/tgAutoCheckin` 或 `~/.config/tgAutoCheckin`。

- `accounts.json`：`accounts` 数组（`id`、`label`）和共享的 `templates` 数组（`id`、`name`、`target`、`message`、`random_time`、`start_time`、`end_time`、`zone`）
- 主账号（`default`）：`config.json`、`state.json`、`session.json` 保持在数据目录根下，兼容旧版本
- 其他账号：`accounts/<id>/config.json`、`state.json`、`session.json`，每个账号独立目录和权限
- `config.json`：`entries` 数组，每项含 `id`、`target`、`message`、`random_time`、`start_time`、`end_time`、`zone`（IANA 时区名）、`last_send_date`、`planned_utc`（当前计划的 UTC 秒），从模板添加的条目另带 `template_id`
- 删除账号会把对应目录改名为 `accounts/<id>.removed-<时间戳>` 作为本地备份，不会直接删除会话文件

旧版单条配置（`target`、`message`、`send_time`）可读取，会自动转为默认本机时区的单条目配置。旧版 Python TUI 会话若服务器仍然认可则直接复用，不需要重新扫码；已被服务器吊销的会话仍然需要扫码。

删除 `session.json` 后重启即可退出登录，需要重新扫码。

## 网络与协议

- 直接用 TCP full 连接 Telegram 数据中心，默认 DC2 `149.154.167.51:443`，握手后从 `help.GetConfig` 读取 DC 列表，扫码登录需要迁移时按目标 DC 重新握手。
- MTProto 2.0：AES-256-IGE、SHA-256 密钥派生、gzip 解压、RPC 错误解析。
- 登录令牌使用 `auth.ExportLoginToken` / `auth.ImportLoginToken`；两步验证使用 `account.GetPassword` 与 `auth.CheckPassword`。
- 发送使用 `contacts.ResolveUsername` + `messages.SendMessage`。

## 已知限制

- Windows 使用 MSVC 构建；Linux 使用 GCC/Clang 构建，需要系统提供 tzdata（时区换算依赖系统时区库）。
- Linux GUI 依赖 GTK3；无 GTK3/无显示环境的服务器使用 TUI。
- 不处理 Telegram 推送更新，仅做请求-响应收发；长时间空闲靠 `PingDelayDisconnect` 与断线重连维持。
- 目标只按用户名解析为 Telegram 用户（含机器人）；群组/频道暂不提供入口。
- Windows 二维码窗口与主界面为原生 Win32 控件；Linux GUI 使用 GTK3 标准控件。
- 模板是复制到账号条目里的快照：创建后修改或删除模板不会同步修改已添加的条目；需要更新时可在账号内编辑条目或重新添加。
- 多账号并行时为每个账号各开一条 MTProto 连接和一个后台线程，账号数量多时连接数和内存随账号数线性增加。

## 许可

Apache License 2.0，见 [LICENSE](LICENSE)。第三方组件许可见 [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt)。
