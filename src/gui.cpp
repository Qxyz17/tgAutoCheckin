#include "gui.hpp"
#include "qrwnd.hpp"
#include "resource.h"
#include "scheduler.hpp"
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
static const int IDC_END = 1014;
static const int IDC_LIST = 1015;
static const int IDC_ZONE = 1016;
static const int IDC_ADD = 1017;
static const int IDC_DEL = 1018;
static const int IDC_RADIO_FIXED = 1019;
static const int IDC_RADIO_RANDOM = 1020;
static const int IDC_ACCOUNT_COMBO = 1021;
static const int IDC_ACCOUNT_NEW = 1022;
static const int IDC_ACCOUNT_RENAME = 1023;
static const int IDC_ACCOUNT_DELETE = 1024;
static const int IDC_TEMPLATE_COMBO = 1025;
static const int IDC_TEMPLATE_CREATE = 1026;
static const int IDC_TEMPLATE_APPLY = 1027;
static const int IDC_TEMPLATE_DELETE = 1028;
static const UINT WM_TRAY = WM_APP + 20;
static const UINT WM_APP_REFRESH = WM_APP + 1;
static const UINT WM_APP_SELECT = WM_APP + 30;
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

static std::wstring time_summary(const Entry& en) {
    if (!en.random_time) return en.start_time;
    return en.start_time + L" - " + en.end_time;
}

struct PromptState {
    std::wstring title;
    std::wstring prompt;
    std::wstring value;
    HFONT font = nullptr;
    HWND edit = nullptr;
    bool done = false;
    bool ok = false;
};

static LRESULT CALLBACK promptProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    PromptState* st = (PromptState*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE: {
        auto cs = (CREATESTRUCTW*)lp;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    case WM_CREATE: {
        st = (PromptState*)((CREATESTRUCTW*)lp)->lpCreateParams;
        if (!st) return -1;
        HINSTANCE inst = GetModuleHandleW(nullptr);
        st->font = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
        HWND lbl = CreateWindowExW(0, L"STATIC", st->prompt.c_str(), WS_CHILD | WS_VISIBLE, 16, 14, 390, 22, h, (HMENU)1001, inst, nullptr);
        SendMessageW(lbl, WM_SETFONT, (WPARAM)st->font, TRUE);
        st->edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", st->value.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
            16, 42, 390, 28, h, (HMENU)1002, inst, nullptr);
        SendMessageW(st->edit, WM_SETFONT, (WPARAM)st->font, TRUE);
        SendMessageW(st->edit, EM_SETLIMITTEXT, 256, 0);
        HWND okBtn = CreateWindowExW(0, L"BUTTON", L"确定", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            240, 82, 80, 28, h, (HMENU)IDOK, inst, nullptr);
        SendMessageW(okBtn, WM_SETFONT, (WPARAM)st->font, TRUE);
        HWND cancelBtn = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
            328, 82, 80, 28, h, (HMENU)IDCANCEL, inst, nullptr);
        SendMessageW(cancelBtn, WM_SETFONT, (WPARAM)st->font, TRUE);
        SetFocus(st->edit);
        return 0;
    }
    case WM_COMMAND:
        if (!st) return 0;
        if (LOWORD(wp) == IDOK) {
            wchar_t buf[512] = { 0 };
            GetWindowTextW(st->edit, buf, 512);
            std::wstring value = buf;
            while (!value.empty() && iswspace(value.front())) value.erase(value.begin());
            while (!value.empty() && iswspace(value.back())) value.pop_back();
            st->value = value;
            st->ok = true;
            st->done = true;
            DestroyWindow(h);
            return 0;
        }
        if (LOWORD(wp) == IDCANCEL) {
            st->done = true;
            DestroyWindow(h);
            return 0;
        }
        return 0;
    case WM_CLOSE:
        if (st) st->done = true;
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (st) {
            st->done = true;
            if (st->font) { DeleteObject(st->font); st->font = nullptr; }
        }
        return 0;
    default:
        return DefWindowProcW(h, msg, wp, lp);
    }
}

