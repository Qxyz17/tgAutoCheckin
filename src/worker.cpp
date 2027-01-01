#include "worker.hpp"
#ifdef _WIN32
#include <windows.h>
#endif
#include "scheduler.hpp"
#include "util.hpp"
#include <cstdio>
#include <cwchar>
#include <ctime>

namespace tgc {

static const size_t kMaxLogLines = 300;

static std::wstring now_hms_local() {
    time_t t = time(nullptr);
    struct tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    wchar_t buf[16];
    std::swprintf(buf, 16, L"%02d:%02d:%02d", lt.tm_hour, lt.tm_min, lt.tm_sec);
    return buf;
}

Worker::Worker(void* notifyWnd, std::string accountId, bool offline)
    : hwnd_(notifyWnd), accountId_(std::move(accountId)), offline_(offline) {
    load_config(cfg_, accountId_);
    if (cfg_.entries.empty()) {
        Entry en;
        en.id = make_entry_id();
        en.zone = current_zone_key();
        cfg_.entries.push_back(en);
    }
    load_runtime(rt_, accountId_);
    if (rt_.logged_in) {
        snap_.loggedIn = true;
        snap_.account = rt_.self_username.empty() ? L"已登录" : (L"@" + rt_.self_username);
    }
    { std::lock_guard<std::recursive_mutex> lk(snapMtx_); updateNextSendLocked(); }
}

Worker::~Worker() { stop(); }

void Worker::start() {
    stop_.store(false);
    thread_ = std::thread([this] { run(); });
}

void Worker::stop() {
    if (stop_.exchange(true)) return;
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    if (client_) {
        try { client_->close(); } catch (...) {}
        client_.reset();
    }
    connected_ = false;
}

bool Worker::waitIdle(int timeoutMs) {
    std::unique_lock<std::mutex> lk(mtx_);
    return cv_.wait_for(lk, std::chrono::milliseconds(timeoutMs), [this] {
        return stop_.load() || (queue_.empty() && !busy_.load());
    });
}

void Worker::post(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lk(mtx_);
        queue_.push_back(std::move(fn));
    }
    cv_.notify_all();
}

UiSnapshot Worker::snapshot() {
    std::lock_guard<std::recursive_mutex> lk(snapMtx_);
    return snap_;
}

void Worker::notify() {
    if (notifyCb_) { notifyCb_(); return; }
#ifdef _WIN32
    if (hwnd_) PostMessageW((HWND)hwnd_, WM_APP + 1, 0, 0);
#endif
}

void Worker::setNotifyCallback(std::function<void()> cb) {
    notifyCb_ = std::move(cb);
}

void Worker::log(const std::wstring& line) {
    {
        std::lock_guard<std::recursive_mutex> lk(snapMtx_);
        snap_.log.push_back(now_hms_local() + L"  " + line);
        if (snap_.log.size() > kMaxLogLines) snap_.log.erase(snap_.log.begin());
    }
    notify();
}

static void clear_qr(UiSnapshot& s) {
    s.qrVisible = false;
    s.qrUrl.clear();
    s.qrExpires = 0;
}

void Worker::cmdSave(const AppConfig& cfg) {
    post([this, cfg] {
        std::lock_guard<std::recursive_mutex> lk(snapMtx_);
        const AppConfig oldCfg = cfg_;
        cfg_ = cfg;
        if (cfg_.entries.empty()) {
            Entry en;
            en.id = make_entry_id();
            en.zone = current_zone_key();
            cfg_.entries.push_back(en);
        }
        for (auto& en : cfg_.entries) {
            bool scheduleChanged = true;
            for (const auto& old : oldCfg.entries) {
                if (old.id == en.id) {
                    en.last_send_date = old.last_send_date;
                    scheduleChanged = old.random_time != en.random_time || old.start_time != en.start_time
                        || old.end_time != en.end_time || old.zone != en.zone;
                    if (!scheduleChanged && en.planned_utc == 0) en.planned_utc = old.planned_utc;
                    break;
                }
            }
            if (scheduleChanged || en.planned_utc == 0) {
                en.planned_utc = plan_entry_utc(en.zone, en.random_time, en.start_time, en.end_time, en.last_send_date, 0, now_unix_seconds());
            }
        }
        updateNextSendLocked();
        if (!save_config(cfg_, accountId_)) log(L"保存配置失败");
        log(L"配置已保存");
        notify();
    });
}

