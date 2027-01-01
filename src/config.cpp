#include "config.hpp"
#include "scheduler.hpp"
#include "util.hpp"
#include "mtproto.hpp"
#include <nlohmann/json.hpp>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#else
#include <sys/stat.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#endif
#include <ctime>
#include <algorithm>

namespace tgc {

bool account_id_valid(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) {
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

#ifdef _WIN32
static std::wstring join_path(const std::wstring& dir, const wchar_t* name) { return dir + L"\\" + name; }
static bool ensure_dir(const std::wstring& dir) {
    if (CreateDirectoryW(dir.c_str(), nullptr)) return true;
    return GetLastError() == ERROR_ALREADY_EXISTS;
}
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
std::wstring accounts_path() { return join_path(data_dir(), L"accounts.json"); }
std::wstring account_dir(const std::string& account_id) {
    std::wstring root = data_dir();
    if (account_id.empty() || account_id == kDefaultAccountId) return root;
    std::wstring base = join_path(root, L"accounts");
    ensure_dir(base);
    std::wstring dir = join_path(base, utf8_to_wide(account_id).c_str());
    ensure_dir(dir);
    return dir;
}
std::wstring config_path(const std::string& account_id) { return join_path(account_dir(account_id), L"config.json"); }
std::wstring session_path(const std::string& account_id) { return join_path(account_dir(account_id), L"session.json"); }
std::wstring state_path(const std::string& account_id) { return join_path(account_dir(account_id), L"state.json"); }
#else
static std::wstring home_dir() {
    const char* xdg = getenv("XDG_CONFIG_HOME");
    std::string base;
    if (xdg && xdg[0]) base = xdg;
    else {
        const char* home = getenv("HOME");
        base = home ? std::string(home) + "/.config" : ".";
    }
    return utf8_to_wide(base);
}
std::wstring data_dir() {
    std::wstring dir = home_dir() + L"/tgAutoCheckin";
    mkdir(wide_to_utf8(dir).c_str(), 0700);
    return dir;
}
static std::wstring join_path(const std::wstring& dir, const wchar_t* name) { return dir + L"/" + name; }
static bool ensure_dir(const std::wstring& dir) {
    if (mkdir(wide_to_utf8(dir).c_str(), 0700) == 0) return true;
    return errno == EEXIST;
}
std::wstring accounts_path() { return join_path(data_dir(), L"accounts.json"); }
std::wstring account_dir(const std::string& account_id) {
    std::wstring root = data_dir();
    if (account_id.empty() || account_id == kDefaultAccountId) return root;
    std::wstring base = join_path(root, L"accounts");
    ensure_dir(base);
    std::wstring dir = join_path(base, utf8_to_wide(account_id).c_str());
    ensure_dir(dir);
    return dir;
}
std::wstring config_path(const std::string& account_id) { return join_path(account_dir(account_id), L"config.json"); }
std::wstring session_path(const std::string& account_id) { return join_path(account_dir(account_id), L"session.json"); }
std::wstring state_path(const std::string& account_id) { return join_path(account_dir(account_id), L"state.json"); }
#endif

#ifdef _WIN32
std::string read_text_file(const std::wstring& path) {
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

bool write_text_file(const std::wstring& path, const std::string& s, bool) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    BOOL ok = WriteFile(h, s.data(), (DWORD)s.size(), &wrote, nullptr);
    FlushFileBuffers(h);
    CloseHandle(h);
    return ok && wrote == s.size();
}
#else
std::string read_text_file(const std::wstring& path) {
    FILE* f = fopen(wide_to_utf8(path).c_str(), "rb");
    if (!f) return std::string();
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return std::string(); }
    long sz = ftell(f);
    if (sz < 0 || sz > 4 * 1024 * 1024) { fclose(f); return std::string(); }
    rewind(f);
    std::string s((size_t)sz, '\0');
    size_t got = sz > 0 ? fread(&s[0], 1, (size_t)sz, f) : 0;
    fclose(f);
    s.resize(got);
    return s;
}

bool write_text_file(const std::wstring& path, const std::string& s, bool private_file) {
    std::string p = wide_to_utf8(path);
    FILE* f = fopen(p.c_str(), "wb");
    if (!f) return false;
    bool ok = s.empty() || fwrite(s.data(), 1, s.size(), f) == s.size();
    ok = fflush(f) == 0 && ok;
    fclose(f);
    if (private_file) chmod(p.c_str(), 0600);
    return ok;
}
#endif

static std::wstring normalize_zone(const std::wstring& z) {
    for (const auto& o : available_zones()) {
        if (wide_iequals(o.key, z)) return o.key;
    }
    return L"Asia/Shanghai";
}

bool load_config(AppConfig& cfg, const std::string& account_id) {
    std::string raw = read_text_file(config_path(account_id));
    if (raw.empty()) return false;
    try {
        auto j = nlohmann::json::parse(raw);
        if (j.contains("catch_up") && j["catch_up"].is_boolean()) cfg.catch_up = j["catch_up"].get<bool>();
        cfg.entries.clear();
        if (j.contains("entries") && j["entries"].is_array()) {
            for (const auto& e : j["entries"]) {
                if (!e.is_object()) continue;
                Entry en;
                en.id = e.value("id", std::string());
                if (e.contains("template_id") && e["template_id"].is_string()) en.template_id = e["template_id"].get<std::string>();
                if (e.contains("target") && e["target"].is_string()) en.target = utf8_to_wide(e["target"].get<std::string>());
                if (e.contains("message") && e["message"].is_string()) en.message = utf8_to_wide(e["message"].get<std::string>());
                if (e.contains("random_time") && e["random_time"].is_boolean()) en.random_time = e["random_time"].get<bool>();
                if (e.contains("start_time") && e["start_time"].is_string()) en.start_time = utf8_to_wide(e["start_time"].get<std::string>());
                if (e.contains("end_time") && e["end_time"].is_string()) en.end_time = utf8_to_wide(e["end_time"].get<std::string>());
                if (e.contains("fixed_time") && e["fixed_time"].is_string()) {
                    en.start_time = utf8_to_wide(e["fixed_time"].get<std::string>());
                    en.random_time = false;
                }
                if (e.contains("zone") && e["zone"].is_string()) en.zone = utf8_to_wide(e["zone"].get<std::string>());
                if (e.contains("last_send_date") && e["last_send_date"].is_string()) en.last_send_date = utf8_to_wide(e["last_send_date"].get<std::string>());
                if (e.contains("planned_utc") && e["planned_utc"].is_number_integer()) en.planned_utc = e["planned_utc"].get<int64_t>();
                en.zone = normalize_zone(en.zone);
                if (en.id.empty()) en.id = make_entry_id();
                if (!en.random_time) en.end_time = en.start_time;
                cfg.entries.push_back(en);
            }
        }
        // 旧版单条配置：target/message/send_time
        if (cfg.entries.empty() && j.contains("target") && j["target"].is_string()) {
            Entry en;
            en.id = make_entry_id();
            en.target = utf8_to_wide(j["target"].get<std::string>());
            if (j.contains("message") && j["message"].is_string()) en.message = utf8_to_wide(j["message"].get<std::string>());
            if (j.contains("send_time") && j["send_time"].is_string()) {
                en.start_time = utf8_to_wide(j["send_time"].get<std::string>());
                en.end_time = en.start_time;
            }
            en.zone = current_zone_key();
            cfg.entries.push_back(en);
        }
        return true;
    } catch (...) { return false; }
}

bool save_config(const AppConfig& cfg, const std::string& account_id) {
    try {
        nlohmann::json j;
        j["catch_up"] = cfg.catch_up;
        j["entries"] = nlohmann::json::array();
        for (const auto& en : cfg.entries) {
            nlohmann::json e;
            e["id"] = en.id;
            if (!en.template_id.empty()) e["template_id"] = en.template_id;
            e["target"] = wide_to_utf8(en.target);
            e["message"] = wide_to_utf8(en.message);
            e["random_time"] = en.random_time;
            e["start_time"] = wide_to_utf8(en.start_time);
            e["end_time"] = wide_to_utf8(en.end_time);
            e["zone"] = wide_to_utf8(en.zone);
            e["last_send_date"] = wide_to_utf8(en.last_send_date);
            e["planned_utc"] = en.planned_utc;
            j["entries"].push_back(e);
        }
        return write_text_file(config_path(account_id), j.dump(2));
    } catch (...) { return false; }
}

bool load_runtime(AppRuntime& st, const std::string& account_id) {
    std::string raw = read_text_file(state_path(account_id));
    if (raw.empty()) return false;
    try {
        auto j = nlohmann::json::parse(raw);
        if (j.contains("logged_in") && j["logged_in"].is_boolean()) st.logged_in = j["logged_in"].get<bool>();
        if (j.contains("self_username") && j["self_username"].is_string()) st.self_username = utf8_to_wide(j["self_username"].get<std::string>());
        if (j.contains("self_name") && j["self_name"].is_string()) st.self_name = utf8_to_wide(j["self_name"].get<std::string>());
        return true;
    } catch (...) { return false; }
}

bool save_runtime(const AppRuntime& st, const std::string& account_id) {
    try {
        nlohmann::json j;
        j["logged_in"] = st.logged_in;
        j["self_username"] = wide_to_utf8(st.self_username);
        j["self_name"] = wide_to_utf8(st.self_name);
        return write_text_file(state_path(account_id), j.dump(2));
    } catch (...) { return false; }
}

bool parse_time_hhmm(const std::wstring& s, int& hh, int& mm) {
    int h = 0, m = 0;
    int consumed = 0;
#ifdef _WIN32
    if (swscanf_s(s.c_str(), L"%d:%d%n", &h, &m, &consumed) < 2) return false;
#else
    if (std::swscanf(s.c_str(), L"%d:%d%n", &h, &m, &consumed) < 2) return false;
#endif
    if (s.find_first_not_of(L" 0123456789:", (size_t)consumed) != std::wstring::npos) return false;
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    hh = h; mm = m;
    return true;
}

std::wstring today_local_date() {
#ifdef _WIN32
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[32];
    swprintf_s(buf, L"%04d-%02d-%02d", st.wYear, st.wMonth, st.wDay);
    return buf;
#else
    time_t t = time(nullptr);
    struct tm lt{};
    localtime_r(&t, &lt);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%04d-%02d-%02d", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    return buf;
#endif
}

std::wstring now_local_hhmm() {
#ifdef _WIN32
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[16];
    swprintf_s(buf, L"%02d:%02d", st.wHour, st.wMinute);
    return buf;
#else
    time_t t = time(nullptr);
    struct tm lt{};
    localtime_r(&t, &lt);
    wchar_t buf[16];
    std::swprintf(buf, 16, L"%02d:%02d", lt.tm_hour, lt.tm_min);
    return buf;
#endif
}

std::string make_entry_id() {
    uint64_t r = 0;
    random_bytes((uint8_t*)&r, 8);
    char buf[32];
    snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)r);
    return buf;
}