static bool promptText(HWND parent, const wchar_t* title, const wchar_t* prompt, std::wstring& value) {
    static bool registered = false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = promptProc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.lpszClassName = L"tgAutoCheckinPromptWnd";
        RegisterClassExW(&wc);
        registered = true;
    }
    PromptState st;
    st.title = title;
    st.prompt = prompt;
    st.value = value;
    RECT rc{};
    if (parent && GetWindowRect(parent, &rc)) {
        // use parent rect for centering
    } else {
        rc.right = 800;
        rc.bottom = 600;
    }
    const int w = 430, h = 160;
    int x = rc.left + ((rc.right - rc.left) - w) / 2;
    int y = rc.top + ((rc.bottom - rc.top) - h) / 2;
    HWND dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"tgAutoCheckinPromptWnd", title, WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
        x, y, w, h, parent, nullptr, inst, &st);
    if (!dlg) return false;
    EnableWindow(parent, FALSE);
    MSG msg;
    while (!st.done) {
        BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r <= 0) {
            if (r == 0) PostQuitMessage((int)msg.wParam);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(dlg, WM_COMMAND, IDOK, 0);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            SendMessageW(dlg, WM_COMMAND, IDCANCEL, 0);
            break;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (IsWindow(dlg)) DestroyWindow(dlg);
    EnableWindow(parent, TRUE);
    if (parent) SetForegroundWindow(parent);
    if (st.ok) value = st.value;
    return st.ok;
}