AppConfig Worker::configSnapshot() {
    std::lock_guard<std::recursive_mutex> lk(snapMtx_);
    return cfg_;
}

void Worker::cmdAppendLog(const std::wstring& line) { log(line); }

void Worker::cmdLogin() {
    if (offline_) { log(L"离线模式不连接 Telegram"); return; }
    post([this] {
        autoLoginTried_ = true;
        log(L"开始扫码登录");
        doConnectLogin();
    });
}

void Worker::cmdSendNow(const std::wstring& target, const std::wstring& message) {
    if (offline_) { log(L"离线模式不连接 Telegram"); return; }
    post([this, target, message] {
        log(L"立即发送到 " + target);
        std::string err;
        std::wstring res = sendToTarget(target, message, err);
        if (!err.empty()) log(L"发送失败：" + utf8_to_wide(err));
        else log(res);
        notify();
    });
}

void Worker::cmdPassword(const std::wstring& pwd) {
    if (offline_) { log(L"离线模式不连接 Telegram"); return; }
    post([this, pwd] {
        std::string err;
        if (finishPassword(pwd, err)) {
            { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.passwordNeeded = false; snap_.passwordHint.clear(); }
            log(L"两步验证通过");
        } else {
            log(L"两步验证失败：" + utf8_to_wide(err));
        }
        notify();
    });
}

void Worker::normalizeEntriesLocked() {
    int64_t now = now_unix_seconds();
    for (auto& en : cfg_.entries) {
        if (en.id.empty()) en.id = make_entry_id();
        en.planned_utc = plan_entry_utc(en.zone, en.random_time, en.start_time, en.end_time, en.last_send_date, en.planned_utc, now);
    }
}

bool Worker::ensureEntryPlannedLocked(Entry& en, int64_t now_utc) {
    if (en.planned_utc == 0) en.planned_utc = plan_entry_utc(en.zone, en.random_time, en.start_time, en.end_time, en.last_send_date, 0, now_utc);
    return en.planned_utc != 0;
}

void Worker::updateNextSendLocked() {
    int64_t now = now_unix_seconds();
    std::wstring next;
    int64_t best = 0;
    for (auto& en : cfg_.entries) {
        ensureEntryPlannedLocked(en, now);
        if (en.planned_utc != 0 && (best == 0 || en.planned_utc < best)) { best = en.planned_utc; next = en.target; }
    }
    if (best == 0) { snap_.nextSend.clear(); return; }
    LocalTime local{};
    if (!utc_to_zone(current_zone_key(), best, local)) { snap_.nextSend.clear(); return; }
    wchar_t buf[128];
    std::swprintf(buf, 128, L"%04d-%02d-%02d %02d:%02d%s", local_year(local), local_month(local), local_day(local), local_hour(local), local_minute(local),
        next.empty() ? L"" : (L"  " + next).c_str());
    snap_.nextSend = buf;
}

void Worker::run() {
    log(L"程序已启动");
    while (!stop_.load()) {
        std::function<void()> fn;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait_for(lk, std::chrono::milliseconds(500), [this] { return stop_.load() || !queue_.empty(); });
            if (stop_.load()) break;
            if (!queue_.empty()) { fn = std::move(queue_.front()); queue_.pop_front(); busy_.store(true); }
        }
        if (fn) {
            { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.busy = true; }
            try { fn(); }
            catch (const std::exception& e) { log(L"操作异常：" + utf8_to_wide(e.what())); }
            { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.busy = false; }
            busy_.store(false);
            { std::lock_guard<std::mutex> lk(mtx_); cv_.notify_all(); }
            notify();
        }
        try { tick(); }
        catch (const std::exception& e) { log(L"后台异常：" + utf8_to_wide(e.what())); }
    }
    if (client_) { try { client_->close(); } catch (...) {} }
}