int random_minute_inclusive(int start_minute, int end_minute) {
    if (end_minute < start_minute) { int t = start_minute; start_minute = end_minute; end_minute = t; }
    int span = end_minute - start_minute + 1;
    if (span <= 1) return start_minute;
    uint32_t r = 0;
    random_bytes((uint8_t*)&r, 4);
    return start_minute + (int)(r % (uint32_t)span);
}

} // namespace tgc


// 会话持久化
namespace tgc {
static std::string serialize_key(const Bytes& k) { return to_hex(k); }

bool load_session(AuthState& st, const std::string& account_id) {
    std::string raw;
#ifdef _WIN32
    {
        HANDLE h = CreateFileW(session_path(account_id).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER sz{};
        GetFileSizeEx(h, &sz);
        raw.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        if (sz.QuadPart > 0) ReadFile(h, &raw[0], (DWORD)sz.QuadPart, &got, nullptr);
        CloseHandle(h);
        raw.resize(got);
    }
#else
    raw = read_text_file(session_path(account_id));
#endif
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

bool save_session(const AuthState& st, const std::string& account_id) {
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
#ifdef _WIN32
        std::wstring path = session_path(account_id);
        HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD wrote = 0;
        BOOL ok = WriteFile(h, s.data(), (DWORD)s.size(), &wrote, nullptr);
        CloseHandle(h);
        return ok && wrote == s.size();
#else
        return write_text_file(session_path(account_id), s, true);
#endif
    } catch (...) { return false; }
}

void clear_session(const std::string& account_id) {
#ifdef _WIN32
    DeleteFileW(session_path(account_id).c_str());
#else
    std::remove(wide_to_utf8(session_path(account_id)).c_str());
#endif
}

bool import_python_session(AuthState& st) {
#ifdef _WIN32
    // 旧版 Python TUI 的 Telethon SQLite 会话，只读打开不干扰原程序
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return false;
    std::wstring oldDir = std::wstring(base) + L"\\TGCheckin";
    std::string raw = read_text_file(oldDir + L"\\config.json");
    std::wstring name = L"tg_checkin";
    if (!raw.empty()) {
        try {
            auto j = nlohmann::json::parse(raw);
            if (j.contains("session_name") && j["session_name"].is_string()) name = utf8_to_wide(j["session_name"].get<std::string>());
        } catch (...) {}
    }
    if (name.empty() || name.find(L"..") != std::wstring::npos || name.find(L'\\') != std::wstring::npos) return false;
    std::wstring dbPath = oldDir + L"\\" + name + L".session";
    if (GetFileAttributesW(dbPath.c_str()) == INVALID_FILE_ATTRIBUTES) return false;

    HMODULE mod = LoadLibraryW(L"winsqlite3.dll");
    if (!mod) return false;
    using OpenFn = int(__cdecl*)(const char*, void**, int, const char*);
    using CloseFn = int(__cdecl*)(void*);
    using PrepareFn = int(__cdecl*)(void*, const char*, int, void**, const char**);
    using StepFn = int(__cdecl*)(void*);
    using ColumnIntFn = int(__cdecl*)(void*, int);
    using ColumnTextFn = const unsigned char*(__cdecl*)(void*, int);
    using ColumnBytesFn = const void*(__cdecl*)(void*, int);
    using ColumnSizeFn = int(__cdecl*)(void*, int);
    using FinalizeFn = int(__cdecl*)(void*);
    auto fnOpen = (OpenFn)GetProcAddress(mod, "sqlite3_open_v2");
    auto fnClose = (CloseFn)GetProcAddress(mod, "sqlite3_close");
    auto fnPrepare = (PrepareFn)GetProcAddress(mod, "sqlite3_prepare_v2");
    auto fnStep = (StepFn)GetProcAddress(mod, "sqlite3_step");
    auto fnColInt = (ColumnIntFn)GetProcAddress(mod, "sqlite3_column_int");
    auto fnColText = (ColumnTextFn)GetProcAddress(mod, "sqlite3_column_text");
    auto fnColBytes = (ColumnBytesFn)GetProcAddress(mod, "sqlite3_column_blob");
    auto fnColSize = (ColumnSizeFn)GetProcAddress(mod, "sqlite3_column_bytes");
    auto fnFinalize = (FinalizeFn)GetProcAddress(mod, "sqlite3_finalize");
    bool ok = false;
    void* db = nullptr;
    if (fnOpen && fnClose && fnPrepare && fnStep && fnColInt && fnColText && fnColBytes && fnColSize && fnFinalize) {
        std::string utf8 = wide_to_utf8(dbPath);
        if (fnOpen(utf8.c_str(), &db, 1, nullptr) == 0 && db) {
            void* stmt = nullptr;
            const char* sql = "SELECT dc_id, server_address, port, auth_key FROM sessions LIMIT 1";
            if (fnPrepare(db, sql, -1, &stmt, nullptr) == 0 && stmt) {
                if (fnStep(stmt) == 100) {
                    int dc = fnColInt(stmt, 0);
                    const unsigned char* host = fnColText(stmt, 1);
                    int port = fnColInt(stmt, 2);
                    const unsigned char* key = (const unsigned char*)fnColBytes(stmt, 3);
                    int keyLen = fnColSize(stmt, 3);
                    if (dc >= 1 && dc <= 5 && host && port > 0 && key && keyLen == 256) {
                        st.dc_id = dc;
                        st.host = (const char*)host;
                        st.port = port;
                        st.auth_key.assign(key, key + keyLen);
                        ok = true;
                    }
                }
                fnFinalize(stmt);
            }
        }
        if (db) fnClose(db);
    }
    FreeLibrary(mod);
    return ok;
#else
    (void)st;
    return false;
#endif
}

} // namespace tgc
