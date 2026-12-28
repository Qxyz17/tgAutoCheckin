#pragma once
#include <string>
#include <cstdint>
#include <vector>

#include "mtproto.hpp"

namespace tgc {

// 每天发送一次条目：固定 HH:MM 或 [start, end] 分钟内随机
struct Entry {
    std::string id;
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
std::wstring config_path();
std::wstring session_path();
std::wstring state_path();

bool load_config(AppConfig& cfg);
bool save_config(const AppConfig& cfg);
bool load_runtime(AppRuntime& st);
bool save_runtime(const AppRuntime& st);

bool load_session(AuthState& st);
bool save_session(const AuthState& st);
void clear_session();
bool import_python_session(AuthState& st);

bool parse_time_hhmm(const std::wstring& s, int& hh, int& mm);
std::wstring today_local_date();
std::wstring now_local_hhmm();
std::string make_entry_id();
int random_minute_inclusive(int start_minute, int end_minute);

} // namespace tgc