static bool validateEntryFields(const Entry& en, std::wstring& err) {
    if (en.target.empty()) { err = L"目标用户名不能为空"; return false; }
    if (en.message.empty()) { err = L"消息内容不能为空"; return false; }
    int hh = 0, mm = 0;
    if (!parse_time_hhmm(en.start_time, hh, mm)) { err = L"时间格式应为 HH:MM，例如 09:00"; return false; }
    if (en.random_time) {
        int eh = 0, em = 0;
        if (!parse_time_hhmm(en.end_time, eh, em)) { err = L"结束时间格式应为 HH:MM，例如 09:30"; return false; }
        if (eh * 60 + em < hh * 60 + mm) { err = L"结束时间不能早于开始时间"; return false; }
    }
    return true;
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
        CW_USEDEFAULT, CW_USEDEFAULT, 980, 860, nullptr, nullptr, inst_, this);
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

    makeStatic(L"当前账号", 24, 54, 80, 22);
    accountCombo_ = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
        104, 50, 230, 220, hwnd_, (HMENU)(INT_PTR)IDC_ACCOUNT_COMBO, inst_, nullptr);
    SendMessageW(accountCombo_, WM_SETFONT, (WPARAM)font_, TRUE);
    newAccountBtn_ = makeButton(L"新建账号", IDC_ACCOUNT_NEW, 344, 50, 100, 28);
    renameAccountBtn_ = makeButton(L"重命名", IDC_ACCOUNT_RENAME, 452, 50, 80, 28);
    deleteAccountBtn_ = makeButton(L"删除账号", IDC_ACCOUNT_DELETE, 540, 50, 100, 28);

    list_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
        24, 92, 300, 390, hwnd_, (HMENU)(INT_PTR)IDC_LIST, inst_, nullptr);
    SendMessageW(list_, WM_SETFONT, (WPARAM)font_, TRUE);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT);
    {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH;
        col.cx = 150;
        col.pszText = (LPWSTR)L"目标";
        ListView_InsertColumn(list_, 0, &col);
        col.cx = 140;
        col.pszText = (LPWSTR)L"时间";
        ListView_InsertColumn(list_, 1, &col);
    }
    addBtn_ = makeButton(L"添加条目", IDC_ADD, 24, 490, 142, 28);
    delBtn_ = makeButton(L"删除条目", IDC_DEL, 182, 490, 142, 28);

    const int lx = 338, ex = 452, ew = 380;
    makeStatic(L"目标用户名", lx, 96, 110, 22);
    target_ = makeEdit(IDC_TARGET, ex, 92, ew, 28, ES_AUTOHSCROLL);

    makeStatic(L"消息内容", lx, 136, 110, 22);
    message_ = makeEdit(IDC_MESSAGE, ex, 132, ew, 28, ES_AUTOHSCROLL);

    makeStatic(L"发送方式", lx, 176, 110, 22);
    radioFixed_ = CreateWindowExW(0, L"BUTTON", L"固定时间", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON | WS_GROUP,
        ex, 174, 100, 24, hwnd_, (HMENU)(INT_PTR)IDC_RADIO_FIXED, inst_, nullptr);
    SendMessageW(radioFixed_, WM_SETFONT, (WPARAM)font_, TRUE);
    radioRandom_ = CreateWindowExW(0, L"BUTTON", L"范围内随机", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTORADIOBUTTON,
        ex + 110, 174, 130, 24, hwnd_, (HMENU)(INT_PTR)IDC_RADIO_RANDOM, inst_, nullptr);
    SendMessageW(radioRandom_, WM_SETFONT, (WPARAM)font_, TRUE);

    hintLbl_ = makeStatic(L"开始时间", lx, 216, 110, 22);
    time_ = makeEdit(IDC_TIME, ex, 212, 90, 28, ES_AUTOHSCROLL | ES_CENTER);
    endLabel_ = makeStatic(L"结束时间", ex + 110, 216, 70, 22);
    end_ = makeEdit(IDC_END, ex + 190, 212, 90, 28, ES_AUTOHSCROLL | ES_CENTER);

    makeStatic(L"时区", lx, 256, 110, 22);
    zoneCombo_ = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
        ex, 252, ew, 240, hwnd_, (HMENU)(INT_PTR)IDC_ZONE, inst_, nullptr);
    SendMessageW(zoneCombo_, WM_SETFONT, (WPARAM)font_, TRUE);

    saveBtn_ = makeButton(L"保存设置", IDC_SAVE, ex, 296, 110, 32);
    loginBtn_ = makeButton(L"扫码登录", IDC_LOGIN, ex + 120, 296, 110, 32);
    sendBtn_ = makeButton(L"立即发送", IDC_SEND, ex + 240, 296, 110, 32);

    makeStatic(L"模板", lx, 344, 54, 22);
    templateCombo_ = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
        396, 340, 170, 240, hwnd_, (HMENU)(INT_PTR)IDC_TEMPLATE_COMBO, inst_, nullptr);
    SendMessageW(templateCombo_, WM_SETFONT, (WPARAM)font_, TRUE);
    tplCreateBtn_ = makeButton(L"条目存为模板", IDC_TEMPLATE_CREATE, 576, 340, 108, 28);
    tplApplyBtn_ = makeButton(L"添加到账号", IDC_TEMPLATE_APPLY, 692, 340, 100, 28);
    tplDeleteBtn_ = makeButton(L"删除模板", IDC_TEMPLATE_DELETE, 800, 340, 88, 28);

    statusLbl_ = makeStatic(L"状态：未连接", 24, 540, 220, 22);
    accountLbl_ = makeStatic(L"账号：未登录", 250, 540, 300, 22);
    nextLbl_ = makeStatic(L"下次定时：", 24, 570, 900, 22);

    passHint_ = makeStatic(L"两步验证", 560, 540, 160, 22);
    editPass_ = makeEdit(IDC_PASS + 100, 720, 536, 130, 26, ES_AUTOHSCROLL | ES_PASSWORD);
    passBtn_ = makeButton(L"提交校验", IDC_PASSBTN, 858, 536, 92, 28);

    HWND logLabel = makeStatic(L"运行记录", 24, 600, 120, 22);
    (void)logLabel;
    logEdit_ = makeEdit(IDC_LOG, 24, 624, 900, 160, ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL);
    SendMessageW(logEdit_, WM_SETFONT, (WPARAM)fontMono_, TRUE);

    for (HWND c : { target_, message_, time_, end_ }) {
        SendMessageW(c, EM_SETLIMITTEXT, 256, 0);
    }
    SendMessageW(logEdit_, EM_SETLIMITTEXT, 0, 0);
    EnableWindow(editPass_, FALSE);
    EnableWindow(passBtn_, FALSE);
}

