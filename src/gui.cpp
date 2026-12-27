#include "gui.hpp"
#include "qrwnd.hpp"
#include "resource.h"
#include "util.hpp"
#include <windowsx.h>
#include <commctrl.h>
#include <shellapi.h>
#include <algorithm>
#include <cwctype>

namespace tgc {

static const int IDC_TARGET = 1001;
static const int IDC_MESSAGE = 1002;
static const int IDC_TIME = 1003;
static const int IDC_SAVE = 1004;
static const int IDC_LOGIN = 1005;
static const int IDC_SEND = 1006;
static const int IDC_STATUS = 1007;
static const int IDC_ACCOUNT = 1008;
static const int IDC_NEXT = 1009;
static const int IDC_LOG = 1010;
static const int IDC_HINT = 1011;
static const int IDC_PASS = 1012;
static const int IDC_PASSBTN = 1013;
static const UINT WM_TRAY = WM_APP + 20;
static const UINT WM_APP_REFRESH = WM_APP + 1;
static const UINT_PTR TRAY_ICON_ID = 1;

App::App(HINSTANCE inst) : inst_(inst) {}

App::~App() {
    if (font_) DeleteObject(font_);
    if (fontBold_) DeleteObject(fontBold_);
    if (fontMono_) DeleteObject(fontMono_);
}

void App::setDpiAware() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetDpiFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = (SetDpiFn)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (fn) { fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2); return; }
    }
    SetProcessDPIAware();
}

LRESULT CALLBACK App::WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    App* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto cs = (CREATESTRUCTW*)lp;
        self = (App*)cs->lpCreateParams;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)self);
        self->hwnd_ = h;
    } else {
        self = (App*)GetWindowLongPtrW(h, GWLP_USERDATA);
    }
    if (self) return self->handle(msg, wp, lp);
    return DefWindowProcW(h, msg, wp, lp);
}

static HFONT make_font(int px, int weight, const wchar_t* face, bool italic = false) {
    return CreateFontW(-px, 0, 0, 0, weight, italic, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

void App::createWindow() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"tgAutoCheckinMainWnd";
    wc.hIcon = LoadIconW(inst_, MAKEINTRESOURCEW(IDI_APP));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    font_ = make_font(15, FW_NORMAL, L"Microsoft YaHei UI");
    fontBold_ = make_font(17, FW_SEMIBOLD, L"Microsoft YaHei UI");
    fontMono_ = make_font(13, FW_NORMAL, L"Consolas");

    hwnd_ = CreateWindowExW(0, L"tgAutoCheckinMainWnd", L"tgAutoCheckin", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 760, 560, nullptr, nullptr, inst_, this);
    if (!hwnd_) return;

    auto makeStatic = [&](const wchar_t* text, int x, int y, int w, int h) -> HWND {
        HWND hCtl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE, x, y, w, h, hwnd_, nullptr, inst_, nullptr);
        SendMessageW(hCtl, WM_SETFONT, (WPARAM)font_, TRUE);
        return hCtl;
    };
    auto makeEdit = [&](int id, int x, int y, int w, int h, DWORD extra) -> HWND {
        HWND hCtl = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | extra, x, y, w, h, hwnd_, (HMENU)(INT_PTR)id, inst_, nullptr);
        SendMessageW(hCtl, WM_SETFONT, (WPARAM)font_, TRUE);
        return hCtl;
    };
    auto makeButton = [&](const wchar_t* text, int id, int x, int y, int w, int h) -> HWND {
        HWND hCtl = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, x, y, w, h, hwnd_, (HMENU)(INT_PTR)id, inst_, nullptr);
        SendMessageW(hCtl, WM_SETFONT, (WPARAM)font_, TRUE);
        return hCtl;
    };

    HWND title = makeStatic(L"TG 签到", 24, 18, 200, 28);
    SendMessageW(title, WM_SETFONT, (WPARAM)fontBold_, TRUE);

    makeStatic(L"目标用户名", 24, 62, 110, 22);
    target_ = makeEdit(IDC_TARGET, 140, 58, 330, 28, ES_AUTOHSCROLL);

    makeStatic(L"消息内容", 24, 102, 110, 22);
    message_ = makeEdit(IDC_MESSAGE, 140, 98, 330, 28, ES_AUTOHSCROLL);

    makeStatic(L"发送时间", 24, 142, 110, 22);
    time_ = makeEdit(IDC_TIME, 140, 138, 90, 28, ES_AUTOHSCROLL | ES_CENTER);

    hintLbl_ = makeStatic(L"格式 HH:MM", 240, 142, 230, 22);
    SendMessageW(hintLbl_, WM_SETFONT, (WPARAM)fontMono_, TRUE);

    saveBtn_ = makeButton(L"保存设置", IDC_SAVE, 140, 180, 105, 32);
    loginBtn_ = makeButton(L"扫码登录", IDC_LOGIN, 255, 180, 105, 32);
    sendBtn_ = makeButton(L"立即发送", IDC_SEND, 370, 180, 105, 32);

    HWND sep1 = makeStatic(L"", 24, 228, 500, 1);
    (void)sep1;

    statusLbl_ = makeStatic(L"状态：未连接", 24, 242, 250, 22);
    accountLbl_ = makeStatic(L"账号：未登录", 300, 242, 260, 22);
    nextLbl_ = makeStatic(L"下次定时：", 24, 268, 500, 22);

    passHint_ = makeStatic(L"两步验证", 24, 306, 200, 22);
    editPass_ = makeEdit(IDC_PASS + 100, 236, 300, 150, 28, ES_AUTOHSCROLL | ES_PASSWORD);
    passBtn_ = makeButton(L"提交两步验证", IDC_PASSBTN, 398, 298, 130, 30);

    HWND logLabel = makeStatic(L"运行记录", 24, 340, 120, 22);
    (void)logLabel;
    logEdit_ = makeEdit(IDC_LOG, 24, 368, 500, 140, ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL);
    SendMessageW(logEdit_, WM_SETFONT, (WPARAM)fontMono_, TRUE);

    for (HWND c : { target_, message_, time_ }) {
        SendMessageW(c, EM_SETLIMITTEXT, 256, 0);
    }
    SendMessageW(logEdit_, EM_SETLIMITTEXT, 0, 0);
    EnableWindow(editPass_, FALSE);
    EnableWindow(passBtn_, FALSE);
}

