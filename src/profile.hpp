#pragma once
#include "config.hpp"
#include "worker.hpp"
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace tgc {

struct AccountInfo {
    std::string id;
    std::wstring label;
};

struct MessageTemplate {
    std::string id;
    std::wstring name;
    std::wstring target = L"@zakadeep_bot";
    std::wstring message = L"/checkin";
    bool random_time = false;
    std::wstring start_time = L"09:00";
    std::wstring end_time = L"09:30";
    std::wstring zone = L"Asia/Shanghai";
};

Entry entry_from_template(const MessageTemplate& t);
MessageTemplate template_from_entry(const std::wstring& name, const Entry& en);

class AccountManager {
public:
    explicit AccountManager(bool offline = false);
    ~AccountManager();
    AccountManager(const AccountManager&) = delete;
    AccountManager& operator=(const AccountManager&) = delete;

    void setNotifyCallback(std::function<void()> cb);
    void startAll();
    void stopAll();

    std::vector<AccountInfo> accounts() const;
    std::vector<MessageTemplate> templates() const;
    Worker* worker(const std::string& id) const;
    UiSnapshot snapshot(const std::string& id) const;
    AppConfig configSnapshot(const std::string& id) const;

    bool createAccount(const std::wstring& label, std::string& id_out);
    bool renameAccount(const std::string& id, const std::wstring& label);
    bool deleteAccount(const std::string& id);

    std::string createTemplate(MessageTemplate t);
    bool updateTemplate(const MessageTemplate& t);
    bool deleteTemplate(const std::string& id);
    bool addTemplateToAccount(const std::string& template_id, const std::string& account_id, std::string& err);

private:
    void loadRegistryLocked();
    bool saveRegistryLocked() const;
    void ensureWorkerLocked(const AccountInfo& info);
    std::string normalizeTemplateLocked(MessageTemplate& t) const;

    mutable std::mutex mtx_;
    bool offline_ = false;
    bool started_ = false;
    std::vector<AccountInfo> accounts_;
    std::vector<MessageTemplate> templates_;
    std::map<std::string, std::unique_ptr<Worker>> workers_;
    std::function<void()> notifyCb_;
};

} // namespace tgc
