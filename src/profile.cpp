#include "profile.hpp"
#include "scheduler.hpp"
#include "util.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <filesystem>

namespace tgc {

static std::wstring normalize_zone_key(const std::wstring& z) {
    for (const auto& o : available_zones()) {
        if (wide_iequals(o.key, z)) return o.key;
    }
    return L"Asia/Shanghai";
}

static std::wstring trim_ws(const std::wstring& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == L' ' || s[b] == L'\t' || s[b] == L'\r' || s[b] == L'\n')) b++;
    while (e > b && (s[e - 1] == L' ' || s[e - 1] == L'\t' || s[e - 1] == L'\r' || s[e - 1] == L'\n')) e--;
    return s.substr(b, e - b);
}

Entry entry_from_template(const MessageTemplate& t) {
    Entry en;
    en.id = make_entry_id();
    en.template_id = t.id;
    en.target = t.target;
    en.message = t.message;
    en.random_time = t.random_time;
    en.start_time = t.start_time;
    en.end_time = t.random_time ? t.end_time : t.start_time;
    en.zone = t.zone;
    return en;
}

MessageTemplate template_from_entry(const std::wstring& name, const Entry& en) {
    MessageTemplate t;
    t.id = make_entry_id();
    t.name = name.empty() ? (en.target + L" " + en.message) : name;
    t.target = en.target;
    t.message = en.message;
    t.random_time = en.random_time;
    t.start_time = en.start_time;
    t.end_time = en.random_time ? en.end_time : en.start_time;
    t.zone = en.zone;
    return t;
}

AccountManager::AccountManager(bool offline) : offline_(offline) {
    std::lock_guard<std::mutex> lk(mtx_);
    loadRegistryLocked();
}

AccountManager::~AccountManager() {
    stopAll();
}

void AccountManager::loadRegistryLocked() {
    accounts_.clear();
    templates_.clear();
    workers_.clear();

    std::string raw = read_text_file(accounts_path());
    if (!raw.empty()) {
        try {
            auto j = nlohmann::json::parse(raw);
            if (j.contains("accounts") && j["accounts"].is_array()) {
                for (const auto& a : j["accounts"]) {
                    if (!a.is_object()) continue;
                    AccountInfo info;
                    info.id = a.value("id", std::string());
                    if (!account_id_valid(info.id)) continue;
                    if (std::any_of(accounts_.begin(), accounts_.end(), [&](const AccountInfo& x) { return x.id == info.id; })) continue;
                    if (a.contains("label") && a["label"].is_string()) info.label = trim_ws(utf8_to_wide(a["label"].get<std::string>()));
                    if (info.label.empty()) info.label = (info.id == kDefaultAccountId) ? L"主账号" : L"账号";
                    accounts_.push_back(info);
                }
            }
            if (j.contains("templates") && j["templates"].is_array()) {
                for (const auto& e : j["templates"]) {
                    if (!e.is_object()) continue;
                    MessageTemplate t;
                    t.id = e.value("id", std::string());
                    if (!account_id_valid(t.id)) t.id = make_entry_id();
                    if (std::any_of(templates_.begin(), templates_.end(), [&](const MessageTemplate& x) { return x.id == t.id; })) continue;
                    if (e.contains("name") && e["name"].is_string()) t.name = utf8_to_wide(e["name"].get<std::string>());
                    if (e.contains("target") && e["target"].is_string()) t.target = utf8_to_wide(e["target"].get<std::string>());
                    if (e.contains("message") && e["message"].is_string()) t.message = utf8_to_wide(e["message"].get<std::string>());
                    if (e.contains("random_time") && e["random_time"].is_boolean()) t.random_time = e["random_time"].get<bool>();
                    if (e.contains("start_time") && e["start_time"].is_string()) t.start_time = utf8_to_wide(e["start_time"].get<std::string>());
                    if (e.contains("end_time") && e["end_time"].is_string()) t.end_time = utf8_to_wide(e["end_time"].get<std::string>());
                    if (e.contains("zone") && e["zone"].is_string()) t.zone = utf8_to_wide(e["zone"].get<std::string>());
                    if (t.name.empty()) t.name = L"模板";
                    if (t.zone.empty()) t.zone = L"Asia/Shanghai";
                    t.zone = normalize_zone_key(t.zone);
                    if (!t.random_time) t.end_time = t.start_time;
                    templates_.push_back(t);
                }
            }
        } catch (...) {
            accounts_.clear();
            templates_.clear();
        }
    }

    auto def = std::find_if(accounts_.begin(), accounts_.end(), [](const AccountInfo& a) { return a.id == kDefaultAccountId; });
    if (def == accounts_.end()) {
        accounts_.insert(accounts_.begin(), AccountInfo{ kDefaultAccountId, L"主账号" });
    }
    for (const auto& info : accounts_) ensureWorkerLocked(info);
}

