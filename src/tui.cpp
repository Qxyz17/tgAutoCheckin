#include "worker.hpp"
#include "scheduler.hpp"
#include "util.hpp"
#include "config.hpp"
#include "profile.hpp"
#include "qrcodegen.hpp"

#ifdef _WIN32
#include <windows.h>
#include <conio.h>
#include <io.h>
#else
#include <sys/types.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <poll.h>
#include <termios.h>
#include <signal.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <ctime>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace tgc;

static std::atomic<bool> g_quit{ false };
static std::atomic<bool> g_dirty{ false };

static bool stdin_is_tty() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) != 0;
#else
    return isatty(STDIN_FILENO) != 0;
#endif
}

static bool stdout_is_tty() {
#ifdef _WIN32
    return _isatty(_fileno(stdout)) != 0;
#else
    return isatty(STDOUT_FILENO) != 0;
#endif
}

#ifdef _WIN32
static DWORD g_origIn = 0;
static DWORD g_origOut = 0;
static bool g_haveModes = false;

static void rawOn() {
    if (!g_haveModes) {
        HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
        HANDLE hout = GetStdHandle(STD_OUTPUT_HANDLE);
        GetConsoleMode(hin, &g_origIn);
        GetConsoleMode(hout, &g_origOut);
        g_haveModes = true;
        SetConsoleMode(hout, (g_origOut | ENABLE_VIRTUAL_TERMINAL_PROCESSING) & ~ENABLE_WRAP_AT_EOL_OUTPUT);
        SetConsoleOutputCP(CP_UTF8);
    }
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    SetConsoleMode(hin, g_origIn & ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT));
}
static void rawOff() {
    if (!g_haveModes) return;
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    SetConsoleMode(hin, g_origIn);
}
#else
static struct termios g_origTerm;
static bool g_haveTerm = false;

static void rawOn() {
    if (!g_haveTerm) {
        tcgetattr(STDIN_FILENO, &g_origTerm);
        g_haveTerm = true;
    }
    struct termios raw = g_origTerm;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_iflag &= ~(IXON | ICRNL);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}
static void rawOff() {
    if (!g_haveTerm) return;
    tcsetattr(STDIN_FILENO, TCSANOW, &g_origTerm);
}
static void onSignal(int) { g_quit.store(true); }
#endif

static void termSize(int& cols, int& rows) {
    cols = 100; rows = 32;
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO info{};
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        cols = info.srWindow.Right - info.srWindow.Left + 1;
        rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    }
#else
    struct winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        cols = ws.ws_col;
        rows = ws.ws_row;
    }
#endif
    if (cols < 60) cols = 60;
    if (rows < 18) rows = 18;
}

static int charWidth(wchar_t c) {
    if (c < 0x80) return 1;
    return 2;
}
static std::wstring trimWidth(const std::wstring& s, int maxw) {
    if (maxw <= 0) return std::wstring();
    std::wstring out;
    int w = 0;
    for (wchar_t c : s) {
        int cw = charWidth(c);
        if (w + cw > maxw) break;
        out.push_back(c);
        w += cw;
    }
    return out;
}
static int textWidth(const std::wstring& s) {
    int w = 0;
    for (wchar_t c : s) w += charWidth(c);
    return w;
}

static std::string renderQr(const std::wstring& url, int maxCols) {
    if (url.empty()) return std::string();
    try {
        qrcodegen::QrCode qr = qrcodegen::QrCode::encodeText(wide_to_utf8(url).c_str(), qrcodegen::QrCode::Ecc::LOW);
        int size = qr.getSize();
        int border = 2;
        int total = size + border * 2;
        if (total > maxCols) return std::string();
        auto mod = [&](int x, int y) -> bool {
            if (x < 0 || y < 0 || x >= size || y >= size) return false;
            return qr.getModule(x, y);
        };
        static const char* kDarkFg = "\x1b[38;2;0;0;0m";
        static const char* kDarkBg = "\x1b[48;2;0;0;0m";
        static const char* kLightFg = "\x1b[38;2;255;255;255m";
        static const char* kLightBg = "\x1b[48;2;255;255;255m";
        static const char* kHalf = "\xE2\x96\x80";
        std::string out;
        for (int y = -border; y < size + border; y += 2) {
            out += "  ";
            for (int x = -border; x < size + border; x++) {
                bool top = mod(x, y);
                bool bot = mod(x, y + 1);
                out += top ? kDarkFg : kLightFg;
                out += bot ? kDarkBg : kLightBg;
                out += kHalf;
            }
            out += "\x1b[0m\n";
        }
        return out;
    } catch (...) {
        return std::string();
    }
}

