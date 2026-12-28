#include "scheduler.hpp"
#include "config.hpp"
#include "util.hpp"
#include <algorithm>
#include <cwctype>
#include <ctime>

namespace tgc {

struct ZoneMapping {
    const wchar_t* iana;
    const wchar_t* win;
    const wchar_t* label;
};

#include "zonemap.inc"

int64_t now_unix_seconds() {
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

std::wstring current_zone_key() {
    DYNAMIC_TIME_ZONE_INFORMATION dtz{};
    if (GetDynamicTimeZoneInformation(&dtz) != TIME_ZONE_ID_INVALID && dtz.TimeZoneKeyName[0]) {
        for (const auto& m : kZoneMap) if (_wcsicmp(m.win, dtz.TimeZoneKeyName) == 0) return m.iana;
        return dtz.TimeZoneKeyName;
    }
    return L"Asia/Shanghai";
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
        if (_wcsicmp(m.iana, key.c_str()) == 0) return &m;
    }
    for (const auto& m : kZoneMap) {
        if (_wcsicmp(m.win, key.c_str()) == 0) return &m;
    }
    return nullptr;
}

std::wstring zone_short_label(const std::wstring& key) {
    const ZoneMapping* m = find_zone(key);
    return m ? m->label : key;
}

static SYSTEMTIME unix_to_systemtime(int64_t utc) {
    ULARGE_INTEGER u;
    u.QuadPart = (ULONGLONG)utc * 10000000ULL + 116444736000000000ULL;
    FILETIME ft{ u.LowPart, u.HighPart };
    SYSTEMTIME st{};
    FileTimeToSystemTime(&ft, &st);
    return st;
}

bool utc_to_zone(const std::wstring& zone, int64_t utc, SYSTEMTIME& local) {
    const ZoneMapping* m = find_zone(zone);
    if (!m) return false;
    DYNAMIC_TIME_ZONE_INFORMATION dtz{};
    wcsncpy_s(dtz.TimeZoneKeyName, m->win, _TRUNCATE);
    SYSTEMTIME utcSt = unix_to_systemtime(utc);
    return SystemTimeToTzSpecificLocalTimeEx(&dtz, &utcSt, &local) != FALSE;
}

bool zone_to_utc(const std::wstring& zone, const SYSTEMTIME& local, int64_t& utc) {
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

std::wstring zone_date_string(const SYSTEMTIME& local) {
    wchar_t buf[32];
    swprintf_s(buf, L"%04d-%02d-%02d", local.wYear, local.wMonth, local.wDay);
    return buf;
}

bool parse_date_string(const std::wstring& date, SYSTEMTIME& out) {
    int y = 0, m = 0, d = 0;
    if (swscanf_s(date.c_str(), L"%d-%d-%d", &y, &m, &d) != 3) return false;
    if (y < 2000 || y > 9999 || m < 1 || m > 12 || d < 1 || d > 31) return false;
    out = SYSTEMTIME{};
    out.wYear = (WORD)y; out.wMonth = (WORD)m; out.wDay = (WORD)d;
    return true;
}

std::wstring shift_date_string(const std::wstring& date, int days) {
    SYSTEMTIME st{};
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
    SYSTEMTIME local{};
    if (!utc_to_zone(zone, now_unix_seconds(), local)) return today_local_date();
    return zone_date_string(local);
}

bool plan_utc_for_minute(const std::wstring& zone, const std::wstring& local_date, int minute_of_day, int64_t& utc_out) {
    SYSTEMTIME st{};
    if (!parse_date_string(local_date, st)) return false;
    if (minute_of_day < 0 || minute_of_day >= 24 * 60) return false;
    st.wHour = (WORD)(minute_of_day / 60);
    st.wMinute = (WORD)(minute_of_day % 60);
    st.wSecond = 0;
    st.wMilliseconds = 0;
    if (!zone_to_utc(zone, st, utc_out)) return false;
    // 校验落点：夏令时跳过的本地时间会被映射到别的分钟，顺延到下一个有效分钟
    SYSTEMTIME back{};
    if (utc_to_zone(zone, utc_out, back) && back.wYear == st.wYear && back.wMonth == st.wMonth && back.wDay == st.wDay && back.wHour == st.wHour && back.wMinute == st.wMinute) return true;
    for (int add = 1; add <= 180 && minute_of_day + add < 24 * 60; add++) {
        SYSTEMTIME probe = st;
        int total = minute_of_day + add;
        probe.wHour = (WORD)(total / 60);
        probe.wMinute = (WORD)(total % 60);
        int64_t ut = 0;
        if (!zone_to_utc(zone, probe, ut)) continue;
        SYSTEMTIME got{};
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
    SYSTEMTIME nowLocal{};
    if (!utc_to_zone(zone, now_utc, nowLocal)) return 0;
    std::wstring today = zone_date_string(nowLocal);
    int nowMin = nowLocal.wHour * 60 + nowLocal.wMinute;
    if (previous_planned != 0) {
        SYSTEMTIME pLocal{};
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
    SYSTEMTIME local{};
    if (!utc_to_zone(zone, utc, local)) return -1;
    minute_out = local.wHour * 60 + local.wMinute;
    date_out = zone_date_string(local);
    return minute_out;
}

bool should_fire_entry(const Entry& en, int64_t now_utc) {
    if (en.last_send_date == today_for_zone(en.zone)) return false;
    int sh = 0, sm = 0, eh = 0, em = 0;
    if (!parse_hm(en.start_time, sh, sm)) return false;
    int nowMin = 0; std::wstring today;
    if (minute_of_day_zone(en.zone, now_utc, nowMin, today) < 0) return false;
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