bool AccountManager::saveRegistryLocked() const {
    try {
        nlohmann::json j;
        j["accounts"] = nlohmann::json::array();
        for (const auto& a : accounts_) {
            j["accounts"].push_back({ {"id", a.id}, {"label", wide_to_utf8(a.label)} });
        }
        j["templates"] = nlohmann::json::array();
        for (const auto& t : templates_) {
            j["templates"].push_back({
                {"id", t.id},
                {"name", wide_to_utf8(t.name)},
                {"target", wide_to_utf8(t.target)},
                {"message", wide_to_utf8(t.message)},
                {"random_time", t.random_time},
                {"start_time", wide_to_utf8(t.start_time)},
                {"end_time", wide_to_utf8(t.end_time)},
                {"zone", wide_to_utf8(t.zone)},
            });
        }
        return write_text_file(accounts_path(), j.dump(2));
    } catch (...) {
        return false;
    }
}

void AccountManager::ensureWorkerLocked(const AccountInfo& info) {
    if (workers_.count(info.id)) return;
    auto w = std::make_unique<Worker>(nullptr, info.id, offline_);
    if (notifyCb_) w->setNotifyCallback(notifyCb_);
    workers_[info.id] = std::move(w);
    if (started_) workers_[info.id]->start();
}

void AccountManager::setNotifyCallback(std::function<void()> cb) {
    std::lock_guard<std::mutex> lk(mtx_);
    notifyCb_ = std::move(cb);
    for (auto& kv : workers_) kv.second->setNotifyCallback(notifyCb_);
}

void AccountManager::startAll() {
    std::lock_guard<std::mutex> lk(mtx_);
    if (started_) return;
    started_ = true;
    for (auto& kv : workers_) kv.second->start();
}

void AccountManager::stopAll() {
    std::lock_guard<std::mutex> lk(mtx_);
    started_ = false;
    for (auto& kv : workers_) kv.second->stop();
}

std::vector<AccountInfo> AccountManager::accounts() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return accounts_;
}

std::vector<MessageTemplate> AccountManager::templates() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return templates_;
}

Worker* AccountManager::worker(const std::string& id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = workers_.find(id);
    return it == workers_.end() ? nullptr : it->second.get();
}

UiSnapshot AccountManager::snapshot(const std::string& id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = workers_.find(id);
    if (it == workers_.end()) return UiSnapshot{};
    return it->second->snapshot();
}

AppConfig AccountManager::configSnapshot(const std::string& id) const {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = workers_.find(id);
    if (it == workers_.end()) return AppConfig{};
    return it->second->configSnapshot();
}

bool AccountManager::createAccount(const std::wstring& label, std::string& id_out) {
    std::lock_guard<std::mutex> lk(mtx_);
    std::string id = make_entry_id();
    while (workers_.count(id) || id == kDefaultAccountId) id = make_entry_id();
    std::wstring name = trim_ws(label);
    if (name.empty()) name = L"账号 " + std::to_wstring(accounts_.size() + 1);

    AppConfig cfg;
    Entry en;
    en.id = make_entry_id();
    en.zone = current_zone_key();
    cfg.entries.push_back(en);
    if (!save_config(cfg, id)) return false;

    accounts_.push_back(AccountInfo{ id, name });
    if (!saveRegistryLocked()) {
        accounts_.pop_back();
        return false;
    }
    ensureWorkerLocked(accounts_.back());
    id_out = id;
    return true;
}

bool AccountManager::renameAccount(const std::string& id, const std::wstring& label) {
    std::lock_guard<std::mutex> lk(mtx_);
    std::wstring name = trim_ws(label);
    if (name.empty()) return false;
    for (auto& a : accounts_) {
        if (a.id != id) continue;
        a.label = name;
        return saveRegistryLocked();
    }
    return false;
}

