#pragma once
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace tgc {

struct Entry;

struct ZoneOption {
    std::wstring key;
    std::wstring label;
    std::wstring shortLabel;
};

int64_t now_unix_seconds();
std::wstring current_zone_key();

// Windows 时区 ID 列表，UTC 排在最前
std::vector<ZoneOption> available_zones();
std::wstring zone_short_label(const std::wstring& key);

bool utc_to_zone(const std::wstring& zone, int64_t utc, SYSTEMTIME& local);
bool zone_to_utc(const std::wstring& zone, const SYSTEMTIME& local, int64_t& utc);

std::wstring zone_date_string(const SYSTEMTIME& local);
bool parse_date_string(const std::wstring& date, SYSTEMTIME& out);
std::wstring shift_date_string(const std::wstring& date, int days);
std::wstring today_for_zone(const std::wstring& zone);

// 指定时区本地日期上的 HH:MM 转 UTC；落在夏令时跳过的本地时间时顺延到下一个有效分钟
bool plan_utc_for_minute(const std::wstring& zone, const std::wstring& local_date, int minute_of_day, int64_t& utc_out);

// 计算条目下一次发送 UTC；保留当天/明天已有计划，固定时间已过按补发处理，随机范围已过按当前时间补发
int64_t plan_entry_utc(const std::wstring& zone, bool random_time, const std::wstring& start_time, const std::wstring& end_time,
    const std::wstring& last_send_date, int64_t previous_planned, int64_t now_utc);
bool should_fire_entry(const Entry& en, int64_t now_utc);
int minute_of_day_zone(const std::wstring& zone, int64_t utc, int& minute_out, std::wstring& date_out);

} // namespace tgc