void App::fillZoneCombo() {
    SendMessageW(zoneCombo_, CB_RESETCONTENT, 0, 0);
    for (const auto& z : zones_) {
        SendMessageW(zoneCombo_, CB_ADDSTRING, 0, (LPARAM)z.label.c_str());
    }
}

void App::fillEntryList() {
    ListView_DeleteAllItems(list_);
    for (int i = 0; i < (int)entries_.size(); i++) {
        const Entry& en = entries_[i];
        LVITEMW it{};
        it.mask = LVIF_TEXT;
        it.iItem = i;
        it.pszText = (LPWSTR)en.target.c_str();
        ListView_InsertItem(list_, &it);
        std::wstring t = time_summary(en);
        ListView_SetItemText(list_, i, 1, (LPWSTR)t.c_str());
    }
}

void App::updateModeUi() {
    bool random = SendMessageW(radioRandom_, BM_GETCHECK, 0, 0) == BST_CHECKED;
    ShowWindow(endLabel_, random ? SW_SHOW : SW_HIDE);
    ShowWindow(end_, random ? SW_SHOW : SW_HIDE);
    SetWindowTextW(hintLbl_, random ? L"开始时间" : L"发送时间");
}

void App::loadEntryToUi(int index) {
    if (index < 0 || index >= (int)entries_.size()) return;
    loading_ = true;
    const Entry& en = entries_[index];
    SetWindowTextW(target_, en.target.c_str());
    SetWindowTextW(message_, en.message.c_str());
    SetWindowTextW(time_, en.start_time.c_str());
    SetWindowTextW(end_, en.end_time.c_str());
    SendMessageW(radioFixed_, BM_SETCHECK, en.random_time ? BST_UNCHECKED : BST_CHECKED, 0);
    SendMessageW(radioRandom_, BM_SETCHECK, en.random_time ? BST_CHECKED : BST_UNCHECKED, 0);
    int zidx = 0;
    for (int i = 0; i < (int)zones_.size(); i++) {
        if (_wcsicmp(zones_[i].key.c_str(), en.zone.c_str()) == 0) { zidx = i; break; }
    }
    SendMessageW(zoneCombo_, CB_SETCURSEL, zidx, 0);
    updateModeUi();
    loading_ = false;
}

void App::captureEntryFromUi(int index) {
    if (index < 0 || index >= (int)entries_.size()) return;
    Entry& en = entries_[index];
    wchar_t buf[512];
    GetWindowTextW(target_, buf, 512);
    std::wstring target = buf;
    while (!target.empty() && iswspace(target.front())) target.erase(target.begin());
    while (!target.empty() && iswspace(target.back())) target.pop_back();
    GetWindowTextW(message_, buf, 512);
    std::wstring message = buf;
    while (!message.empty() && message.back() == L'\r') message.pop_back();
    GetWindowTextW(time_, buf, 512);
    std::wstring start = buf;
    while (!start.empty() && iswspace(start.front())) start.erase(start.begin());
    while (!start.empty() && iswspace(start.back())) start.pop_back();
    bool random = SendMessageW(radioRandom_, BM_GETCHECK, 0, 0) == BST_CHECKED;
    std::wstring end = start;
    if (random) {
        GetWindowTextW(end_, buf, 512);
        end = buf;
        while (!end.empty() && iswspace(end.front())) end.erase(end.begin());
        while (!end.empty() && iswspace(end.back())) end.pop_back();
    }
    int zidx = (int)SendMessageW(zoneCombo_, CB_GETCURSEL, 0, 0);
    std::wstring zone = (zidx >= 0 && zidx < (int)zones_.size()) ? zones_[zidx].key : L"Asia/Shanghai";
    bool scheduleChanged = en.random_time != random || en.start_time != start || en.end_time != end || en.zone != zone;
    en.target = target;
    en.message = message;
    en.random_time = random;
    en.start_time = start;
    en.end_time = end;
    en.zone = zone;
    if (scheduleChanged) en.planned_utc = 0;
}