bool Worker::ensureConnected() {
    if (!client_) client_ = std::make_unique<MtProto>();
    if (connected_) return true;
    if (!authLoaded_) {
        AuthState st;
        st.dc_id = 2;
        st.host = "149.154.167.51";
        st.port = 443;
        if ((!load_session(st, accountId_) || st.auth_key.size() != 256) && !pythonImportTried_ && accountId_ == kDefaultAccountId) {
            pythonImportTried_ = true;
            // 没有 C++ 会话时尝试复用旧版 Python TUI 的 Telethon 会话
            if (import_python_session(st)) {
                save_session(st, accountId_);
                log(L"已导入 Python 会话");
            }
        }
        client_->setAuth(st);
        authLoaded_ = true;
    }
    client_->connect();
    connected_ = true;
    log(L"连接成功，保存会话");
    bool saved = save_session(client_->auth(), accountId_);
    if (!saved) log(L"保存会话失败");
    return true;
}

void Worker::fetchSelf() {
    try {
        Bytes res = client_->invoke(makeGetSelf());
        SelfUser me;
        if (parseUsersFirst(res, me)) {
            rt_.logged_in = true;
            rt_.self_username = utf8_to_wide(me.username);
            rt_.self_name = utf8_to_wide(me.first_name);
            save_runtime(rt_, accountId_);
            std::lock_guard<std::recursive_mutex> lk(snapMtx_);
            snap_.loggedIn = true;
            snap_.account = me.username.empty() ? utf8_to_wide(me.first_name) : (L"@" + utf8_to_wide(me.username));
            snap_.status = L"已登录";
            clear_qr(snap_);
            snap_.passwordNeeded = false;
        }
    } catch (const std::exception& e) {
        log(L"获取账号信息失败：" + utf8_to_wide(e.what()));
    }
}

void Worker::doConnectLogin() {
    try {
        autoReconnect_ = true;
        if (!rt_.logged_in) {
            if (client_) { client_->close(); client_.reset(); }
            connected_ = false;
            authLoaded_ = false;
            clear_session(accountId_);
        }
        if (!ensureConnected()) { log(L"无法连接 Telegram"); return; }
        { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.status = L"已连接"; clear_qr(snap_); snap_.passwordNeeded = false; }
        notify();
        Bytes res;
        try {
            res = client_->invoke(makeExportLoginToken());
        } catch (const RpcError& e) {
            if (e.text == "AUTH_KEY_UNREGISTERED" || e.text == "AUTH_KEY_INVALID") {
                client_->invalidateAuth();
                client_->close();
                connected_ = false;
                if (!ensureConnected()) { log(L"重新握手失败"); return; }
                res = client_->invoke(makeExportLoginToken());
            } else if (e.text == "SESSION_PASSWORD_NEEDED") {
                // 走到这里通常意味着已扫码，进入两步验证
                snap_.passwordNeeded = true;
                snap_.qrVisible = false;
                try {
                    Bytes pr = client_->invoke(makeGetPassword());
                    PasswordInfo info;
                    if (parseAccountPassword(pr, info)) { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.passwordHint = utf8_to_wide(info.hint); }
                } catch (...) {}
                log(L"需要两步验证密码");
                notify();
                return;
            } else throw;
        }
        for (int tries = 0; tries < 4 && !stop_.load(); tries++) {
            int64_t exp = 0; Bytes tok;
            if (parseLoginToken(res, exp, tok)) {
                std::lock_guard<std::recursive_mutex> lk(snapMtx_);
                snap_.qrVisible = true;
                snap_.qrUrl = L"tg://login?token=" + utf8_to_wide(base64url_nopad(tok));
                snap_.qrExpires = exp;
                snap_.status = L"等待扫码";
                pendingToken_ = tok;
                lastQrTick_ = monotonic_ms();
                log(L"二维码已生成");
                break;
            }
            int dc = 0; Bytes mtok;
            if (parseLoginTokenMigrate(res, dc, mtok)) {
                SelfUser me;
                if (importOnDc(dc, mtok, me)) {
                    if (!save_session(client_->auth(), accountId_)) log(L"保存会话失败");
                    else log(L"会话已保存");
                    rt_.logged_in = true;
                    rt_.self_username = utf8_to_wide(me.username);
                    rt_.self_name = utf8_to_wide(me.first_name);
                    save_runtime(rt_, accountId_);
                    std::lock_guard<std::recursive_mutex> lk(snapMtx_);
                    clear_qr(snap_);
                    snap_.loggedIn = true;
                    snap_.account = me.username.empty() ? utf8_to_wide(me.first_name) : (L"@" + utf8_to_wide(me.username));
                    snap_.status = L"已登录";
                    log(L"登录成功");
                    break;
                }
                res = client_->invoke(makeExportLoginToken());
                continue;
            }
            throw TransportError("unexpected exportLoginToken response");
        }
        notify();
    } catch (const RpcError& e) {
        log(L"登录错误：" + utf8_to_wide(e.text));
    } catch (const std::exception& e) {
        log(L"登录异常：" + utf8_to_wide(e.what()));
        connected_ = false;
    }
}

