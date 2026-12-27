#include "config.hpp"
#include "util.hpp"
#include "mtproto.hpp"
#include <nlohmann/json.hpp>
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#include <algorithm>

namespace tgc {

std::wstring data_dir() {
    std::wstring dir;
    PWSTR local = nullptr;
    // 某些调用环境下 KnownFolder API 会返回不可写路径（如工作目录），优先使用环境变量。
    wchar_t envbuf[MAX_PATH];
    DWORD envn = GetEnvironmentVariableW(L"LOCALAPPDATA", envbuf, MAX_PATH);
    if (envn > 0 && envn < MAX_PATH) {
        dir.assign(envbuf, envn);
    } else if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
        dir = local;
        CoTaskMemFree(local);
    } else {
        dir = L".";
    }
    dir += L"\\tgAutoCheckin";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}
std::wstring config_path() { return data_dir() + L"\\config.json"; }
std::wstring session_path() { return data_dir() + L"\\session.json"; }
std::wstring state_path() { return data_dir() + L"\\state.json"; }

bool load_session(AuthState& st);
bool save_session(const AuthState& st);
void clear_session();

static std::string read_file_utf8(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::string();
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > 4 * 1024 * 1024) { CloseHandle(h); return std::string(); }
    std::string s((size_t)sz.QuadPart, '\0');
    DWORD got = 0;
    if (sz.QuadPart > 0 && !ReadFile(h, &s[0], (DWORD)sz.QuadPart, &got, nullptr)) { CloseHandle(h); return std::string(); }
    CloseHandle(h);
    s.resize(got);
    return s;
}

static bool write_file_utf8(const std::wstring& path, const std::string& s) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    BOOL ok = WriteFile(h, s.data(), (DWORD)s.size(), &wrote, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok || wrote != s.size()) { DeleteFileW(tmp.c_str()); return false; }
    MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
    return true;
}

bool load_config(AppConfig& cfg) {
    std::string raw = read_file_utf8(config_path());
    if (raw.empty()) return false;
    try {
        auto j = nlohmann::json::parse(raw);
        if (j.contains("target") && j["target"].is_string()) cfg.target = utf8_to_wide(j["target"].get<std::string>());
        if (j.contains("message") && j["message"].is_string()) cfg.message = utf8_to_wide(j["message"].get<std::string>());
        if (j.contains("send_time") && j["send_time"].is_string()) cfg.send_time = utf8_to_wide(j["send_time"].get<std::string>());
        if (j.contains("catch_up") && j["catch_up"].is_boolean()) cfg.catch_up = j["catch_up"].get<bool>();
        return true;
    } catch (...) { return false; }
}

bool save_config(const AppConfig& cfg) {
    try {
        nlohmann::json j;
        j["target"] = wide_to_utf8(cfg.target);
        j["message"] = wide_to_utf8(cfg.message);
        j["send_time"] = wide_to_utf8(cfg.send_time);
        j["catch_up"] = cfg.catch_up;
        return write_file_utf8(config_path(), j.dump(2));
    } catch (...) { return false; }
}

bool load_runtime(AppRuntime& st) {
    std::string raw = read_file_utf8(state_path());
    if (raw.empty()) return false;
    try {
        auto j = nlohmann::json::parse(raw);
        if (j.contains("last_send_date") && j["last_send_date"].is_string()) st.last_send_date = utf8_to_wide(j["last_send_date"].get<std::string>());
        if (j.contains("logged_in") && j["logged_in"].is_boolean()) st.logged_in = j["logged_in"].get<bool>();
        if (j.contains("self_username") && j["self_username"].is_string()) st.self_username = utf8_to_wide(j["self_username"].get<std::string>());
        if (j.contains("self_name") && j["self_name"].is_string()) st.self_name = utf8_to_wide(j["self_name"].get<std::string>());
        return true;
    } catch (...) { return false; }
}

bool save_runtime(const AppRuntime& st) {
    try {
        nlohmann::json j;
        j["last_send_date"] = wide_to_utf8(st.last_send_date);
        j["logged_in"] = st.logged_in;
        j["self_username"] = wide_to_utf8(st.self_username);
        j["self_name"] = wide_to_utf8(st.self_name);
        return write_file_utf8(state_path(), j.dump(2));
    } catch (...) { return false; }
}

bool parse_time_hhmm(const std::wstring& s, int& hh, int& mm) {
    int h = 0, m = 0;
    int consumed = 0;
    if (swscanf_s(s.c_str(), L"%d:%d%n", &h, &m, &consumed) < 2) return false;
    if (s.find_first_not_of(L" 0123456789:", (size_t)consumed) != std::wstring::npos) return false;
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    hh = h; mm = m;
    return true;
}

std::wstring today_local_date() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[32];
    swprintf_s(buf, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    return buf;
}

std::wstring now_local_hhmm() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[16];
    swprintf_s(buf, L"%02d:%02d", st.wHour, st.wMinute);
    return buf;
}

bool should_send_now(const AppConfig& cfg, const AppRuntime& rt, int now_hh, int now_mm) {
    int hh, mm;
    if (!parse_time_hhmm(cfg.send_time, hh, mm)) return false;
    if (rt.last_send_date == today_local_date()) return false;
    int now = now_hh * 60 + now_mm;
    return now >= hh * 60 + mm;
}

} // namespace tgc

// 会话持久化
namespace tgc {
static std::string serialize_key(const Bytes& k) { return to_hex(k); }

bool load_session(AuthState& st) {
    std::string raw;
    {
        HANDLE h = CreateFileW(session_path().c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER sz{};
        GetFileSizeEx(h, &sz);
        raw.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        if (sz.QuadPart > 0) ReadFile(h, &raw[0], (DWORD)sz.QuadPart, &got, nullptr);
        CloseHandle(h);
        raw.resize(got);
    }
    if (raw.empty()) return false;
    try {
        auto j = nlohmann::json::parse(raw);
        st.auth_key = from_hex(j.value("auth_key", std::string()));
        st.dc_id = j.value("dc_id", 2);
        st.host = j.value("host", std::string("149.154.167.51"));
        st.port = j.value("port", 443);
        st.username = j.value("username", std::string());
        st.dc_options.clear();
        if (j.contains("dc_options") && j["dc_options"].is_array()) {
            for (const auto& d : j["dc_options"]) {
                DcOption o;
                o.id = d.value("id", 0);
                o.ip = d.value("ip", std::string());
                o.port = d.value("port", 443);
                st.dc_options.push_back(o);
            }
        }
        return true;
    } catch (...) { return false; }
}

bool save_session(const AuthState& st) {
    try {
        nlohmann::json j;
        j["auth_key"] = serialize_key(st.auth_key);
        j["dc_id"] = st.dc_id;
        j["host"] = st.host;
        j["port"] = st.port;
        j["username"] = st.username;
        j["dc_options"] = nlohmann::json::array();
        for (const auto& d : st.dc_options) j["dc_options"].push_back({ {"id", d.id}, {"ip", d.ip}, {"port", d.port} });
        std::string s = j.dump(2);
        std::wstring path = session_path();
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD wrote = 0;
        BOOL ok = WriteFile(h, s.data(), (DWORD)s.size(), &wrote, nullptr);
        CloseHandle(h);
        return ok && wrote == s.size();
    } catch (...) { return false; }
}

void clear_session() {
    DeleteFileW(session_path().c_str());
}

} // namespace tgc