bool AccountManager::deleteAccount(const std::string& id) {
    if (id == kDefaultAccountId) return false;
    std::unique_ptr<Worker> removed;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        auto it = std::find_if(accounts_.begin(), accounts_.end(), [&](const AccountInfo& a) { return a.id == id; });
        if (it == accounts_.end()) return false;
        size_t idx = (size_t)(it - accounts_.begin());
        AccountInfo info = *it;
        auto wit = workers_.find(id);
        if (wit != workers_.end()) {
            removed = std::move(wit->second);
            workers_.erase(wit);
        }
        accounts_.erase(it);
        if (!saveRegistryLocked()) {
            accounts_.insert(accounts_.begin() + (long)idx, info);
            if (removed) workers_[id] = std::move(removed);
            return false;
        }
    }
    if (removed) removed->stop();
    std::error_code ec;
    std::wstring oldDir = account_dir(id);
    std::wstring backup = oldDir + L".removed-" + std::to_wstring(monotonic_ms());
#ifdef _WIN32
    std::filesystem::rename(std::filesystem::path(oldDir), std::filesystem::path(backup), ec);
#else
    std::filesystem::rename(std::filesystem::path(wide_to_utf8(oldDir)), std::filesystem::path(wide_to_utf8(backup)), ec);
#endif
    return true;
}

std::string AccountManager::normalizeTemplateLocked(MessageTemplate& t) const {
    if (t.name.empty()) t.name = L"模板";
    if (t.zone.empty()) t.zone = L"Asia/Shanghai";
    t.zone = normalize_zone_key(t.zone);
    if (!t.random_time) t.end_time = t.start_time;
    if (!account_id_valid(t.id) || std::any_of(templates_.begin(), templates_.end(), [&](const MessageTemplate& x) { return x.id == t.id; })) {
        t.id = make_entry_id();
    }
    return t.id;
}

std::string AccountManager::createTemplate(MessageTemplate t) {
    std::lock_guard<std::mutex> lk(mtx_);
    std::string id = normalizeTemplateLocked(t);
    templates_.push_back(t);
    if (!saveRegistryLocked()) {
        templates_.pop_back();
        return std::string();
    }
    return id;
}

bool AccountManager::updateTemplate(const MessageTemplate& t0) {
    std::lock_guard<std::mutex> lk(mtx_);
    for (auto& t : templates_) {
        if (t.id != t0.id) continue;
        MessageTemplate t1 = t0;
        t1.id = t.id;
        if (t1.name.empty()) t1.name = L"模板";
        if (t1.zone.empty()) t1.zone = L"Asia/Shanghai";
        t1.zone = normalize_zone_key(t1.zone);
        if (!t1.random_time) t1.end_time = t1.start_time;
        MessageTemplate old = t;
        t = t1;
        if (!saveRegistryLocked()) {
            t = old;
            return false;
        }
        return true;
    }
    return false;
}

bool AccountManager::deleteTemplate(const std::string& id) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto it = std::find_if(templates_.begin(), templates_.end(), [&](const MessageTemplate& t) { return t.id == id; });
    if (it == templates_.end()) return false;
    MessageTemplate old = *it;
    size_t idx = (size_t)(it - templates_.begin());
    templates_.erase(it);
    if (!saveRegistryLocked()) {
        templates_.insert(templates_.begin() + (long)idx, old);
        return false;
    }
    return true;
}

bool AccountManager::addTemplateToAccount(const std::string& template_id, const std::string& account_id, std::string& err) {
    std::lock_guard<std::mutex> lk(mtx_);
    auto ti = std::find_if(templates_.begin(), templates_.end(), [&](const MessageTemplate& t) { return t.id == template_id; });
    if (ti == templates_.end()) { err = "模板不存在"; return false; }
    auto wi = workers_.find(account_id);
    if (wi == workers_.end()) { err = "账号不存在"; return false; }
    AppConfig cfg = wi->second->configSnapshot();
    cfg.entries.push_back(entry_from_template(*ti));
    wi->second->cmdSave(cfg);
    return true;
}

} // namespace tgc
