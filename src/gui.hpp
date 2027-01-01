#pragma once
#include "config.hpp"
#include "profile.hpp"
#include "scheduler.hpp"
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

    void fillZoneCombo();
    void fillEntryList();
    void loadEntryToUi(int index);
    void captureEntryFromUi(int index);
    void updateModeUi();
    void onListSelChange();
    void onAddEntry();
    void onDeleteEntry();
    void fillAccountCombo();
    void fillTemplateCombo();
    void switchAccount(const std::string& id);
    void onAccountChanged();
    void onNewAccount();
    void onRenameAccount();
    void onDeleteAccount();
    void onTemplateCreate();
    void onTemplateApply();
    void onTemplateDelete();

    HINSTANCE inst_;
    HWND hwnd_ = nullptr;
    HICON icon_ = nullptr;
    HFONT font_ = nullptr;
    HFONT fontBold_ = nullptr;
    HFONT fontMono_ = nullptr;
    HWND list_ = nullptr;
    HWND addBtn_ = nullptr;
    HWND delBtn_ = nullptr;
    HWND target_ = nullptr;
    HWND message_ = nullptr;
    HWND time_ = nullptr;
    HWND end_ = nullptr;
    HWND endLabel_ = nullptr;
    HWND radioFixed_ = nullptr;
    HWND radioRandom_ = nullptr;
    HWND zoneCombo_ = nullptr;
    HWND accountCombo_ = nullptr;
    HWND newAccountBtn_ = nullptr;
    HWND renameAccountBtn_ = nullptr;
    HWND deleteAccountBtn_ = nullptr;
    HWND templateCombo_ = nullptr;
    HWND tplCreateBtn_ = nullptr;
    HWND tplApplyBtn_ = nullptr;
    HWND tplDeleteBtn_ = nullptr;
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
    std::unique_ptr<AccountManager> manager_;
    Worker* worker_ = nullptr;
    std::string accountId_;
    std::vector<AccountInfo> accounts_;
    std::vector<MessageTemplate> templates_;
    bool loadingAccounts_ = false;
    bool exiting_ = false;
    size_t lastLogCount_ = 0;
    std::wstring lastLogText_;
    bool passwordShown_ = false;
    std::vector<Entry> entries_;
    std::vector<ZoneOption> zones_;
    int selected_ = -1;
    bool loading_ = false;
};

} // namespace tgc
