#include "scheduler.hpp"
#include "config.hpp"
#include "util.hpp"
#include <algorithm>
#include <cwctype>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cstdlib>
#include <mutex>
#ifndef _WIN32
#include <sys/types.h>
#include <unistd.h>
#endif

namespace tgc {

struct ZoneMapping {
    const wchar_t* iana;
    const wchar_t* win;
    const wchar_t* label;
};

#include "zonemap.inc"

#ifdef _WIN32
int local_year(const LocalTime& t) { return t.wYear; }
int local_month(const LocalTime& t) { return t.wMonth; }
int local_day(const LocalTime& t) { return t.wDay; }
int local_hour(const LocalTime& t) { return t.wHour; }
int local_minute(const LocalTime& t) { return t.wMinute; }
int local_second(const LocalTime& t) { return t.wSecond; }
#else
int local_year(const LocalTime& t) { return t.year; }
int local_month(const LocalTime& t) { return t.month; }
int local_day(const LocalTime& t) { return t.day; }
int local_hour(const LocalTime& t) { return t.hour; }
int local_minute(const LocalTime& t) { return t.minute; }
int local_second(const LocalTime& t) { return t.second; }
#endif

int64_t now_unix_seconds() {
#ifdef _WIN32
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
#else
    return (int64_t)time(nullptr);
#endif
}

std::wstring current_zone_key() {
#ifdef _WIN32
    DYNAMIC_TIME_ZONE_INFORMATION dtz{};
    if (GetDynamicTimeZoneInformation(&dtz) != TIME_ZONE_ID_INVALID && dtz.TimeZoneKeyName[0]) {
        for (const auto& m : kZoneMap) if (wide_iequals(m.win, dtz.TimeZoneKeyName)) return m.iana;
        return dtz.TimeZoneKeyName;
    }
    return L"Asia/Shanghai";
#else
    // tzdata 的时区名为 IANA 名称；/etc/localtime 为指向 zoneinfo 的符号链接
    char buf[512];
    ssize_t n = readlink("/etc/localtime", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = 0;
        std::string p(buf);
        const std::string mark = "zoneinfo/";
        size_t pos = p.rfind(mark);
        if (pos != std::string::npos) {
            std::string iana = p.substr(pos + mark.size());
            const std::wstring w = utf8_to_wide(iana);
            if (!iana.empty() && iana.find("..") == std::string::npos) return w;
        }
    }
    const char* tz = getenv("TZ");
    if (tz && tz[0]) {
        std::string s(tz);
        if (s.rfind(":", 0) == 0) s.erase(0, 1);
        const std::wstring w = utf8_to_wide(s);
        for (const auto& m : kZoneMap) if (wide_iequals(m.iana, w)) return m.iana;
        if (!s.empty()) return w;
    }
    return L"UTC";
#endif
}

std::vector<ZoneOption> available_zones() {
    std::vector<ZoneOption> out;
    out.reserve(sizeof(kZoneMap) / sizeof(kZoneMap[0]));
    for (const auto& m : kZoneMap) {
        ZoneOption o;
        o.key = m.iana;
        o.label = std::wstring(m.iana) + L"    " + m.label;
        o.shortLabel = m.label;
        out.push_back(o);
    }
    return out;
}

static const ZoneMapping* find_zone(const std::wstring& key) {
    for (const auto& m : kZoneMap) {
        if (wide_iequals(m.iana, key)) return &m;
    }
    for (const auto& m : kZoneMap) {
        if (wide_iequals(m.win, key)) return &m;
    }
    return nullptr;
}

std::wstring zone_short_label(const std::wstring& key) {
    const ZoneMapping* m = find_zone(key);
    return m ? m->label : key;
}

#ifdef _WIN32
static SYSTEMTIME unix_to_systemtime(int64_t utc) {
    ULARGE_INTEGER u;
    u.QuadPart = (ULONGLONG)utc * 10000000ULL + 116444736000000000ULL;
    FILETIME ft{ u.LowPart, u.HighPart };
    SYSTEMTIME st{};
    FileTimeToSystemTime(&ft, &st);
    return st;
}

bool utc_to_zone(const std::wstring& zone, int64_t utc, LocalTime& local) {
    const ZoneMapping* m = find_zone(zone);
    if (!m) return false;
    DYNAMIC_TIME_ZONE_INFORMATION dtz{};
    wcsncpy_s(dtz.TimeZoneKeyName, m->win, _TRUNCATE);
    SYSTEMTIME utcSt = unix_to_systemtime(utc);
    return SystemTimeToTzSpecificLocalTimeEx(&dtz, &utcSt, &local) != FALSE;
}

bool zone_to_utc(const std::wstring& zone, const LocalTime& local, int64_t& utc) {
    const ZoneMapping* m = find_zone(zone);
    if (!m) return false;
    DYNAMIC_TIME_ZONE_INFORMATION dtz{};
    wcsncpy_s(dtz.TimeZoneKeyName, m->win, _TRUNCATE);
    SYSTEMTIME utcSt{};
    if (!TzSpecificLocalTimeToSystemTimeEx(&dtz, &local, &utcSt)) return false;
    FILETIME ft{};
    if (!SystemTimeToFileTime(&utcSt, &ft)) return false;
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    utc = (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
    return true;
}

std::wstring zone_date_string(const LocalTime& local) {
    wchar_t buf[32];
    swprintf_s(buf, L"%04d-%02d-%02d", local.wYear, local.wMonth, local.wDay);
    return buf;
}

bool parse_date_string(const std::wstring& date, LocalTime& out) {
    int y = 0, m = 0, d = 0;
    if (swscanf_s(date.c_str(), L"%d-%d-%d", &y, &m, &d) != 3) return false;
    if (y < 2000 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    out = LocalTime{};
    out.wYear = (WORD)y; out.wMonth = (WORD)m; out.wDay = (WORD)d;
    return true;
}

std::wstring shift_date_string(const std::wstring& date, int days) {
    LocalTime st{};
    if (!parse_date_string(date, st)) return date;
    FILETIME ft{};
    if (!SystemTimeToFileTime(&st, &ft)) return date;
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    u.QuadPart += (int64_t)days * 864000000000LL;
    FILETIME ft2{ u.LowPart, u.HighPart };
    SYSTEMTIME st2{};
    FileTimeToSystemTime(&ft2, &st2);
    return zone_date_string(st2);
}

std::wstring today_for_zone(const std::wstring& zone) {
    LocalTime local{};
    if (!utc_to_zone(zone, now_unix_seconds(), local)) return today_local_date();
    return zone_date_string(local);
}

bool plan_utc_for_minute(const std::wstring& zone, const std::wstring& local_date, int minute_of_day, int64_t& utc_out) {
    LocalTime st{};
    if (!parse_date_string(local_date, st)) return false;
    if (minute_of_day < 0 || minute_of_day >= 24 * 60) return false;
    st.wHour = (WORD)(minute_of_day / 60);
    st.wMinute = (WORD)(minute_of_day % 60);
    st.wSecond = 0;
    st.wMilliseconds = 0;
    if (!zone_to_utc(zone, st, utc_out)) return false;
    // 校验落点：夏令时跳过的本地时间会被映射到别的分钟，顺延到下一个有效分钟
    LocalTime back{};
    if (utc_to_zone(zone, utc_out, back) && back.wYear == st.wYear && back.wMonth == st.wMonth && back.wDay == st.wDay && back.wHour == st.wHour && back.wMinute == st.wMinute) return true;
    for (int add = 1; add <= 180 && minute_of_day + add < 24 * 60; add++) {
        LocalTime probe = st;
        int total = minute_of_day + add;
        probe.wHour = (WORD)(total / 60);
        probe.wMinute = (WORD)(total % 60);
        int64_t ut = 0;
        if (!zone_to_utc(zone, probe, ut)) continue;
        LocalTime got{};
        if (utc_to_zone(zone, ut, got) && got.wYear == probe.wYear && got.wMonth == probe.wMonth && got.wDay == probe.wDay && got.wHour == probe.wHour && got.wMinute == probe.wMinute) {
            utc_out = ut;
            return true;
        }
    }
    return false;
}

static bool parse_hm(const std::wstring& s, int& hh, int& mm) {
    int h = 0, m = 0;
    if (swscanf_s(s.c_str(), L"%d:%d", &h, &m) != 2) return false;
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    hh = h; mm = m;
    return true;
}

int64_t plan_entry_utc(const std::wstring& zone, bool random_time, const std::wstring& start_time, const std::wstring& end_time,
    const std::wstring& last_send_date, int64_t previous_planned, int64_t now_utc) {
    int sh = 0, sm = 0, eh = 0, em = 0;
    if (!parse_hm(start_time, sh, sm)) return 0;
    if (random_time) {
        if (!parse_hm(end_time, eh, em)) return 0;
        if (eh * 60 + em < sh * 60 + sm) return 0;
    } else {
        eh = sh; em = sm;
    }
    LocalTime nowLocal{};
    if (!utc_to_zone(zone, now_utc, nowLocal)) return 0;
    std::wstring today = zone_date_string(nowLocal);
    int nowMin = nowLocal.wHour * 60 + nowLocal.wMinute;
    if (previous_planned != 0) {
        LocalTime pLocal{};
        if (utc_to_zone(zone, previous_planned, pLocal)) {
            std::wstring pd = zone_date_string(pLocal);
            if (last_send_date != today && pd == today) return previous_planned;
            if (last_send_date == today && pd == shift_date_string(today, 1)) return previous_planned;
        }
    }
    int startMin = sh * 60 + sm, endMin = eh * 60 + em;
    auto pick = [&](const std::wstring& date, int lowMin, int highMin) -> int64_t {
        int minute = random_time ? random_minute_inclusive(lowMin, highMin) : startMin;
        int64_t utc = 0;
        if (!plan_utc_for_minute(zone, date, minute, utc)) return 0;
        return utc;
    };
    if (last_send_date == today) return pick(shift_date_string(today, 1), startMin, endMin);
    if (!random_time) {
        int64_t utc = 0;
        if (!plan_utc_for_minute(zone, today, startMin, utc)) return 0;
        return utc;
    }
    if (nowMin > endMin) return pick(shift_date_string(today, 1), startMin, endMin);
    int minute = random_minute_inclusive(std::max(startMin, nowMin), endMin);
    int64_t utc = 0;
    if (!plan_utc_for_minute(zone, today, minute, utc)) return 0;
    return utc;
}


int minute_of_day_zone(const std::wstring& zone, int64_t utc, int& minute_out, std::wstring& date_out) {
    LocalTime local{};
    if (!utc_to_zone(zone, utc, local)) return -1;
    minute_out = local_hour(local) * 60 + local_minute(local);
    date_out = zone_date_string(local);
    return minute_out;
}

#else

// Linux：用 TZ 环境变量 + localtime_r/mktime 让 glibc 读取 tzdata 处理夏令时
static std::string zone_env(const std::wstring& zone) {
    const ZoneMapping* m = find_zone(zone);
    return wide_to_utf8(m ? std::wstring(m->iana) : zone);
}

// TZ 是进程级环境变量，多账号线程切换时区必须串行
static std::recursive_mutex g_tz_mutex;

struct TzGuard {
    std::unique_lock<std::recursive_mutex> lock;
    std::string saved;
    bool had = false;
    explicit TzGuard(const std::string& z) : lock(g_tz_mutex) {
        const char* tz = getenv("TZ");
        had = tz != nullptr;
        if (had) saved = tz;
        setenv("TZ", z.c_str(), 1);
        tzset();
    }
    ~TzGuard() {
        if (had) setenv("TZ", saved.c_str(), 1); else unsetenv("TZ");
        tzset();
    }
};

bool utc_to_zone(const std::wstring& zone, int64_t utc, LocalTime& local) {
    const ZoneMapping* m = find_zone(zone);
    if (!m) return false;
    TzGuard g(zone_env(zone));
    time_t t = (time_t)utc;
    struct tm out{};
    if (!localtime_r(&t, &out)) return false;
    local.year = out.tm_year + 1900;
    local.month = out.tm_mon + 1;
    local.day = out.tm_mday;
    local.hour = out.tm_hour;
    local.minute = out.tm_min;
    local.second = out.tm_sec;
    return true;
}

bool zone_to_utc(const std::wstring& zone, const LocalTime& local, int64_t& utc) {
    const ZoneMapping* m = find_zone(zone);
    if (!m) return false;
    TzGuard g(zone_env(zone));
    struct tm t{};
    t.tm_year = local.year - 1900;
    t.tm_mon = local.month - 1;
    t.tm_mday = local.day;
    t.tm_hour = local.hour;
    t.tm_min = local.minute;
    t.tm_sec = local.second;
    t.tm_isdst = -1;
    time_t r = mktime(&t);
    if (r == (time_t)-1) return false;
    utc = (int64_t)r;
    return true;
}

std::wstring zone_date_string(const LocalTime& local) {
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%04d-%02d-%02d", local.year, local.month, local.day);
    return buf;
}

bool parse_date_string(const std::wstring& date, LocalTime& out) {
    int y = 0, mo = 0, d = 0;
    if (std::swscanf(date.c_str(), L"%d-%d-%d", &y, &mo, &d) != 3) return false;
    if (y < 2000 || y > 9999 || mo < 1 || mo > 12 || d < 1 || d > 31) return false;
    out = LocalTime{};
    out.year = y; out.month = mo; out.day = d;
    return true;
}

std::wstring shift_date_string(const std::wstring& date, int days) {
    LocalTime st{};
    if (!parse_date_string(date, st)) return date;
    TzGuard g("UTC");
    struct tm t{};
    t.tm_year = st.year - 1900; t.tm_mon = st.month - 1; t.tm_mday = st.day;
    t.tm_hour = 12; t.tm_isdst = -1;
    time_t r = mktime(&t);
    if (r == (time_t)-1) return date;
    r += (time_t)days * 86400;
    struct tm out{};
    if (!gmtime_r(&r, &out)) return date;
    LocalTime res{};
    res.year = out.tm_year + 1900; res.month = out.tm_mon + 1; res.day = out.tm_mday;
    return zone_date_string(res);
}

std::wstring today_for_zone(const std::wstring& zone) {
    LocalTime local{};
    if (!utc_to_zone(zone, now_unix_seconds(), local)) return today_local_date();
    return zone_date_string(local);
}

bool plan_utc_for_minute(const std::wstring& zone, const std::wstring& local_date, int minute_of_day, int64_t& utc_out) {
    LocalTime st{};
    if (!parse_date_string(local_date, st)) return false;
    if (minute_of_day < 0 || minute_of_day >= 24 * 60) return false;
    st.hour = minute_of_day / 60;
    st.minute = minute_of_day % 60;
    st.second = 0;
    if (!zone_to_utc(zone, st, utc_out)) return false;
    LocalTime back{};
    if (utc_to_zone(zone, utc_out, back) && back.year == st.year && back.month == st.month && back.day == st.day && back.hour == st.hour && back.minute == st.minute) return true;
    for (int add = 1; add <= 180 && minute_of_day + add < 24 * 60; add++) {
        LocalTime probe = st;
        int total = minute_of_day + add;
        probe.hour = total / 60;
        probe.minute = total % 60;
        int64_t ut = 0;
        if (!zone_to_utc(zone, probe, ut)) continue;
        LocalTime got{};
        if (utc_to_zone(zone, ut, got) && got.year == probe.year && got.month == probe.month && got.day == probe.day && got.hour == probe.hour && got.minute == probe.minute) {
            utc_out = ut;
            return true;
        }
    }
    return false;
}

static bool parse_hm(const std::wstring& s, int& hh, int& mm) {
    int h = 0, m = 0;
    if (std::swscanf(s.c_str(), L"%d:%d", &h, &m) != 2) return false;
    if (h < 0 || h > 23 || m < 0 || m > 59) return false;
    hh = h; mm = m;
    return true;
}

int64_t plan_entry_utc(const std::wstring& zone, bool random_time, const std::wstring& start_time, const std::wstring& end_time,
    const std::wstring& last_send_date, int64_t previous_planned, int64_t now_utc) {
    int sh = 0, sm = 0, eh = 0, em = 0;
    if (!parse_hm(start_time, sh, sm)) return 0;
    if (random_time) {
        if (!parse_hm(end_time, eh, em)) return 0;
        if (eh * 60 + em < sh * 60 + sm) return 0;
    } else {
        eh = sh; em = sm;
    }
    LocalTime nowLocal{};
    if (!utc_to_zone(zone, now_utc, nowLocal)) return 0;
    std::wstring today = zone_date_string(nowLocal);
    int nowMin = nowLocal.hour * 60 + nowLocal.minute;
    if (previous_planned != 0) {
        LocalTime pLocal{};
        if (utc_to_zone(zone, previous_planned, pLocal)) {
            std::wstring pd = zone_date_string(pLocal);
            if (last_send_date != today && pd == today) return previous_planned;
            if (last_send_date == today && pd == shift_date_string(today, 1)) return previous_planned;
        }
    }
    int startMin = sh * 60 + sm, endMin = eh * 60 + em;
    auto pick = [&](const std::wstring& date, int lowMin, int highMin) -> int64_t {
        int minute = random_time ? random_minute_inclusive(lowMin, highMin) : startMin;
        int64_t utc = 0;
        if (!plan_utc_for_minute(zone, date, minute, utc)) return 0;
        return utc;
    };
    if (last_send_date == today) return pick(shift_date_string(today, 1), startMin, endMin);
    if (!random_time) {
        int64_t utc = 0;
        if (!plan_utc_for_minute(zone, today, startMin, utc)) return 0;
        return utc;
    }
    if (nowMin > endMin) return pick(shift_date_string(today, 1), startMin, endMin);
    int minute = random_minute_inclusive(std::max(startMin, nowMin), endMin);
    int64_t utc = 0;
    if (!plan_utc_for_minute(zone, today, minute, utc)) return 0;
    return utc;
}

int minute_of_day_zone(const std::wstring& zone, int64_t utc, int& minute_out, std::wstring& date_out) {
    LocalTime local{};
    if (!utc_to_zone(zone, utc, local)) return -1;
    minute_out = local.hour * 60 + local.minute;
    date_out = zone_date_string(local);
    return minute_out;
}

#endif

bool should_fire_entry(const Entry& en, int64_t now_utc) {
    int sh = 0, sm = 0, eh = 0, em = 0;
    if (!parse_hm(en.start_time, sh, sm)) return false;
    int nowMin = 0; std::wstring today;
    if (minute_of_day_zone(en.zone, now_utc, nowMin, today) < 0) return false;
    if (en.last_send_date == today) return false;
    if (!en.random_time) {
        int64_t target = 0;
        if (!plan_utc_for_minute(en.zone, today, sh * 60 + sm, target)) return false;
        return now_utc >= target;
    }
    if (!parse_hm(en.end_time, eh, em)) return false;
    int startMin = sh * 60 + sm, endMin = eh * 60 + em;
    if (nowMin < startMin || nowMin > endMin) return false;
    if (en.planned_utc != 0) return now_utc >= en.planned_utc;
    return true;
}

} // namespace tgc