bool Worker::importOnDc(int dc, const Bytes& token0, SelfUser& me) {
    Bytes token = token0;
    client_->switchDc(dc);
    connected_ = false;
    for (int hop = 0; hop < 3; hop++) {
        if (!ensureConnected()) return false;
        Bytes res;
        try {
            res = client_->invoke(makeImportLoginToken(token));
        } catch (const RpcError& e) {
            if (e.text == "AUTH_KEY_UNREGISTERED" || e.text == "AUTH_KEY_INVALID") {
                client_->invalidateAuth();
                client_->close();
                connected_ = false;
                continue;
            }
            if (e.text == "SESSION_PASSWORD_NEEDED") throw;
            log(L"导入令牌错误：" + utf8_to_wide(e.text));
            return false;
        }
        if (parseLoginTokenSuccessAny(res, me)) return true;
        int nextDc = 0; Bytes nextTok;
        if (parseLoginTokenMigrate(res, nextDc, nextTok)) {
            client_->switchDc(nextDc);
            connected_ = false;
            token = nextTok;
            continue;
        }
        return false;
    }
    return false;
}

std::wstring Worker::sendToTarget(const std::wstring& target, const std::wstring& message, std::string& err) {
    try {
        if (!ensureConnected()) { err = "not connected"; return L""; }
        std::string user = make_username_from(wide_to_utf8(target));
        if (user.empty()) { err = "目标用户名为空"; return L""; }
        int64_t randomId = 0;
        random_bytes((uint8_t*)&randomId, 8);
        Bytes rr = client_->invoke(makeResolveUsername(user));
        Peer peer;
        if (!parseResolvedPeer(rr, peer)) { err = "未找到目标用户"; return L""; }
        Bytes req = makeSendMessage(peer.id, peer.access_hash, peer.kind, wide_to_utf8(message), randomId);
        Bytes res = client_->invoke(req);
        int32_t pts = 0;
        if (!parseRpcUpdates(res, pts)) {
            if (res.size() < 4) { err = "响应异常"; return L""; }
            uint32_t c = rd32(res.data());
            if (c != 0x9015e101u && c != 0x74ae4240u && c != 0x15051f54u && c != 0x78d4dec1u) {
                err = "发送响应异常";
                return L"";
            }
        }
        return L"已发送到 " + (peer.username.empty() ? utf8_to_wide(peer.title) : (L"@" + utf8_to_wide(peer.username)));
    } catch (const RpcError& e) {
        err = std::to_string(e.code) + " " + e.text;
        return L"";
    } catch (const std::exception& e) {
        connected_ = false;
        if (client_) { try { client_->close(); } catch (...) {} }
        err = e.what();
        return L"";
    }
}