static std::wstring plannedText(const Entry& en) {
    if (en.planned_utc == 0) return L"--";
    LocalTime lt{};
    if (!utc_to_zone(en.zone, en.planned_utc, lt)) return L"--";
    wchar_t buf[64];
    std::swprintf(buf, 64, L"%04d-%02d-%02d %02d:%02d", local_year(lt), local_month(lt), local_day(lt), local_hour(lt), local_minute(lt));
    return buf;
}

static std::wstring entryLine(int index, const Entry& en) {
    std::wstring s = L"[" + std::to_wstring(index + 1) + L"] ";
    s += en.target + L"  " + en.message + L"  ";
    if (en.random_time) s += L"随机 " + en.start_time + L"-" + en.end_time;
    else s += L"固定 " + en.start_time;
    s += L"  " + en.zone + L"  下次 " + plannedText(en);
    if (!en.last_send_date.empty()) s += L"  上次 " + en.last_send_date;
    return s;
}

static std::wstring templateLine(int index, const MessageTemplate& t) {
    std::wstring s = L"[" + std::to_wstring(index + 1) + L"] " + t.name + L"  " + t.target + L" " + t.message + L"  ";
    if (t.random_time) s += L"随机 " + t.start_time + L"-" + t.end_time;
    else s += L"固定 " + t.start_time;
    s += L"  " + t.zone;
    return s;
}

static int account_position(const std::vector<AccountInfo>& accts, const std::string& id) {
    for (size_t i = 0; i < accts.size(); i++) {
        if (accts[i].id == id) return (int)i;
    }
    return 0;
}

static std::string current_account_id(AccountManager& mgr, int accountIdx) {
    auto accts = mgr.accounts();
    if (accts.empty()) return std::string();
    if (accountIdx < 0) accountIdx = 0;
    if (accountIdx >= (int)accts.size()) accountIdx = (int)accts.size() - 1;
    return accts[(size_t)accountIdx].id;
}

static std::wstring account_label(AccountManager& mgr, const std::string& id) {
    for (const auto& a : mgr.accounts()) {
        if (a.id == id) return a.label;
    }
    return utf8_to_wide(id);
}

static std::string trim_ascii(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) b++;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) e--;
    return s.substr(b, e - b);
}

static std::wstring joinLog(const UiSnapshot& s, int maxLines, int maxCols) {
    std::wstring out;
    int start = (int)s.log.size() - maxLines;
    if (start < 0) start = 0;
    for (int i = start; i < (int)s.log.size(); i++) {
        out += trimWidth(s.log[(size_t)i], maxCols) + L"\n";
    }
    return out;
}

