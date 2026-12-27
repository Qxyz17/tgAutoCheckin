#pragma once
#include "config.hpp"
#include "worker.hpp"
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>

namespace tgc {

class App {
public:
    App(HINSTANCE inst);
    ~App();
    int run();

private:
    static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT handle(UINT msg, WPARAM wp, LPARAM lp);

    void createWindow();
    void createTray();
    void removeTray();
    void showTrayMenu();
    void showMain();
    void showQrWindow();
    void togglePasswordDialog();
    void refreshUi();
    void saveFromUi();
    void appendLog();
    void setDpiAware();

    HINSTANCE inst_;
    HWND hwnd_ = nullptr;
    HICON icon_ = nullptr;
    HFONT font_ = nullptr;
    HFONT fontBold_ = nullptr;
    HFONT fontMono_ = nullptr;
    HWND target_ = nullptr;
    HWND message_ = nullptr;
    HWND time_ = nullptr;
    HWND saveBtn_ = nullptr;
    HWND loginBtn_ = nullptr;
    HWND sendBtn_ = nullptr;
    HWND editPass_ = nullptr;
    HWND passBtn_ = nullptr;
    HWND statusLbl_ = nullptr;
    HWND accountLbl_ = nullptr;
    HWND nextLbl_ = nullptr;
    HWND hintLbl_ = nullptr;
    HWND passHint_ = nullptr;
    HWND logEdit_ = nullptr;
    HWND qrWnd_ = nullptr;
    NOTIFYICONDATAW nid_{};
    UINT taskbarMsg_ = 0;
    UINT_PTR timer_ = 0;
    std::unique_ptr<Worker> worker_;
    bool exiting_ = false;
    size_t lastLogCount_ = 0;
    std::wstring lastLogText_;
    bool passwordShown_ = false;
};

} // namespace tgc