void App::onListSelChange() {
    if (loading_) return;
    int sel = ListView_GetNextItem(list_, -1, LVNI_SELECTED);
    if (sel < 0 || sel == selected_) return;
    if (selected_ >= 0 && selected_ < (int)entries_.size()) {
        captureEntryFromUi(selected_);
        // 刷新列表显示，但不重建列表避免选中丢失
        const Entry& en = entries_[selected_];
        ListView_SetItemText(list_, selected_, 0, (LPWSTR)en.target.c_str());
        std::wstring t = time_summary(en);
        ListView_SetItemText(list_, selected_, 1, (LPWSTR)t.c_str());
    }
    selected_ = sel;
    loadEntryToUi(selected_);
}

void App::onAddEntry() {
    if (selected_ >= 0 && selected_ < (int)entries_.size()) captureEntryFromUi(selected_);
    Entry en;
    en.id = make_entry_id();
    en.zone = current_zone_key();
    entries_.push_back(en);
    fillEntryList();
    int idx = (int)entries_.size() - 1;
    selected_ = idx;
    ListView_SetItemState(list_, idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list_, idx, FALSE);
    loadEntryToUi(idx);
}

void App::onDeleteEntry() {
    if (selected_ < 0 || selected_ >= (int)entries_.size()) return;
    entries_.erase(entries_.begin() + selected_);
    if (entries_.empty()) {
        Entry en;
        en.id = make_entry_id();
        en.zone = current_zone_key();
        entries_.push_back(en);
    }
    selected_ = -1;
    fillEntryList();
    selected_ = 0;
    ListView_SetItemState(list_, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    loadEntryToUi(0);
}

void App::fillAccountCombo() {
    if (!accountCombo_ || !manager_) return;
    loadingAccounts_ = true;
    accounts_ = manager_->accounts();
    SendMessageW(accountCombo_, CB_RESETCONTENT, 0, 0);
    int active = 0;
    for (int i = 0; i < (int)accounts_.size(); i++) {
        SendMessageW(accountCombo_, CB_ADDSTRING, 0, (LPARAM)accounts_[(size_t)i].label.c_str());
        if (accounts_[(size_t)i].id == accountId_) active = i;
    }
    if (!accounts_.empty()) SendMessageW(accountCombo_, CB_SETCURSEL, active, 0);
    loadingAccounts_ = false;
}

void App::fillTemplateCombo() {
    if (!templateCombo_ || !manager_) return;
    templates_ = manager_->templates();
    SendMessageW(templateCombo_, CB_RESETCONTENT, 0, 0);
    for (const auto& t : templates_) {
        std::wstring text = t.name + L"  " + t.target;
        SendMessageW(templateCombo_, CB_ADDSTRING, 0, (LPARAM)text.c_str());
    }
    SendMessageW(templateCombo_, CB_SETCURSEL, templates_.empty() ? (WPARAM)-1 : 0, 0);
}

void App::switchAccount(const std::string& id) {
    if (!manager_) return;
    if (worker_ && accountId_ == id) return;
    if (worker_) {
        if (selected_ >= 0) captureEntryFromUi(selected_);
        AppConfig old = worker_->configSnapshot();
        old.entries = entries_;
        worker_->cmdSave(old);
    }
    accountId_ = id;
    worker_ = manager_->worker(id);
    if (!worker_) {
        entries_.clear();
        selected_ = -1;
        fillEntryList();
        return;
    }
    AppConfig cfg = worker_->configSnapshot();
    entries_ = cfg.entries;
    fillEntryList();
    selected_ = entries_.empty() ? -1 : 0;
    if (selected_ >= 0) {
        ListView_SetItemState(list_, selected_, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        loadEntryToUi(selected_);
    }
    refreshUi();
}

void App::onAccountChanged() {
    if (loadingAccounts_ || !manager_) return;
    int idx = (int)SendMessageW(accountCombo_, CB_GETCURSEL, 0, 0);
    auto accts = manager_->accounts();
    if (idx < 0 || idx >= (int)accts.size()) return;
    switchAccount(accts[(size_t)idx].id);
}

void App::onNewAccount() {
    if (!manager_) return;
    std::wstring label;
    if (!promptText(hwnd_, L"新建账号", L"账号名称（留空自动命名）：", label)) return;
    std::string id;
    if (!manager_->createAccount(label, id)) {
        MessageBoxW(hwnd_, L"创建账号失败", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    switchAccount(id);
    fillAccountCombo();
    if (worker_) worker_->cmdAppendLog(L"账号已创建");
}

void App::onRenameAccount() {
    if (!manager_ || !worker_) return;
    std::wstring label;
    for (const auto& a : manager_->accounts()) {
        if (a.id == accountId_) { label = a.label; break; }
    }
    if (label.empty()) label = L"账号";
    if (!promptText(hwnd_, L"重命名账号", L"账号名称：", label) || label.empty()) return;
    if (!manager_->renameAccount(accountId_, label)) {
        MessageBoxW(hwnd_, L"重命名失败", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    fillAccountCombo();
    worker_->cmdAppendLog(L"账号已重命名");
}

void App::onDeleteAccount() {
    if (!manager_) return;
    if (accountId_ == kDefaultAccountId) {
        MessageBoxW(hwnd_, L"主账号不能删除", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    if (MessageBoxW(hwnd_, L"删除当前账号及其本地配置？本地会话数据会保留为备份。", L"tgAutoCheckin", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (!manager_->deleteAccount(accountId_)) {
        MessageBoxW(hwnd_, L"删除账号失败", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    worker_ = nullptr;
    accountId_.clear();
    switchAccount(kDefaultAccountId);
    fillAccountCombo();
    if (worker_) worker_->cmdAppendLog(L"账号已删除");
}

void App::onTemplateCreate() {
    if (!manager_ || !worker_) return;
    if (selected_ >= 0) captureEntryFromUi(selected_);
    if (selected_ < 0 || selected_ >= (int)entries_.size()) return;
    std::wstring err;
    if (!validateEntryFields(entries_[(size_t)selected_], err)) {
        MessageBoxW(hwnd_, err.c_str(), L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    const Entry& en = entries_[(size_t)selected_];
    std::wstring name = en.target + L" " + en.message;
    if (!promptText(hwnd_, L"保存为模板", L"模板名称：", name) || name.empty()) return;
    MessageTemplate t = template_from_entry(name, en);
    std::string id = manager_->createTemplate(t);
    if (id.empty()) {
        MessageBoxW(hwnd_, L"模板保存失败", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    fillTemplateCombo();
    templates_ = manager_->templates();
    for (int i = 0; i < (int)templates_.size(); i++) {
        if (templates_[(size_t)i].id == id) {
            SendMessageW(templateCombo_, CB_SETCURSEL, i, 0);
            break;
        }
    }
    worker_->cmdAppendLog(L"模板已保存：" + t.name);
}

void App::onTemplateApply() {
    if (!manager_ || !worker_) return;
    int idx = (int)SendMessageW(templateCombo_, CB_GETCURSEL, 0, 0);
    auto tpls = manager_->templates();
    if (idx < 0 || idx >= (int)tpls.size()) return;
    if (selected_ >= 0) captureEntryFromUi(selected_);
    entries_.push_back(entry_from_template(tpls[(size_t)idx]));
    selected_ = (int)entries_.size() - 1;
    AppConfig cfg = worker_->configSnapshot();
    cfg.entries = entries_;
    worker_->cmdSave(cfg);
    fillEntryList();
    ListView_SetItemState(list_, selected_, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    ListView_EnsureVisible(list_, selected_, FALSE);
    loadEntryToUi(selected_);
    worker_->cmdAppendLog(L"已添加模板：" + tpls[(size_t)idx].name);
}

void App::onTemplateDelete() {
    if (!manager_ || !worker_) return;
    int idx = (int)SendMessageW(templateCombo_, CB_GETCURSEL, 0, 0);
    auto tpls = manager_->templates();
    if (idx < 0 || idx >= (int)tpls.size()) return;
    if (MessageBoxW(hwnd_, L"删除选中的模板？账号中已添加的条目会保留。", L"tgAutoCheckin", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (!manager_->deleteTemplate(tpls[(size_t)idx].id)) {
        MessageBoxW(hwnd_, L"删除模板失败", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    fillTemplateCombo();
    worker_->cmdAppendLog(L"模板已删除");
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
    if (!worker_) return;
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
    if (!worker_) return;
    if (selected_ >= 0 && selected_ < (int)entries_.size()) captureEntryFromUi(selected_);
    if (entries_.empty()) {
        MessageBoxW(hwnd_, L"至少需要一个条目", L"tgAutoCheckin", MB_ICONWARNING);
        return;
    }
    for (int i = 0; i < (int)entries_.size(); i++) {
        Entry& en = entries_[i];
        int hh = 0, mm = 0;
        if (en.target.empty()) { selected_ = i; ListView_SetItemState(list_, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); loadEntryToUi(i); MessageBoxW(hwnd_, L"目标用户名不能为空", L"tgAutoCheckin", MB_ICONWARNING); return; }
        if (en.message.empty()) { selected_ = i; ListView_SetItemState(list_, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); loadEntryToUi(i); MessageBoxW(hwnd_, L"消息内容不能为空", L"tgAutoCheckin", MB_ICONWARNING); return; }
        if (!parse_time_hhmm(en.start_time, hh, mm)) { selected_ = i; ListView_SetItemState(list_, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); loadEntryToUi(i); MessageBoxW(hwnd_, L"时间格式应为 HH:MM，例如 09:00", L"tgAutoCheckin", MB_ICONWARNING); return; }
        int sh = hh, sm = mm;
        int eh = hh, em = mm;
        if (en.random_time) {
            if (!parse_time_hhmm(en.end_time, eh, em)) { selected_ = i; ListView_SetItemState(list_, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); loadEntryToUi(i); MessageBoxW(hwnd_, L"结束时间格式应为 HH:MM，例如 09:30", L"tgAutoCheckin", MB_ICONWARNING); return; }
            if (eh * 60 + em < sh * 60 + sm) { selected_ = i; ListView_SetItemState(list_, i, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED); loadEntryToUi(i); MessageBoxW(hwnd_, L"结束时间不能早于开始时间", L"tgAutoCheckin", MB_ICONWARNING); return; }
        } else {
            en.end_time = en.start_time;
        }
    }
    AppConfig cfg;
    cfg.entries = entries_;
    worker_->cmdSave(cfg);
    fillEntryList();
    if (selected_ >= 0) ListView_SetItemState(list_, selected_, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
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
    else if (cmd == 2) {
        if (worker_ && selected_ >= 0 && selected_ < (int)entries_.size()) {
            captureEntryFromUi(selected_);
            worker_->cmdSendNow(entries_[selected_].target, entries_[selected_].message);
        }
    }
    else if (cmd == 3) { showMain(); if (worker_) worker_->cmdLogin(); }
    else if (cmd == 4) { exiting_ = true; DestroyWindow(hwnd_); }
}

LRESULT App::handle(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_COMMAND: {
        int id = LOWORD(wp);
        int code = HIWORD(wp);
        if (id == IDC_SAVE && code == BN_CLICKED) { saveFromUi(); return 0; }
        if (id == IDC_ACCOUNT_NEW && code == BN_CLICKED) { onNewAccount(); return 0; }
        if (id == IDC_ACCOUNT_RENAME && code == BN_CLICKED) { onRenameAccount(); return 0; }
        if (id == IDC_ACCOUNT_DELETE && code == BN_CLICKED) { onDeleteAccount(); return 0; }
        if (id == IDC_TEMPLATE_CREATE && code == BN_CLICKED) { onTemplateCreate(); return 0; }
        if (id == IDC_TEMPLATE_APPLY && code == BN_CLICKED) { onTemplateApply(); return 0; }
        if (id == IDC_TEMPLATE_DELETE && code == BN_CLICKED) { onTemplateDelete(); return 0; }
        if (id == IDC_ACCOUNT_COMBO && code == CBN_SELCHANGE) { onAccountChanged(); return 0; }
        if (id == IDC_TEMPLATE_COMBO && code == CBN_SELCHANGE) { return 0; }
        if (id == IDC_LOGIN && code == BN_CLICKED) { if (worker_) worker_->cmdLogin(); return 0; }
        if (id == IDC_SEND && code == BN_CLICKED) {
            if (!worker_) return 0;
            if (selected_ >= 0 && selected_ < (int)entries_.size()) captureEntryFromUi(selected_);
            std::wstring target, message;
            if (selected_ >= 0 && selected_ < (int)entries_.size()) { target = entries_[selected_].target; message = entries_[selected_].message; }
            if (!target.empty() && !message.empty()) worker_->cmdSendNow(target, message);
            return 0;
        }
        if (id == IDC_PASSBTN && code == BN_CLICKED) {
            if (!worker_) return 0;
            wchar_t pwd[256];
            GetWindowTextW(editPass_, pwd, 256);
            worker_->cmdPassword(pwd);
            SecureZeroMemory(pwd, sizeof(pwd));
            return 0;
        }
        if (id == IDC_ADD && code == BN_CLICKED) { onAddEntry(); return 0; }
        if (id == IDC_DEL && code == BN_CLICKED) { onDeleteEntry(); return 0; }
        if ((id == IDC_RADIO_FIXED || id == IDC_RADIO_RANDOM) && code == BN_CLICKED) { updateModeUi(); return 0; }
        if (id == IDC_ZONE && code == CBN_SELCHANGE) {
            if (!loading_ && selected_ >= 0 && selected_ < (int)entries_.size()) {
                captureEntryFromUi(selected_);
            }
            return 0;
        }
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR* hdr = (NMHDR*)lp;
        if (hdr && hdr->hwndFrom == list_ && hdr->code == LVN_ITEMCHANGED) {
            auto lv = (NMLISTVIEW*)lp;
            if ((lv->uChanged & LVIF_STATE) && (lv->uNewState & LVIS_SELECTED) && !(lv->uOldState & LVIS_SELECTED)) {
                PostMessageW(hwnd_, WM_APP_SELECT, 0, 0);
            }
        }
        return 0;
    }
    case WM_APP_SELECT:
        onListSelChange();
        return 0;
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
        if (manager_) manager_->stopAll();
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
    manager_ = std::make_unique<AccountManager>();
    manager_->setNotifyCallback([this] {
        if (hwnd_) PostMessageW(hwnd_, WM_APP_REFRESH, 0, 0);
    });
    manager_->startAll();
    accounts_ = manager_->accounts();
    accountId_ = accounts_.empty() ? std::string(kDefaultAccountId) : accounts_[0].id;
    worker_ = manager_->worker(accountId_);

    AppConfig cfg = worker_ ? worker_->configSnapshot() : AppConfig{};
    entries_ = cfg.entries;
    zones_ = available_zones();
    fillZoneCombo();
    fillAccountCombo();
    fillTemplateCombo();
    fillEntryList();
    if (!entries_.empty()) {
        selected_ = 0;
        ListView_SetItemState(list_, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        loadEntryToUi(0);
    } else {
        updateModeUi();
    }

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    createTray();
    timer_ = SetTimer(hwnd_, 1, 300, nullptr);
    refreshUi();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (manager_) manager_->stopAll();
    return 0;
}

} // namespace tgc
