#pragma once
#include "config.hpp"
#include "mtproto.hpp"
#include "telegram.hpp"
#include <atomic>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace tgc {

struct UiSnapshot {
    std::wstring status = L"未连接";
    std::wstring account = L"未登录";
    bool loggedIn = false;
    bool busy = false;
    bool qrVisible = false;
    std::wstring qrUrl;
    int64_t qrExpires = 0;
    bool passwordNeeded = false;
    std::wstring passwordHint;
    std::wstring nextSend;
    std::vector<std::wstring> log;
};

class Worker {
public:
    explicit Worker(void* notifyWnd = nullptr, std::string accountId = kDefaultAccountId, bool offline = false);
    ~Worker();
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void start();
    void stop();
    bool waitIdle(int timeoutMs);
    const std::string& accountId() const { return accountId_; }

    void cmdSave(const AppConfig& cfg);
    void cmdLogin();
    void cmdSendNow(const std::wstring& target, const std::wstring& message);
    void cmdPassword(const std::wstring& pwd);
    void cmdAppendLog(const std::wstring& line);

    void setNotifyCallback(std::function<void()> cb);

    UiSnapshot snapshot();
    AppConfig configSnapshot();

private:
    void post(std::function<void()> fn);
    void run();
    void tick();
    void doConnectLogin();
    void log(const std::wstring& line);
    void notify();
    bool ensureConnected();
    bool importOnDc(int dc, const Bytes& token, SelfUser& me);
    bool finishPassword(const std::wstring& pwd, std::string& err);
    void fetchSelf();
    std::wstring sendToTarget(const std::wstring& target, const std::wstring& message, std::string& err);
    void normalizeEntriesLocked();
    bool ensureEntryPlannedLocked(Entry& en, int64_t now_utc);
    void updateNextSendLocked();

    void* hwnd_ = nullptr;
    std::string accountId_;
    bool offline_ = false;
    std::function<void()> notifyCb_;
    std::thread thread_;
    std::mutex mtx_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> queue_;
    std::atomic<bool> stop_{ false };
    std::atomic<bool> busy_{ false };
    std::recursive_mutex snapMtx_;
    UiSnapshot snap_;
    AppConfig cfg_;
    AppRuntime rt_;
    std::unique_ptr<MtProto> client_;
    bool connected_ = false;
    bool autoLoginTried_ = false;
    bool autoLoginOk_ = false;
    int loginAttempts_ = 0;
    uint64_t lastFailTick_ = 0;
    uint64_t lastQrTick_ = 0;
    uint64_t lastPingTick_ = 0;
    Bytes pendingToken_;
    int migrateCount_ = 0;
    bool autoReconnect_ = false;
    bool authLoaded_ = false;
    bool pythonImportTried_ = false;
    uint64_t lastScheduleAttemptTick_ = 0;
    std::map<std::string, int> failCount_;
    std::map<std::string, uint64_t> nextAttemptTick_;
    std::map<std::string, std::wstring> lastFailMessage_;
};

} // namespace tgc