static std::string renderScreen(AccountManager& mgr, int accountIdx, int selected, int cols, int rows, bool offline) {
    auto accts = mgr.accounts();
    if (accts.empty()) return std::string();
    if (accountIdx < 0) accountIdx = 0;
    if (accountIdx >= (int)accts.size()) accountIdx = (int)accts.size() - 1;
    const std::string accId = accts[(size_t)accountIdx].id;
    Worker* worker = mgr.worker(accId);
    UiSnapshot s = worker ? worker->snapshot() : UiSnapshot{};
    AppConfig cfg = worker ? worker->configSnapshot() : AppConfig{};
    const auto& entries = cfg.entries;
    auto templates = mgr.templates();
    int inner = cols - 2;
    int usedLines = 0;

    std::string out = "\x1b[H";
    auto line = [&](const std::wstring& t, const char* color = nullptr) {
        std::wstring clipped = trimWidth(t, inner);
        out += "\x1b[2K";
        if (color) out += color;
        out += wide_to_utf8(clipped);
        out += "\x1b[0m\r\n";
        usedLines++;
    };

    line(L"tgAutoCheckin TUI  " + std::wstring(offline ? L"[离线模式]" : L"[在线模式]"), "\x1b[1;36m");
    std::wstring accLine = L"账号（" + std::to_wstring(accts.size()) + L"）：";
    for (int i = 0; i < (int)accts.size(); i++) {
        if (i == accountIdx) accLine += L"> ";
        accLine += L"[" + std::to_wstring(i + 1) + L"] " + accts[(size_t)i].label + L"  ";
    }
    line(accLine, "\x1b[1m");
    line(L"状态：" + s.status + L"    当前：" + (s.loggedIn ? s.account : std::wstring(L"未登录")));
    line(L"下次定时：" + (s.nextSend.empty() ? std::wstring(L"--") : s.nextSend));
    out += "\x1b[2K\r\n";

    line(L"模板（" + std::to_wstring(templates.size()) + L"）", "\x1b[1m");
    if (templates.empty()) line(L"  （按 t 从当前条目创建模板）");
    else {
        for (int i = 0; i < (int)templates.size(); i++) line(L"  " + templateLine(i, templates[(size_t)i]));
    }
    out += "\x1b[2K\r\n";

    line(L"当前账号条目（" + std::to_wstring(entries.size()) + L"）", "\x1b[1m");
    if (entries.empty()) line(L"  （无条目，按 a 添加）");
    for (int i = 0; i < (int)entries.size(); i++) {
        std::wstring l = entryLine(i, entries[(size_t)i]);
        bool sel = i == selected;
        l = (sel ? L"> " : L"  ") + l;
        line(l, sel ? "\x1b[30;46m" : nullptr);
    }
    out += "\x1b[2K\r\n";

    std::string qr = std::string();
    if (s.passwordNeeded) {
        std::wstring ph = s.passwordHint.empty() ? std::wstring() : (L"（提示：" + s.passwordHint + L"）");
        line(L"需要两步验证密码，按 p 输入" + ph, "\x1b[1;33m");
    } else if (s.qrVisible) {
        line(L"扫码登录：用手机 Telegram 扫描二维码，或复制链接：", "\x1b[1;33m");
        line(L"  " + s.qrUrl, "\x1b[36m");
        qr = renderQr(s.qrUrl, inner);
        if (qr.empty()) line(L"（终端过窄，无法显示二维码，请复制上方链接）", "\x1b[33m");
        else {
            int qrLineCount = (int)std::count(qr.begin(), qr.end(), '\n');
            out += "\x1b[2K" + qr;
            usedLines += qrLineCount;
        }
    } else if (s.loggedIn) {
        line(L"已登录，等待下一次定时发送。", "\x1b[32m");
    } else {
        line(L"未登录，按 l 扫码登录。", "\x1b[33m");
    }
    out += "\x1b[2K\r\n";

    int footerLines = 2;
    int logSpace = rows - usedLines - 1 - 1 - footerLines;
    if (logSpace < 3) logSpace = 3;

    line(L"日志", "\x1b[1m");
    out += wide_to_utf8(joinLog(s, logSpace, inner));
    out += "\x1b[J";
    std::wstring help1 = L"[l]登录 [s]立即发送 [a]新增 [d]删除 [e]编辑 [p]两步验证 [↑↓]选择 [Tab]切换账号 [q]退出";
    std::wstring help2 = L"[n]新建 [m]重命名 [x]删除账号 [t]条目存为模板 [u]用模板新增 [v]删除模板";
    out += "\x1b[2K\x1b[7m" + wide_to_utf8(trimWidth(help1, inner)) + "\x1b[0m\r\n";
    out += "\x1b[2K\x1b[7m" + wide_to_utf8(trimWidth(help2, inner)) + "\x1b[0m";
    return out;
}

static std::string readLineCooked(const std::wstring& prompt, bool echoOff) {
    rawOff();
#ifdef _WIN32
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    DWORD orig = 0;
    GetConsoleMode(hin, &orig);
    if (echoOff) SetConsoleMode(hin, orig & ~ENABLE_ECHO_INPUT);
#endif
    std::string s;
#ifndef _WIN32
    struct termios save{};
    bool haveSave = false;
    if (echoOff) {
        tcgetattr(STDIN_FILENO, &save);
        haveSave = true;
        struct termios t = save;
        t.c_lflag &= ~ECHO;
        tcsetattr(STDIN_FILENO, TCSANOW, &t);
    }
#endif
    std::cout << wide_to_utf8(prompt);
    std::cout.flush();
    std::cin.clear();
    if (!std::getline(std::cin, s)) s.clear();
    std::cout << "\n";
#ifndef _WIN32
    if (haveSave) tcsetattr(STDIN_FILENO, TCSANOW, &save);
#endif
#ifdef _WIN32
    if (echoOff) SetConsoleMode(hin, orig);
#endif
    rawOn();
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(s.begin());
    return s;
}

static void saveEntries(Worker& w, const std::vector<Entry>& entries) {
    AppConfig cfg = w.configSnapshot();
    cfg.entries = entries;
    w.cmdSave(cfg);
    w.waitIdle(2000);
}

