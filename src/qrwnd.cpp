#include "qrwnd.hpp"
#include "util.hpp"
#include "qrcodegen.hpp"
#include <cstdio>
#include <chrono>
#include <memory>

using tgc::wide_to_utf8;

namespace {

struct QrState {
    std::wstring url;
    int64_t expiresAt = 0;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    int countdown = 0;
    bool expired = false;
};

static const wchar_t* kQrClass = L"tgAutoCheckinQrWnd";
static const UINT_PTR kTickId = 77;

static HFONT makeQrFont(int px, int weight, const wchar_t* face) {
    return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static LRESULT CALLBACK qrProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    QrState* st = (QrState*)GetWindowLongPtrW(h, GWLP_USERDATA);
    switch (msg) {
    case WM_NCCREATE: {
        auto cs = (CREATESTRUCTW*)lp;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
        return TRUE;
    }
    case WM_CREATE: {
        st = (QrState*)((CREATESTRUCTW*)lp)->lpCreateParams;
        st->font = makeQrFont(15, FW_NORMAL, L"Microsoft YaHei UI");
        st->fontBold = makeQrFont(18, FW_SEMIBOLD, L"Microsoft YaHei UI");
        SetTimer(h, kTickId, 250, nullptr);
        return 0;
    }
    case WM_TIMER:
        if (st && wp == kTickId) {
            auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            int64_t left = st->expiresAt - now;
            int sec = left > 0 ? (int)left : 0;
            bool exp = sec <= 0;
            if (sec != st->countdown || exp != st->expired) { st->countdown = sec; st->expired = exp; InvalidateRect(h, nullptr, FALSE); }
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        HBRUSH bg = CreateSolidBrush(RGB(247, 248, 250));
        FillRect(dc, &rc, bg);
        DeleteObject(bg);
        if (!st) { EndPaint(h, &ps); return 0; }
        int w = rc.right - rc.left, ht = rc.bottom - rc.top;
        SetBkMode(dc, TRANSPARENT);
        HGDIOBJ oldFont = SelectObject(dc, st->fontBold);
        SetTextColor(dc, RGB(28, 33, 40));
        RECT tr = { 0, 18, w, 46 };
        DrawTextW(dc, L"扫码登录 Telegram", -1, &tr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(dc, st->font);
        SetTextColor(dc, RGB(96, 104, 115));
        RECT sr = { 16, 50, w - 16, 72 };
        DrawTextW(dc, L"用已登录的 Telegram 客户端扫描二维码", -1, &sr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        int avail = std::min(w - 48, ht - 150);
        if (avail < 80) avail = 80;
        std::string url = wide_to_utf8(st->url);
        bool ok = false;
        try {
            qrcodegen::QrCode q = qrcodegen::QrCode::encodeText(url.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
            int n = q.getSize();
            int quiet = 2;
            int cell = avail / (n + quiet * 2);
            if (cell < 1) cell = 1;
            int px = cell * (n + quiet * 2);
            int ox = (w - px) / 2;
            int oy = 82 + (avail - px) / 2;
            HBRUSH white = CreateSolidBrush(RGB(255, 255, 255));
            RECT box = { ox - 6, oy - 6, ox + px + 6, oy + px + 6 };
            FillRect(dc, &box, white);
            DeleteObject(white);
            if (st->expired) {
                SetTextColor(dc, RGB(120, 126, 136));
                RECT er = { ox, oy + px / 2 - 12, ox + px, oy + px / 2 + 12 };
                DrawTextW(dc, L"二维码已过期，等待刷新", -1, &er, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            } else {
                HBRUSH black = CreateSolidBrush(RGB(15, 17, 22));
                for (int y = 0; y < n; y++) {
                    for (int x = 0; x < n; x++) {
                        if (q.getModule(x, y)) {
                            RECT r = { ox + (x + quiet) * cell, oy + (y + quiet) * cell, ox + (x + quiet + 1) * cell, oy + (y + quiet + 1) * cell };
                            FillRect(dc, &r, black);
                        }
                    }
                }
                DeleteObject(black);
            }
            ok = true;
        } catch (...) { ok = false; }
        if (!ok) {
            RECT er = { 20, 90, w - 20, 130 };
            DrawTextW(dc, L"二维码生成失败", -1, &er, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        wchar_t buf[128];
        swprintf_s(buf, L"%s", st->url.c_str());
        SelectObject(dc, st->font);
        SetTextColor(dc, RGB(60, 68, 80));
        RECT lr = { 14, ht - 54, w - 14, ht - 30 };
        DrawTextW(dc, buf, -1, &lr, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        wchar_t cb[64];
        if (st->expired) swprintf_s(cb, L"会话已过期");
        else swprintf_s(cb, L"%d 秒后过期，过期自动刷新", st->countdown);
        SetTextColor(dc, st->expired ? RGB(196, 48, 43) : RGB(96, 104, 115));
        RECT cr = { 14, ht - 28, w - 14, ht - 6 };
        DrawTextW(dc, cb, -1, &cr, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (st) {
            if (st->font) DeleteObject(st->font);
            if (st->fontBold) DeleteObject(st->fontBold);
            delete st;
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

} // namespace

HWND createQrWindow(HINSTANCE inst, HWND parent, const std::wstring& url, int64_t expiresAt) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = qrProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kQrClass;
    RegisterClassExW(&wc);
    auto* st = new QrState();
    st->url = url;
    st->expiresAt = expiresAt;
    RECT rc = { 0, 0, 380, 470 };
    DWORD style = WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX & ~WS_MINIMIZEBOX;
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    HWND h = CreateWindowExW(WS_EX_TOPMOST, kQrClass, L"扫码登录", style, CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top, parent, nullptr, inst, st);
    if (!h) delete st;
    return h;
}

void updateQrWindow(HWND wnd, const std::wstring& url, int64_t expiresAt) {
    auto* st = (QrState*)GetWindowLongPtrW(wnd, GWLP_USERDATA);
    if (!st) return;
    if (st->url != url || st->expiresAt != expiresAt) {
        st->url = url;
        st->expiresAt = expiresAt;
        st->countdown = 0;
        st->expired = false;
        InvalidateRect(wnd, nullptr, FALSE);
    }
}
