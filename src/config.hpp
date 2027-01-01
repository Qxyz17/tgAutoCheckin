#pragma once
#include <string>
#include <cstdint>
#include <vector>

#include "mtproto.hpp"

namespace tgc {

inline constexpr const char* kDefaultAccountId = "default";

// 每天发送一次条目：固定 HH:MM 或 [start, end] 分钟内随机
struct Entry {
    std::string id;
    std::string template_id;
    std::wstring target = L"@zakadeep_bot";
    std::wstring message = L"/checkin";
    bool random_time = false;
    std::wstring start_time = L"09:00";
    std::wstring end_time = L"09:30";
    std::wstring zone = L"Asia/Shanghai";
    std::wstring last_send_date; // 该条目上次发送的日期，按条目时区
    int64_t planned_utc = 0;     // 当前计划的发送 UTC 秒；0 表示未安排
};

struct AppConfig {
    std::vector<Entry> entries;
    bool catch_up = false;
};

struct AppRuntime {
    bool logged_in = false;
    std::wstring self_username;
    std::wstring self_name;
};

std::wstring data_dir();
std::wstring accounts_path();
std::wstring account_dir(const std::string& account_id = kDefaultAccountId);
std::wstring config_path(const std::string& account_id = kDefaultAccountId);
std::wstring session_path(const std::string& account_id = kDefaultAccountId);
std::wstring state_path(const std::string& account_id = kDefaultAccountId);
bool account_id_valid(const std::string& id);

std::string read_text_file(const std::wstring& path);
bool write_text_file(const std::wstring& path, const std::string& s, bool private_file = false);

bool load_config(AppConfig& cfg, const std::string& account_id = kDefaultAccountId);
bool save_config(const AppConfig& cfg, const std::string& account_id = kDefaultAccountId);
bool load_runtime(AppRuntime& st, const std::string& account_id = kDefaultAccountId);
bool save_runtime(const AppRuntime& st, const std::string& account_id = kDefaultAccountId);

bool load_session(AuthState& st, const std::string& account_id = kDefaultAccountId);
bool save_session(const AuthState& st, const std::string& account_id = kDefaultAccountId);
void clear_session(const std::string& account_id = kDefaultAccountId);
bool import_python_session(AuthState& st);

bool parse_time_hhmm(const std::wstring& s, int& hh, int& mm);
std::wstring today_local_date();
std::wstring now_local_hhmm();
std::string make_entry_id();
int random_minute_inclusive(int start_minute, int end_minute);

} // namespace tgc