static bool editEntry(Worker& w, int sel) {
    AppConfig cfg = w.configSnapshot();
    if (sel < 0 || sel >= (int)cfg.entries.size()) return false;
    Entry en = cfg.entries[(size_t)sel];
    std::string t = readLineCooked(L"目标用户名（当前 " + en.target + L"）：", false);
    if (!t.empty()) en.target = utf8_to_wide(t);
    std::string m = readLineCooked(L"消息内容（当前 " + en.message + L"）：", false);
    if (!m.empty()) en.message = utf8_to_wide(m);
    std::string mode = readLineCooked(std::wstring(L"模式：f=固定时间 r=范围内随机（当前 ") + (en.random_time ? L"r" : L"f") + L"）：", false);
    if (!mode.empty()) {
        if (mode == "f" || mode == "fixed") en.random_time = false;
        else if (mode == "r" || mode == "random") en.random_time = true;
    }
    std::string st = readLineCooked(L"开始/固定时间 HH:MM（当前 " + en.start_time + L"）：", false);
    if (!st.empty()) en.start_time = utf8_to_wide(st);
    if (en.random_time) {
        std::string et = readLineCooked(L"结束时间 HH:MM（当前 " + en.end_time + L"）：", false);
        if (!et.empty()) en.end_time = utf8_to_wide(et);
    } else {
        en.end_time = en.start_time;
    }
    std::string z = readLineCooked(L"时区 IANA 名称（当前 " + en.zone + L"）：", false);
    if (!z.empty()) {
        std::wstring zw = utf8_to_wide(z);
        bool found = false;
        for (const auto& o : available_zones()) {
            if (wide_iequals(o.key, zw)) { en.zone = o.key; found = true; break; }
        }
        if (!found) { w.cmdAppendLog(L"未知时区：" + zw); return false; }
    }
    int hh = 0, mm = 0;
    if (en.target.empty()) { w.cmdAppendLog(L"目标用户名不能为空"); return false; }
    if (en.message.empty()) { w.cmdAppendLog(L"消息内容不能为空"); return false; }
    if (!parse_time_hhmm(en.start_time, hh, mm)) { w.cmdAppendLog(L"时间格式应为 HH:MM，例如 09:00"); return false; }
    if (en.random_time) {
        int eh = 0, em = 0;
        if (!parse_time_hhmm(en.end_time, eh, em)) { w.cmdAppendLog(L"结束时间格式应为 HH:MM，例如 09:30"); return false; }
        if (eh * 60 + em < hh * 60 + mm) { w.cmdAppendLog(L"结束时间不能早于开始时间"); return false; }
    } else {
        en.end_time = en.start_time;
    }
    cfg.entries[(size_t)sel] = en;
    saveEntries(w, cfg.entries);
    return true;
}