bool Worker::finishPassword(const std::wstring& pwd, std::string& err) {
    try {
        if (!client_ || !connected_) { err = "未连接"; return false; }
        Bytes pres = client_->invoke(makeGetPassword());
        PasswordInfo info;
        if (!parseAccountPassword(pres, info) || !info.hasPassword) { err = "账号未设置密码"; return false; }
        Bytes req = makeCheckPassword(info, wide_to_utf8(pwd));
        Bytes res = client_->invoke(req);
        SelfUser me;
        if (parseAuthorization(res, me)) {
            rt_.logged_in = true;
            rt_.self_username = utf8_to_wide(me.username);
            rt_.self_name = utf8_to_wide(me.first_name);
            save_runtime(rt_, accountId_);
            std::lock_guard<std::recursive_mutex> lk(snapMtx_);
            snap_.loggedIn = true;
            snap_.account = me.username.empty() ? utf8_to_wide(me.first_name) : (L"@" + utf8_to_wide(me.username));
            snap_.status = L"已登录";
            clear_qr(snap_);
            snap_.passwordNeeded = false;
            return true;
        }
        err = "密码校验响应异常";
        return false;
    } catch (const RpcError& e) {
        err = e.text;
        return false;
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }
}

void Worker::tick() {
    if (stop_.load() || offline_) return;
    uint64_t nowTick = monotonic_ms();
    // 启动后自动连接并检查会话
    if (!autoLoginTried_) {
        autoLoginTried_ = true;
        try {
            if (ensureConnected()) {
                { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.status = L"已连接"; }
                notify();
                bool authorized = false;
                bool authRejected = false;
                try {
                    Bytes st = client_->invoke(makeGetState());
                    authorized = isAuthorizedResult(st);
                } catch (const RpcError& e) {
                    authRejected = (e.text == "AUTH_KEY_UNREGISTERED" || e.text == "AUTH_KEY_INVALID");
                    authorized = false;
                } catch (const std::exception&) {
                    // 网络异常不代表会话失效，保留本地会话等下次重试
                    authorized = false;
                }
                if (authorized) {
                    autoReconnect_ = true;
                    fetchSelf();
                    log(L"会话有效");
                } else if (authRejected) {
                    client_->invalidateAuth();
                    client_->close();
                    connected_ = false;
                    clear_session(accountId_);
                    rt_.logged_in = false;
                    rt_.self_username.clear();
                    rt_.self_name.clear();
                    save_runtime(rt_, accountId_);
                    { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.loggedIn = false; snap_.account = L"未登录"; snap_.status = L"未登录"; }
                    log(L"未登录");
                } else {
                    autoReconnect_ = true;
                    client_->close();
                    connected_ = false;
                    lastFailTick_ = nowTick;
                    log(L"连接失败，保留本地会话");
                }
            } else {
                log(L"未连接");
            }
        } catch (const std::exception& e) {
            log(L"连接失败：" + utf8_to_wide(e.what()));
            connected_ = false;
            lastFailTick_ = nowTick;
        }
        return;
    }
    // 断线重连
    if (!connected_) {
        if (!autoReconnect_ || nowTick - lastFailTick_ < 15000) return;
        lastFailTick_ = nowTick;
        try {
            if (ensureConnected()) {
                { std::lock_guard<std::recursive_mutex> lk(snapMtx_); snap_.status = snap_.loggedIn ? L"已登录" : L"已连接"; }
                notify();
            }
        } catch (...) {
            connected_ = false;
            return;
        }
    }
    // 心跳，同时探测连接是否已失效
    if (nowTick - lastPingTick_ > 60000) {
        lastPingTick_ = nowTick;
        try {
            client_->invoke(makePingDelay(0, 300));
        } catch (const RpcError&) {
            // 服务端错误不影响连接
        } catch (const std::exception&) {
            connected_ = false;
            client_->close();
            return;
        }
    }
    // 二维码轮询
    UiSnapshot s = snapshot();
    if (s.qrVisible) {
        if (nowTick - lastQrTick_ < 2000) return;
        lastQrTick_ = nowTick;
        try {
            Bytes res = client_->invoke(makeExportLoginToken());
            SelfUser me;
            if (parseLoginTokenSuccessAny(res, me)) {
                if (!save_session(client_->auth(), accountId_)) log(L"保存会话失败");
                else log(L"会话已保存");
                rt_.logged_in = true;
                rt_.self_username = utf8_to_wide(me.username);
                rt_.self_name = utf8_to_wide(me.first_name);
                save_runtime(rt_, accountId_);
                std::lock_guard<std::recursive_mutex> lk(snapMtx_);
                clear_qr(snap_);
                snap_.loggedIn = true;
                snap_.account = me.username.empty() ? utf8_to_wide(me.first_name) : (L"@" + utf8_to_wide(me.username));
                snap_.status = L"已登录";
                autoReconnect_ = true;
                log(L"登录成功");
                pendingToken_.clear();
            } else {
                int64_t exp = 0; Bytes tok;
                if (parseLoginToken(res, exp, tok)) {
                    std::lock_guard<std::recursive_mutex> lk(snapMtx_);
                    if (tok != pendingToken_) {
                        pendingToken_ = tok;
                        snap_.qrUrl = L"tg://login?token=" + utf8_to_wide(base64url_nopad(tok));
                        snap_.qrExpires = exp;
                    } else {
                        snap_.qrExpires = exp;
                    }
                } else {
                    int dc = 0; Bytes mtok;
                    if (parseLoginTokenMigrate(res, dc, mtok)) {
                        log(L"登录迁移到 DC" + std::to_wstring(dc));
                        bool imported = false;
                        try {
                            imported = importOnDc(dc, mtok, me);
                        } catch (const RpcError& ie) {
                            if (ie.text == "SESSION_PASSWORD_NEEDED") {
                                std::wstring hint;
                                try {
                                    Bytes pr = client_->invoke(makeGetPassword());
                                    PasswordInfo info;
                                    if (parseAccountPassword(pr, info)) hint = utf8_to_wide(info.hint);
                                } catch (...) {}
                                std::lock_guard<std::recursive_mutex> lk(snapMtx_);
                                snap_.qrVisible = false;
                                snap_.passwordNeeded = true;
                                snap_.passwordHint = hint;
                                snap_.status = L"需要两步验证";
                                pendingToken_.clear();
                                log(L"需要两步验证密码");
                                notify();
                                return;
                            }
                            throw;
                        }
                        if (imported) {
                            if (!save_session(client_->auth(), accountId_)) log(L"保存会话失败");
                            else log(L"会话已保存");
                            rt_.logged_in = true;
                            rt_.self_username = utf8_to_wide(me.username);
                            rt_.self_name = utf8_to_wide(me.first_name);
                            save_runtime(rt_, accountId_);
                            std::lock_guard<std::recursive_mutex> lk(snapMtx_);
                            clear_qr(snap_);
                            snap_.loggedIn = true;
                            snap_.account = me.username.empty() ? utf8_to_wide(me.first_name) : (L"@" + utf8_to_wide(me.username));
                            snap_.status = L"已登录";
                            autoReconnect_ = true;
                            log(L"登录成功");
                            pendingToken_.clear();
                        }
                    }
                }
            }
        } catch (const RpcError& e) {
            if (e.text == "SESSION_PASSWORD_NEEDED") {
                std::wstring hint;
                try {
                    Bytes pr = client_->invoke(makeGetPassword());
                    PasswordInfo info;
                    if (parseAccountPassword(pr, info)) hint = utf8_to_wide(info.hint);
                } catch (...) {}
                std::lock_guard<std::recursive_mutex> lk(snapMtx_);
                snap_.qrVisible = false;
                snap_.passwordNeeded = true;
                snap_.passwordHint = hint;
                snap_.status = L"需要两步验证";
                pendingToken_.clear();
                log(L"需要两步验证密码");
            } else if (e.text == "AUTH_KEY_UNREGISTERED" || e.text == "AUTH_KEY_INVALID") {
                client_->invalidateAuth();
                client_->close();
                connected_ = false;
                pendingToken_.clear();
                { std::lock_guard<std::recursive_mutex> lk(snapMtx_); clear_qr(snap_); snap_.status = L"未登录"; }
            } else {
                log(L"登录轮询错误：" + utf8_to_wide(e.text));
            }
        } catch (const std::exception& e) {
            log(L"登录轮询异常：" + utf8_to_wide(e.what()));
            connected_ = false;
        }
        notify();
        return;
    }
    // 定时发送
    if (rt_.logged_in) {
        int64_t nowUtc = (int64_t)time(nullptr);
        bool dirty = false;
        std::vector<Entry> entries;
        { std::lock_guard<std::recursive_mutex> lk(snapMtx_); entries = cfg_.entries; }
        for (auto& en : entries) {
            if (!ensureEntryPlannedLocked(en, nowUtc)) continue;
            if (nowUtc < en.planned_utc) continue;
            if (en.last_send_date == today_for_zone(en.zone)) { en.planned_utc = 0; ensureEntryPlannedLocked(en, nowUtc); continue; }
            if (!should_fire_entry(en, nowUtc)) {
                // 随机窗口已过仍未发送，顺延到下一个可安排时段
                en.planned_utc = 0;
                ensureEntryPlannedLocked(en, nowUtc);
                continue;
            }
            uint64_t cooldown = 30000ULL;
            auto fi = failCount_.find(en.id);
            int fails = fi == failCount_.end() ? 0 : fi->second;
            if (fails > 0) {
                cooldown = 30000ULL << (fails > 4 ? 4 : fails);
                if (cooldown > 300000ULL) cooldown = 300000ULL;
            }
            auto ti = nextAttemptTick_.find(en.id);
            if (ti != nextAttemptTick_.end() && nowTick < ti->second) continue;
            nextAttemptTick_[en.id] = nowTick + cooldown;
            log(L"到达定时发送时间：" + en.target);
            std::string err;
            std::wstring res = sendToTarget(en.target, en.message, err);
            if (!err.empty()) {
                if (fails < 8) failCount_[en.id] = fails + 1;
                std::wstring msg = L"定时发送失败：" + utf8_to_wide(err);
                auto li = lastFailMessage_.find(en.id);
                if (li == lastFailMessage_.end() || li->second != msg) { lastFailMessage_[en.id] = msg; log(msg); }
            } else {
                failCount_[en.id] = 0;
                lastFailMessage_.erase(en.id);
                en.last_send_date = today_for_zone(en.zone);
                en.planned_utc = 0;
                ensureEntryPlannedLocked(en, nowUtc);
                dirty = true;
                log(L"定时发送：" + res);
            }
            notify();
        }
        {
            std::lock_guard<std::recursive_mutex> lk(snapMtx_);
            for (const auto& en : entries) {
                for (auto& orig : cfg_.entries) {
                    if (orig.id != en.id) continue;
                    orig.last_send_date = en.last_send_date;
                    orig.planned_utc = en.planned_utc;
                    break;
                }
            }
            updateNextSendLocked();
            if (dirty && !save_config(cfg_, accountId_)) log(L"保存配置失败");
        }
        if (dirty) notify();
    }
    return;
}

} // namespace tgc