void App::createTray() {
    icon_ = LoadIconW(inst_, MAKEINTRESOURCEW(IDI_APP));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = TRAY_ICON_ID;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAY;
    nid_.hIcon = icon_;
    wcscpy_s(nid_.szTip, L"tgAutoCheckin");
    Shell_NotifyIconW(NIM_ADD, &nid_);
    nid_.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &nid_);
}

void App::removeTray() {
    Shell_NotifyIconW(NIM_DELETE, &nid_);
}

void App::showMain() {
    ShowWindow(hwnd_, SW_SHOW);
    ShowWindow(hwnd_, SW_RESTORE);
    SetForegroundWindow(hwnd_);
}

void App::showQrWindow() {
    UiSnapshot s = worker_->snapshot();
    if (!s.qrVisible) {
        worker_->cmdAppendLog(L"当前没有待扫描的二维码，请先点击扫码登录");
        return;
    }
    if (qrWnd_) { DestroyWindow(qrWnd_); qrWnd_ = nullptr; }
    qrWnd_ = createQrWindow(inst_, hwnd_, s.qrUrl, s.qrExpires);
    if (qrWnd_) ShowWindow(qrWnd_, SW_SHOW);
}

void App::saveFromUi() {
    wchar_t buf[512];
    AppConfig cfg;
    GetWindowTextW(target_, buf, 512); cfg.target = buf;
    GetWindowTextW(message_, buf, 512); cfg.message = buf;
    GetWindowTextW(time_, buf, 512); cfg.send_time = buf;
    while (!cfg.target.empty() && iswspace(cfg.target.front())) cfg.target.erase(cfg.target.begin());
    while (!cfg.target.empty() && iswspace(cfg.target.back())) cfg.target.pop_back();
    while (!cfg.message.empty() && cfg.message.back() == L'\r') cfg.message.pop_back();
    int hh = 0, mm = 0;
    if (!parse_time_hhmm(cfg.send_time, hh, mm)) {
        MessageBoxW(hwnd_, L"发送时间格式应为 HH:MM，例如 09:00", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    if (cfg.target.empty()) {
        MessageBoxW(hwnd_, L"目标用户名不能为空", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    if (cfg.message.empty()) {
        MessageBoxW(hwnd_, L"消息内容不能为空", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    worker_->cmdSave(cfg);
}

void App::refreshUi() {
    if (!worker_) return;
    UiSnapshot s = worker_->snapshot();
    wchar_t buf[512];
    swprintf_s(buf, L"状态：%s", s.status.c_str());
    SetWindowTextW(statusLbl_, buf);
    swprintf_s(buf, L"账号：%s", s.loggedIn ? s.account.c_str() : L"未登录");
    SetWindowTextW(accountLbl_, buf);
    swprintf_s(buf, L"下次定时：%s", s.nextSend.empty() ? L"--" : s.nextSend.c_str());
    SetWindowTextW(nextLbl_, buf);

    // 日志整体重建，避免逐条追加在刷新竞态下重复
    std::wstring all;
    for (const auto& line : s.log) { all += line; all += L"\r\n"; }
    if (all != lastLogText_) {
        SetWindowTextW(logEdit_, all.c_str());
        int len = GetWindowTextLengthW(logEdit_);
        SendMessageW(logEdit_, EM_SETSEL, len, len);
        SendMessageW(logEdit_, EM_SCROLLCARET, 0, 0);
        lastLogText_ = all;
    }
    lastLogCount_ = s.log.size();

    if (s.passwordNeeded != passwordShown_) {
        passwordShown_ = s.passwordNeeded;
        EnableWindow(editPass_, passwordShown_);
        EnableWindow(passBtn_, passwordShown_);
        if (passwordShown_) {
            SetWindowTextW(editPass_, L"");
            SetFocus(editPass_);
        }
    }
    if (passwordShown_) {
        std::wstring ph = s.passwordHint.empty() ? L"两步验证密码" : (L"密码提示：" + s.passwordHint);
        SetWindowTextW(passHint_, ph.c_str());
    } else {
        SetWindowTextW(passHint_, L"两步验证");
    }

    if (s.qrVisible) {
        if (!qrWnd_) {
            qrWnd_ = createQrWindow(inst_, hwnd_, s.qrUrl, s.qrExpires);
            if (qrWnd_) ShowWindow(qrWnd_, SW_SHOW);
        } else {
            updateQrWindow(qrWnd_, s.qrUrl, s.qrExpires);
        }
    } else if (qrWnd_) {
        DestroyWindow(qrWnd_);
        qrWnd_ = nullptr;
    }

    // 托盘提示
    swprintf_s(buf, L"tgAutoCheckin - %s", s.status.c_str());
    if (wcscmp(buf, nid_.szTip) != 0) {
        wcscpy_s(nid_.szTip, buf);
        Shell_NotifyIconW(NIM_MODIFY, &nid_);
    }
}

void App::showTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, 1, L"打开主界面");
    AppendMenuW(menu, MF_STRING, 2, L"立即发送");
    AppendMenuW(menu, MF_STRING, 3, L"扫码登录");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 4, L"退出");
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (cmd == 1) showMain();
    else if (cmd == 2) worker_->cmdSendNow();
    else if (cmd == 3) { showMain(); worker_->cmdLogin(); }
    else if (cmd == 4) { exiting_ = true; DestroyWindow(hwnd_); }
}

LRESULT App::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND: {
        int id = LOWORD(wp);
        if (id == IDC_SAVE) { saveFromUi(); return 0; }
        if (id == IDC_LOGIN) { worker_->cmdLogin(); return 0; }
        if (id == IDC_SEND) { worker_->cmdSendNow(); return 0; }
        if (id == IDC_PASSBTN) {
            wchar_t pwd[256];
            GetWindowTextW(editPass_, pwd, 256);
            worker_->cmdPassword(pwd);
            SecureZeroMemory(pwd, sizeof(pwd));
            return 0;
        }
        return 0;
    }
    case WM_APP_REFRESH:
        refreshUi();
        return 0;
    case WM_TRAY:
        if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) { showTrayMenu(); return 0; }
        if (LOWORD(lp) == WM_LBUTTONDBLCLK) { showMain(); return 0; }
        return 0;
    case WM_CLOSE:
        if (!exiting_) { ShowWindow(hwnd_, SW_HIDE); return 0; }
        DestroyWindow(hwnd_);
        return 0;
    case WM_DESTROY:
        if (timer_) { KillTimer(hwnd_, timer_); timer_ = 0; }
        if (worker_) worker_->stop();
        removeTray();
        PostQuitMessage(0);
        return 0;
    case WM_TIMER:
        refreshUi();
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED) { ShowWindow(hwnd_, SW_HIDE); return 0; }
        return 0;
    default:
        return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

int App::run() {
    setDpiAware();

    createWindow();
    worker_ = std::make_unique<Worker>(hwnd_);

    AppConfig cfg = worker_->configSnapshot();
    SetWindowTextW(target_, cfg.target.c_str());
    SetWindowTextW(message_, cfg.message.c_str());
    SetWindowTextW(time_, cfg.send_time.c_str());

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    createTray();
    worker_->start();
    timer_ = SetTimer(hwnd_, 1, 300, nullptr);
    refreshUi();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    worker_->stop();
    return 0;
}

} // namespace tgc