static void runLineMode(AccountManager& mgr, int accountIdx) {
    std::string line;
    while (std::getline(std::cin, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
        std::string cmd = line;
        std::string arg;
        size_t sp = line.find(' ');
        if (sp != std::string::npos) { cmd = line.substr(0, sp); arg = line.substr(sp + 1); }
        if (cmd.empty()) continue;
        if (cmd == "quit" || cmd == "exit" || cmd == "q") break;
        if (cmd == "help") {
            std::cout << "status | accounts | use <n> | account-add [label] | account-rename <label> | account-delete\n"
                         "entries | log | login | send <n> | password <pwd> | quit\n"
                         "templates | template-save <entry-n> <name> | template-add <template-n> | template-delete <template-n>\n";
            continue;
        }
        auto accts = mgr.accounts();
        if (accts.empty()) { std::cout << "no accounts\n"; break; }
        if (accountIdx < 0) accountIdx = 0;
        if (accountIdx >= (int)accts.size()) accountIdx = (int)accts.size() - 1;
        std::string aid = accts[(size_t)accountIdx].id;
        Worker* w = mgr.worker(aid);
        if (!w) { std::cout << "worker missing\n"; continue; }
        if (cmd == "status") {
            UiSnapshot s = w->snapshot();
            std::cout << wide_to_utf8(L"账号：" + accts[(size_t)accountIdx].label + L"  状态：" + s.status + L"  已登录：" + (s.loggedIn ? s.account : std::wstring(L"未登录")) + L"  下次：" + (s.nextSend.empty() ? std::wstring(L"--") : s.nextSend)) << "\n";
            continue;
        }
        if (cmd == "accounts") {
            for (size_t i = 0; i < accts.size(); i++) {
                UiSnapshot s = mgr.snapshot(accts[i].id);
                std::cout << (i == (size_t)accountIdx ? "> " : "  ") << "[" << (i + 1) << "] " << wide_to_utf8(accts[i].label)
                          << "  " << wide_to_utf8(s.loggedIn ? s.account : s.status) << "\n";
            }
            continue;
        }
        if (cmd == "use") {
            int n = atoi(arg.c_str());
            if (n < 1 || n > (int)accts.size()) { std::cout << "bad index\n"; continue; }
            accountIdx = n - 1;
            std::cout << "当前账号：" << wide_to_utf8(accts[(size_t)accountIdx].label) << "\n";
            continue;
        }
        if (cmd == "account-add") {
            std::string id;
            if (mgr.createAccount(utf8_to_wide(arg), id)) {
                auto next = mgr.accounts();
                accountIdx = account_position(next, id);
                std::cout << "已创建账号：" << wide_to_utf8(next[(size_t)accountIdx].label) << "\n";
            } else {
                std::cout << "创建账号失败\n";
            }
            continue;
        }
        if (cmd == "account-rename") {
            std::string name = trim_ascii(arg);
            if (name.empty()) { std::cout << "usage: account-rename <label>\n"; continue; }
            std::cout << (mgr.renameAccount(aid, utf8_to_wide(name)) ? "重命名成功\n" : "重命名失败\n");
            continue;
        }
        if (cmd == "account-delete") {
            if (mgr.deleteAccount(aid)) { accountIdx = 0; std::cout << "账号已删除\n"; }
            else std::cout << "删除账号失败\n";
            continue;
        }
        if (cmd == "entries") {
            AppConfig cfg = w->configSnapshot();
            for (size_t i = 0; i < cfg.entries.size(); i++) {
                std::cout << wide_to_utf8(entryLine((int)i, cfg.entries[i])) << "\n";
            }
            continue;
        }
        if (cmd == "templates") {
            auto tpls = mgr.templates();
            for (size_t i = 0; i < tpls.size(); i++) {
                std::cout << wide_to_utf8(templateLine((int)i, tpls[i])) << "\n";
            }
            continue;
        }
        if (cmd == "template-save") {
            size_t sp2 = arg.find(' ');
            int n = sp2 == std::string::npos ? 0 : atoi(arg.substr(0, sp2).c_str());
            std::string name = sp2 == std::string::npos ? std::string() : trim_ascii(arg.substr(sp2 + 1));
            AppConfig cfg = w->configSnapshot();
            if (n < 1 || n > (int)cfg.entries.size()) { std::cout << "bad index\n"; continue; }
            MessageTemplate t = template_from_entry(utf8_to_wide(name), cfg.entries[(size_t)(n - 1)]);
            std::string tid = mgr.createTemplate(t);
            if (tid.empty()) std::cout << "模板保存失败\n";
            else std::cout << "模板已保存：" << wide_to_utf8(t.name) << "\n";
            continue;
        }
        if (cmd == "template-add") {
            auto tpls = mgr.templates();
            int n = atoi(arg.c_str());
            if (n < 1 || n > (int)tpls.size()) { std::cout << "bad index\n"; continue; }
            std::string err;
            if (mgr.addTemplateToAccount(tpls[(size_t)(n - 1)].id, aid, err)) {
                w->waitIdle(2000);
                std::cout << "已添加模板到当前账号：" << wide_to_utf8(tpls[(size_t)(n - 1)].name) << "\n";
            } else {
                std::cout << "添加模板失败：" << err << "\n";
            }
            continue;
        }
        if (cmd == "template-delete") {
            auto tpls = mgr.templates();
            int n = atoi(arg.c_str());
            if (n < 1 || n > (int)tpls.size()) { std::cout << "bad index\n"; continue; }
            std::cout << (mgr.deleteTemplate(tpls[(size_t)(n - 1)].id) ? "模板已删除\n" : "删除模板失败\n");
            continue;
        }
        if (cmd == "log") {
            UiSnapshot s = w->snapshot();
            for (const auto& l : s.log) std::cout << wide_to_utf8(l) << "\n";
            continue;
        }
        if (cmd == "login") { w->cmdLogin(); continue; }
        if (cmd == "password" && !arg.empty()) { w->cmdPassword(utf8_to_wide(arg)); continue; }
        if (cmd == "send") {
            AppConfig cfg = w->configSnapshot();
            int n = atoi(arg.c_str());
            if (n < 1 || n > (int)cfg.entries.size()) { std::cout << "bad index\n"; continue; }
            w->cmdSendNow(cfg.entries[(size_t)(n - 1)].target, cfg.entries[(size_t)(n - 1)].message);
            continue;
        }
        std::cout << "unknown command\n";
    }
}

static void printHelp() {
    std::cout << "tgAutoCheckin TUI\n"
                 "用法: tgAutoCheckin-tui [--offline] [--help]\n"
                 "  --offline  不连接 Telegram，可查看/编辑账号、条目与模板\n"
                 "交互按键: [l]登录 [s]立即发送 [a]新增 [d]删除 [e]编辑 [p]两步验证 [↑↓]选择 [Tab]切换账号 [q]退出\n"
                 "          [n]新建 [m]重命名 [x]删除账号 [t]条目存为模板 [u]用模板新增 [v]删除模板\n"
                 "非终端输入（管道/脚本）下支持行命令:\n"
                 "  status | accounts | use <n> | account-add [label] | account-rename <label> | account-delete\n"
                 "  entries | log | login | send <n> | password <pwd> | quit\n"
                 "  templates | template-save <entry-n> <name> | template-add <template-n> | template-delete <template-n>\n";
}

static bool snapshotKeyEquals(const UiSnapshot& a, const UiSnapshot& b) {
    return a.status == b.status && a.account == b.account && a.loggedIn == b.loggedIn && a.qrVisible == b.qrVisible
        && a.qrUrl == b.qrUrl && a.qrExpires == b.qrExpires && a.passwordNeeded == b.passwordNeeded
        && a.passwordHint == b.passwordHint && a.nextSend == b.nextSend && a.log.size() == b.log.size()
        && (a.log.empty() == b.log.empty()) && (a.log.empty() || a.log.back() == b.log.back());
}

int main(int argc, char** argv) {
    bool offline = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--help" || a == "-h") { printHelp(); return 0; }
        if (a == "--version" || a == "-V") { std::cout << "tgAutoCheckin 1.2.0 TUI\n"; return 0; }
        if (a == "--offline") { offline = true; continue; }
        std::cerr << "unknown option: " << a << "\n";
        printHelp();
        return 2;
    }

    auto mgr = std::make_unique<AccountManager>(offline);
    mgr->setNotifyCallback([] { g_dirty.store(true); });
    mgr->startAll();
    int accountIdx = 0;

    if (!stdin_is_tty() || !stdout_is_tty()) {
        runLineMode(*mgr, accountIdx);
        mgr->stopAll();
        return 0;
    }

#ifndef _WIN32
    signal(SIGINT, onSignal);
    signal(SIGTERM, onSignal);
#endif
    rawOn();
    std::cout << "\x1b[?25l\x1b[2J\x1b[3J";
    std::cout.flush();

    int selected = 0;
    UiSnapshot lastSnap;
    bool first = true;
    std::chrono::steady_clock::time_point lastDraw = std::chrono::steady_clock::now();
    AppConfig lastCfg;

    auto currentId = [&]() { return current_account_id(*mgr, accountIdx); };
    auto currentWorker = [&]() -> Worker* { return mgr->worker(currentId()); };
    auto draw = [&]() {
        int cols = 100, rows = 32;
        termSize(cols, rows);
        auto accts = mgr->accounts();
        if (accts.empty()) return;
        if (accountIdx < 0) accountIdx = 0;
        if (accountIdx >= (int)accts.size()) accountIdx = (int)accts.size() - 1;
        Worker* w = currentWorker();
        AppConfig cfg = w ? w->configSnapshot() : AppConfig{};
        if (cfg.entries.empty()) selected = 0;
        else if (selected >= (int)cfg.entries.size()) selected = (int)cfg.entries.size() - 1;
        if (selected < 0) selected = 0;
        std::string screen = renderScreen(*mgr, accountIdx, selected, cols, rows, offline);
        std::fwrite(screen.data(), 1, screen.size(), stdout);
        std::fflush(stdout);
        lastSnap = w ? w->snapshot() : UiSnapshot{};
        lastCfg = cfg;
        first = false;
        lastDraw = std::chrono::steady_clock::now();
    };

    draw();

    auto readKey = [&](int& ch) -> int {
#ifdef _WIN32
        if (!_kbhit()) return 0;
        int c = _getch();
        if (c == 0 || c == 224) {
            int c2 = _getch();
            if (c2 == 72) return 2;
            if (c2 == 80) return 3;
            return 0;
        }
        ch = c;
        return 1;
#else
        struct pollfd pfd{};
        pfd.fd = STDIN_FILENO;
        pfd.events = POLLIN;
        if (poll(&pfd, 1, 0) <= 0) return 0;
        unsigned char b = 0;
        ssize_t r = read(STDIN_FILENO, &b, 1);
        if (r <= 0) return 0;
        if (b == 27) {
            unsigned char seq[2] = { 0, 0 };
            usleep(5000);
            if (read(STDIN_FILENO, &seq[0], 1) == 1 && seq[0] == '[' && read(STDIN_FILENO, &seq[1], 1) == 1) {
                if (seq[1] == 'A') return 2;
                if (seq[1] == 'B') return 3;
            }
            return 0;
        }
        ch = b;
        return 1;
#endif
    };

    while (!g_quit.load()) {
        int ch = 0;
        int key = readKey(ch);
        if (key == 2) { if (selected > 0) selected--; draw(); }
        else if (key == 3) {
            Worker* w = currentWorker();
            AppConfig cfg = w ? w->configSnapshot() : AppConfig{};
            if (selected + 1 < (int)cfg.entries.size()) selected++;
            draw();
        } else if (key == 1) {
            char c = (char)ch;
            if (c == 'q' || c == 'Q') break;
            if (c == '\t') {
                auto accts = mgr->accounts();
                if (!accts.empty()) {
                    accountIdx = (accountIdx + 1) % (int)accts.size();
                    selected = 0;
                }
                draw();
            } else if (c == 'n' || c == 'N') {
                std::string label = readLineCooked(L"新账号名称（留空自动命名）：", false);
                std::string id;
                if (mgr->createAccount(utf8_to_wide(label), id)) {
                    accountIdx = account_position(mgr->accounts(), id);
                    selected = 0;
                    if (Worker* nw = mgr->worker(id)) nw->cmdAppendLog(L"账号已创建");
                } else {
                    if (Worker* w = currentWorker()) w->cmdAppendLog(L"创建账号失败");
                }
                draw();
            } else if (c == 'm' || c == 'M') {
                Worker* w = currentWorker();
                if (!w) { draw(); continue; }
                std::string id = currentId();
                std::string label = readLineCooked(L"账号名称（当前 " + account_label(*mgr, id) + L"）：", false);
                if (!label.empty()) {
                    if (mgr->renameAccount(id, utf8_to_wide(label))) w->cmdAppendLog(L"账号已重命名");
                    else w->cmdAppendLog(L"重命名账号失败");
                }
                draw();
            } else if (c == 'x' || c == 'X') {
                Worker* w = currentWorker();
                if (w) {
                    std::string id = currentId();
                    if (id == kDefaultAccountId) {
                        w->cmdAppendLog(L"主账号不能删除");
                    } else {
                        std::string confirm = readLineCooked(L"删除当前账号及其本地配置？输入 yes 确认：", false);
                        if (confirm == "yes") {
                            if (mgr->deleteAccount(id)) {
                                accountIdx = 0;
                                selected = 0;
                                if (Worker* dw = mgr->worker(kDefaultAccountId)) dw->cmdAppendLog(L"账号已删除，本地数据保留为备份");
                            }
                        }
                    }
                }
                draw();
            } else if (c == 't' || c == 'T') {
                Worker* w = currentWorker();
                if (w) {
                    AppConfig cfg = w->configSnapshot();
                    if (selected >= 0 && selected < (int)cfg.entries.size()) {
                        const Entry& en = cfg.entries[(size_t)selected];
                        std::wstring defName = en.target + L" " + en.message;
                        std::string name = readLineCooked(L"模板名称（当前 " + defName + L"）：", false);
                        MessageTemplate t = template_from_entry(utf8_to_wide(name), en);
                        if (!mgr->createTemplate(t).empty()) w->cmdAppendLog(L"模板已创建：" + t.name);
                        else w->cmdAppendLog(L"模板创建失败");
                    } else {
                        w->cmdAppendLog(L"请先选择条目");
                    }
                }
                draw();
            } else if (c == 'u' || c == 'U') {
                Worker* w = currentWorker();
                if (w) {
                    auto tpls = mgr->templates();
                    if (tpls.empty()) {
                        w->cmdAppendLog(L"还没有模板，按 t 从条目创建");
                    } else {
                        std::string nstr = readLineCooked(L"要添加到当前账号的模板编号（1-" + std::to_wstring(tpls.size()) + L"）：", false);
                        int n = atoi(nstr.c_str());
                        if (n >= 1 && n <= (int)tpls.size()) {
                            std::string err;
                            if (mgr->addTemplateToAccount(tpls[(size_t)(n - 1)].id, currentId(), err)) {
                                w->waitIdle(2000);
                                w->cmdAppendLog(L"已添加模板：" + tpls[(size_t)(n - 1)].name);
                            } else {
                                w->cmdAppendLog(L"添加模板失败：" + utf8_to_wide(err));
                            }
                        }
                    }
                }
                draw();
            } else if (c == 'v' || c == 'V') {
                Worker* w = currentWorker();
                if (w) {
                    auto tpls = mgr->templates();
                    if (tpls.empty()) {
                        w->cmdAppendLog(L"没有可删除的模板");
                    } else {
                        std::string nstr = readLineCooked(L"要删除的模板编号（1-" + std::to_wstring(tpls.size()) + L"）：", false);
                        int n = atoi(nstr.c_str());
                        if (n >= 1 && n <= (int)tpls.size()) {
                            if (mgr->deleteTemplate(tpls[(size_t)(n - 1)].id)) w->cmdAppendLog(L"模板已删除，账号里的条目保留");
                            else w->cmdAppendLog(L"删除模板失败");
                        }
                    }
                }
                draw();
            } else if (c == 'l' || c == 'L') {
                if (Worker* w = currentWorker()) w->cmdLogin();
                draw();
            } else if (c == 's' || c == 'S') {
                Worker* w = currentWorker();
                AppConfig cfg = w ? w->configSnapshot() : AppConfig{};
                if (selected >= 0 && selected < (int)cfg.entries.size()) {
                    w->cmdSendNow(cfg.entries[(size_t)selected].target, cfg.entries[(size_t)selected].message);
                }
                draw();
            } else if (c == 'a' || c == 'A') {
                Worker* w = currentWorker();
                if (!w) { draw(); continue; }
                AppConfig cfg = w->configSnapshot();
                Entry en;
                en.id = make_entry_id();
                en.zone = current_zone_key();
                cfg.entries.push_back(en);
                saveEntries(*w, cfg.entries);
                selected = (int)cfg.entries.size() - 1;
                editEntry(*w, selected);
                draw();
            } else if (c == 'd' || c == 'D') {
                Worker* w = currentWorker();
                if (!w) { draw(); continue; }
                AppConfig cfg = w->configSnapshot();
                if (selected >= 0 && selected < (int)cfg.entries.size()) {
                    cfg.entries.erase(cfg.entries.begin() + selected);
                    if (cfg.entries.empty()) {
                        Entry en;
                        en.id = make_entry_id();
                        en.zone = current_zone_key();
                        cfg.entries.push_back(en);
                    }
                    selected = 0;
                    saveEntries(*w, cfg.entries);
                }
                draw();
            } else if (c == 'e' || c == 'E') {
                if (Worker* w = currentWorker()) editEntry(*w, selected);
                draw();
            } else if (c == 'p' || c == 'P') {
                Worker* w = currentWorker();
                if (!w) { draw(); continue; }
                UiSnapshot s = w->snapshot();
                if (s.passwordNeeded) {
                    if (offline) w->cmdAppendLog(L"离线模式不能提交密码");
                    else {
                        std::string pwd = readLineCooked(L"两步验证密码：", true);
                        if (!pwd.empty()) w->cmdPassword(utf8_to_wide(pwd));
                    }
                } else {
                    w->cmdAppendLog(L"当前不需要两步验证密码");
                }
                draw();
            } else if (c == 'r' || c == 'R') {
                draw();
            }
        }

        auto now = std::chrono::steady_clock::now();
        bool timeUp = std::chrono::duration_cast<std::chrono::milliseconds>(now - lastDraw).count() > 400;
        if (g_dirty.exchange(false) || timeUp) {
            Worker* w = currentWorker();
            if (!w) { draw(); continue; }
            AppConfig cfg = w->configSnapshot();
            UiSnapshot s = w->snapshot();
            bool cfgSame = cfg.entries.size() == lastCfg.entries.size() && cfg.entries.size() > 0
                ? true : cfg.entries.size() == lastCfg.entries.size();
            if (cfgSame) {
                for (size_t i = 0; i < cfg.entries.size(); i++) {
                    const Entry& a = cfg.entries[i]; const Entry& b = lastCfg.entries[i];
                    if (a.target != b.target || a.message != b.message || a.random_time != b.random_time
                        || a.start_time != b.start_time || a.end_time != b.end_time || a.zone != b.zone
                        || a.planned_utc != b.planned_utc || a.last_send_date != b.last_send_date) { cfgSame = false; break; }
                }
            }
            if (first || !cfgSame || !snapshotKeyEquals(s, lastSnap) || timeUp) draw();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }

    rawOff();
    std::cout << "\x1b[?25h\x1b[0m\n";
    mgr->stopAll();
    return 0;
}
