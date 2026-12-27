#pragma once
#include <string>
#include <cstdint>

#include "mtproto.hpp"

namespace tgc {

struct AppConfig {
    std::wstring target = L"@zakadeep_bot";
    std::wstring message = L"/checkin";
    std::wstring send_time = L"09:00";
    bool catch_up = false;
};

struct AppRuntime {
    std::wstring last_send_date; // YYYY-MM-DD 本地时间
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

bool parse_time_hhmm(const std::wstring& s, int& hh, int& mm);
std::wstring today_local_date();
std::wstring now_local_hhmm();

// 返回下一次需要触发的本地时间，以及今天是否还需要发送
bool should_send_now(const AppConfig& cfg, const AppRuntime& rt, int now_hh, int now_mm);

} // namespace tgc
