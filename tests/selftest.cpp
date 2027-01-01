#include "../src/util.hpp"
#include "../src/mtproto.hpp"
#include "../src/telegram.hpp"
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <iostream>
#include <string>
#include <vector>

using namespace tgc;

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("FAIL: %s\n", msg); failures++; } else { std::printf("ok: %s\n", msg); } } while (0)
static Bytes as_bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }

#include "../src/config.hpp"
#include "../src/profile.hpp"
#include "../src/scheduler.hpp"
#include <filesystem>
#include <cstdio>

static int64_t utc_of(int y, int mo, int d, int h, int mi) {
    wchar_t date[32];
    std::swprintf(date, 32, L"%04d-%02d-%02d", y, mo, d);
    int64_t u = 0;
    plan_utc_for_minute(L"UTC", date, h * 60 + mi, u);
    return u;
}

static int scheduler_tests() {
    auto zones = available_zones();
    CHECK(zones.size() >= 100, "zone list loaded");
    CHECK(zone_short_label(L"Asia/Shanghai").find(L"UTC+08:00") != std::wstring::npos, "shanghai label offset");
    CHECK(zone_short_label(L"America/New_York").find(L"UTC-05:00") != std::wstring::npos, "new york label offset");
    int64_t u = 0;
    CHECK(plan_utc_for_minute(L"Asia/Shanghai", L"2026-12-28", 9 * 60, u) && u == utc_of(2026, 12, 28, 1, 0), "shanghai 09:00 is 01:00 UTC");
    LocalTime local{};
    CHECK(utc_to_zone(L"Asia/Shanghai", u, local) && local_hour(local) == 9 && local_minute(local) == 0 && local_day(local) == 28, "shanghai roundtrip");
    CHECK(plan_utc_for_minute(L"America/New_York", L"2026-07-01", 9 * 60, u) && u == utc_of(2026, 7, 1, 13, 0), "new york summer EDT 09:00 is 13:00 UTC");
    CHECK(plan_utc_for_minute(L"America/New_York", L"2026-01-15", 9 * 60, u) && u == utc_of(2026, 1, 15, 14, 0), "new york winter EST 09:00 is 14:00 UTC");
    CHECK(plan_utc_for_minute(L"Europe/London", L"2026-07-01", 9 * 60, u) && u == utc_of(2026, 7, 1, 8, 0), "london BST 09:00 is 08:00 UTC");
    CHECK(plan_utc_for_minute(L"UTC", L"2026-12-28", 9 * 60, u) && u == utc_of(2026, 12, 28, 9, 0), "utc 09:00");
    // 2026-03-08 02:30 在纽约不存在（夏令时跳到 03:00）
    CHECK(plan_utc_for_minute(L"America/New_York", L"2026-03-08", 2 * 60 + 30, u), "dst gap still resolves");
    CHECK(utc_to_zone(L"America/New_York", u, local) && local_hour(local) == 3 && local_minute(local) == 0, "dst gap shifts to 03:00");

    int64_t now = utc_of(2026, 12, 28, 0, 0); // 上海 08:00
    int64_t p = plan_entry_utc(L"Asia/Shanghai", false, L"09:00", L"09:00", L"", 0, now);
    CHECK(p == utc_of(2026, 12, 28, 1, 0), "fixed today 09:00 planned");
    p = plan_entry_utc(L"Asia/Shanghai", false, L"09:00", L"09:00", L"", p, now);
    CHECK(p == utc_of(2026, 12, 28, 1, 0), "existing plan kept");
    p = plan_entry_utc(L"Asia/Shanghai", false, L"09:00", L"09:00", L"2026-12-28", 0, now);
    CHECK(p == utc_of(2026, 12, 29, 1, 0), "sent today plans tomorrow");
    for (int i = 0; i < 32; i++) {
        int64_t r = plan_entry_utc(L"Asia/Shanghai", true, L"09:00", L"09:30", L"", 0, now);
        LocalTime rl{};
        bool ok = utc_to_zone(L"Asia/Shanghai", r, rl) && local_year(rl) == 2026 && local_month(rl) == 12 && local_day(rl) == 28 && local_hour(rl) == 9 && local_minute(rl) >= 0 && local_minute(rl) <= 30;
        if (!ok) { CHECK(false, "random within 09:00-09:30"); break; }
        if (i == 31) CHECK(true, "random within 09:00-09:30");
    }
    // 落在范围内但未到计划时间不触发；过了计划时间且仍在范围内触发
    Entry en;
    en.zone = L"Asia/Shanghai"; en.random_time = true; en.start_time = L"09:00"; en.end_time = L"09:30";
    en.planned_utc = utc_of(2026, 12, 28, 1, 10); // 09:10
    CHECK(!should_fire_entry(en, utc_of(2026, 12, 28, 1, 5)), "random not yet due");
    CHECK(should_fire_entry(en, utc_of(2026, 12, 28, 1, 12)), "random due in window");
    CHECK(!should_fire_entry(en, utc_of(2026, 12, 28, 1, 40)), "random past window not fired");
    en.random_time = false; en.start_time = L"09:00"; en.end_time = L"09:00"; en.planned_utc = utc_of(2026, 12, 28, 1, 0);
    CHECK(should_fire_entry(en, utc_of(2026, 12, 28, 3, 0)), "fixed catch-up after missed time");
    CHECK(!should_fire_entry(en, utc_of(2026, 12, 28, 0, 30)), "fixed not before time");
    en.last_send_date = L"2026-12-28";
    CHECK(!should_fire_entry(en, utc_of(2026, 12, 28, 3, 0)), "already sent today skipped");
    // 跨时区：现在上海 08:00 = 纽约前一天 19:00，纽约 09:00 应安排到当天纽约日期
    int64_t pny = plan_entry_utc(L"America/New_York", false, L"09:00", L"09:00", L"", 0, now);
    LocalTime nl{};
    CHECK(utc_to_zone(L"America/New_York", pny, nl) && local_day(nl) == 27 && local_hour(nl) == 9 && local_month(nl) == 12, "zone-local date used for planning");
    return failures == 0 ? 0 : 1;
}

static int profile_tests() {
    namespace fs = std::filesystem;
    const int before = failures;
    std::string oldVal;
    bool hadOld = false;
#ifdef _WIN32
    wchar_t oldBuf[4096];
    DWORD oldN = GetEnvironmentVariableW(L"LOCALAPPDATA", oldBuf, 4096);
    if (oldN > 0 && oldN < 4096) { hadOld = true; oldVal = wide_to_utf8(std::wstring(oldBuf, oldN)); }
#else
    const char* oldEnv = getenv("XDG_CONFIG_HOME");
    if (oldEnv) { hadOld = true; oldVal = oldEnv; }
#endif
    fs::path tmp = fs::current_path() / ("tgac_profile_" + make_entry_id().substr(0, 12));
    std::error_code ec;
    fs::create_directories(tmp, ec);
    if (ec) { CHECK(false, "profile temp dir"); return 1; }
#ifdef _WIN32
    SetEnvironmentVariableW(L"LOCALAPPDATA", tmp.wstring().c_str());
#else
    setenv("XDG_CONFIG_HOME", tmp.string().c_str(), 1);
#endif

    std::string tid;
    std::string id2;
    {
        AccountManager mgr(true);
        auto accts = mgr.accounts();
        CHECK(accts.size() == 1 && accts[0].id == kDefaultAccountId, "profile default account");
        CHECK(config_path() != config_path("second"), "profile account config path isolated");
        MessageTemplate t;
        t.name = L"签到";
        t.target = L"@bot";
        t.message = L"/checkin";
        t.start_time = L"09:00";
        t.zone = L"UTC";
        tid = mgr.createTemplate(t);
        CHECK(!tid.empty(), "profile create template");
        auto tpls = mgr.templates();
        CHECK(tpls.size() == 1 && tpls[0].id == tid && tpls[0].zone == L"UTC", "profile template persisted");
        CHECK(mgr.createAccount(L"小号", id2) && id2 != kDefaultAccountId, "profile create account");
        CHECK(mgr.accounts().size() == 2, "profile account count");
        CHECK(config_path(id2) != config_path(), "profile account config path isolated after create");
        CHECK(mgr.renameAccount(id2, L"工作号"), "profile rename account");
        mgr.startAll();
        std::string err;
        CHECK(mgr.addTemplateToAccount(tid, id2, err), "profile apply template to second account");
        CHECK(mgr.addTemplateToAccount(tid, kDefaultAccountId, err), "profile apply template to default account");
        mgr.worker(id2)->waitIdle(2000);
        mgr.worker(kDefaultAccountId)->waitIdle(2000);
        AppConfig c2;
        CHECK(load_config(c2, id2) && c2.entries.size() == 2, "profile second account entries saved");
        bool found = false;
        for (const auto& en : c2.entries) {
            if (en.template_id == tid && en.target == L"@bot" && en.message == L"/checkin" && en.zone == L"UTC") found = true;
        }
        CHECK(found, "profile template entry fields");
        AppConfig c1;
        CHECK(load_config(c1) && c1.entries.size() == 2, "profile default account entries saved");
        mgr.stopAll();
    }
    {
        AccountManager mgr(true);
        auto accts = mgr.accounts();
        CHECK(accts.size() == 2, "profile reload accounts");
        CHECK(accts.size() == 2 && accts[1].label == L"工作号", "profile reload account label");
        auto tpls = mgr.templates();
        CHECK(tpls.size() == 1 && tpls[0].id == tid && tpls[0].name == L"签到", "profile reload templates");
        CHECK(mgr.deleteTemplate(tid), "profile delete template");
        CHECK(!mgr.deleteAccount(kDefaultAccountId), "profile default account cannot be deleted");
        if (accts.size() == 2) CHECK(mgr.deleteAccount(accts[1].id), "profile delete second account");
        mgr.stopAll();
    }
    {
        AccountManager mgr(true);
        CHECK(mgr.accounts().size() == 1, "profile delete account persisted");
        CHECK(mgr.templates().empty(), "profile delete template persisted");
    }

#ifdef _WIN32
    if (hadOld) SetEnvironmentVariableW(L"LOCALAPPDATA", utf8_to_wide(oldVal).c_str());
    else SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr);
#else
    if (hadOld) setenv("XDG_CONFIG_HOME", oldVal.c_str(), 1);
    else unsetenv("XDG_CONFIG_HOME");
#endif
    std::error_code ec2;
    fs::remove_all(tmp, ec2);
    return failures == before ? 0 : 1;
}

static int unit_tests() { std::setvbuf(stdout, nullptr, _IONBF, 0); std::printf("start unit\n");
    CHECK(to_hex(sha1(as_bytes("abc").data(), 3)) == std::string("a9993e364706816aba3e25717850c26c9cd0d89d"), "sha1 abc");
    CHECK(to_hex(sha256(as_bytes("abc").data(), 3)) == std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "sha256 abc");
    CHECK(pbkdf2_hmac_sha512(as_bytes("password"), as_bytes("salt"), 1, 64).size() == 64, "pbkdf2");
    Bytes key(32, 7), iv(32, 9);
    Bytes pt(32); for (int i = 0; i < 32; i++) pt[i] = (uint8_t)(i * 3 + 1);
    Bytes ct, back;
    CHECK(aes_ige_encrypt(key, iv, pt.data(), pt.size(), ct), "aes encrypt");
    CHECK(aes_ige_decrypt(key, iv, ct.data(), ct.size(), back), "aes decrypt");
    CHECK(to_hex(ct) == std::string("7123a54521db7a249b9ee2cfcd4239c02d98251bb489e71f392d8e9be7ae9184"), "aes vector"); CHECK(back == pt, "aes roundtrip");
    Bytes r = mod_pow_be(Bytes{ 2 }, Bytes{ 10 }, Bytes{ 0x03, 0xF1 });
    CHECK(r.size() == 1 && r[0] == 15, "modpow");
    CHECK(bn_cmp_be(Bytes{ 0, 5 }, Bytes{ 5 }) == 0, "bn_cmp");
    CHECK(base64url_nopad(Bytes{ 1, 2, 3 }) == std::string("AQID"), "b64url");
    scheduler_tests();
    profile_tests();
    return failures == 0 ? 0 : 1;
}

static int net_test() {
    MtProto m;
    try {
        m.connect();
        std::printf("handshake ok\n");
        Bytes cfg = m.invoke(makeGetConfig());
        std::printf("config ctor=0x%08x len=%zu\n", cfg.size() >= 4 ? rd32(cfg.data()) : 0, cfg.size());
        auto dcs = parse_config_dcs(cfg);
        m.auth().dc_options = dcs;
        if (save_session(m.auth())) std::printf("session saved\n");
        try {
            Bytes gs = m.invoke(makeGetState());
            std::printf("getstate ctor=0x%08x len=%zu\n", gs.size() >= 4 ? rd32(gs.data()) : 0, gs.size());
        } catch (const RpcError& e) { std::printf("getstate rpc error %d %s\n", e.code, e.text.c_str()); }
        catch (const std::exception& e) { std::printf("getstate fail %s\n", e.what()); }
        try {
            auto t0 = monotonic_ms();
            Bytes pong = m.invoke(makePingDelay(12345, 300));
            std::printf("ping ctor=0x%08x len=%zu took=%llums\n", pong.size() >= 4 ? rd32(pong.data()) : 0, pong.size(), (unsigned long long)(monotonic_ms() - t0));
        } catch (const std::exception& e) { std::printf("ping fail: %s\n", e.what()); }
        try {
            Bytes res = m.invoke(makeExportLoginToken());
            int64_t exp = 0; Bytes tok;
            if (parseLoginToken(res, exp, tok)) {
                std::printf("login token ok len=%zu expires=%lld\n", tok.size(), (long long)exp);
                std::printf("url tg://login?token=%s\n", ("tg://login?token=" + base64url_nopad(tok)).c_str());
            } else if (res.size() >= 4 && rd32(res.data()) == 0x068e9916u) {
                std::printf("migrate\n");
            } else {
                std::printf("export ctor=0x%08x len=%zu\n", res.size() >= 4 ? rd32(res.data()) : 0, res.size());
            }
        } catch (const RpcError& e) {
            std::printf("rpc error %d %s\n", e.code, e.text.c_str());
        }
        m.close();
    } catch (const std::exception& e) {
        std::printf("net fail: %s\n", e.what());
        return 1;
    }
    return 0;
}

static int session_test() {
    std::string hex;
#ifdef _WIN32
    wchar_t buf[4096];
    if (GetEnvironmentVariableW(L"TGC_AUTH_HEX", buf, 4096) > 0) hex = wide_to_utf8(buf);
#else
    const char* envHex = getenv("TGC_AUTH_HEX");
    if (envHex) hex = envHex;
#endif
    if (hex.empty()) { std::printf("no TGC_AUTH_HEX\n"); return 2; }
    AuthState st;
    st.auth_key = from_hex(hex);
#ifdef _WIN32
    st.dc_id = GetEnvironmentVariableW(L"TGC_DC", buf, 4096) > 0 ? _wtoi(buf) : 5;
    if (GetEnvironmentVariableW(L"TGC_HOST", buf, 4096) > 0) st.host = wide_to_utf8(buf);
#else
    const char* envDc = getenv("TGC_DC");
    st.dc_id = envDc ? atoi(envDc) : 5;
    const char* envHost = getenv("TGC_HOST");
    if (envHost) st.host = envHost;
#endif
    if (st.host.empty()) st.host = "91.108.56.149";
    st.port = 443;
    MtProto m;
    m.setAuth(st);
    try {
        m.connect();
        std::printf("connected dc=%d host=%s\n", st.dc_id, st.host.c_str());
        try {
            Bytes gs = m.invoke(makeGetState());
            std::printf("getstate ctor=0x%08x len=%zu\n", gs.size() >= 4 ? rd32(gs.data()) : 0, gs.size());
        } catch (const RpcError& e) { std::printf("getstate rpc error %d %s\n", e.code, e.text.c_str()); }
        try {
            Bytes me = m.invoke(makeGetSelf());
            SelfUser u;
            bool ok = parseUsersFirst(me, u);
            std::printf("getself ok=%d id=%lld username=%s first=%s len=%zu\n", (int)ok, (long long)u.id, u.username.c_str(), u.first_name.c_str(), me.size()); std::printf("  self hex=%s\n", to_hex(me).c_str());
        } catch (const RpcError& e) { std::printf("getself rpc error %d %s\n", e.code, e.text.c_str()); }
        const char* probes[] = { "zakadeep_bot", "Qxyz1337" };
        for (const char* probe : probes) {
            try {
                Bytes rr = m.invoke(makeResolveUsername(probe));
                std::printf("resolve %s len=%zu ctor=0x%08x\n", probe, rr.size(), rr.size() >= 4 ? rd32(rr.data()) : 0); std::printf("  hex=%s\n", to_hex(rr).c_str());
                Peer p;
                bool ok = parseResolvedPeer(rr, p);
                std::printf("  parse ok=%d kind=%d id=%lld access=%lld username=%s title=%s\n", (int)ok, p.kind, (long long)p.id, (long long)p.access_hash, p.username.c_str(), p.title.c_str());
            } catch (const RpcError& e) { std::printf("resolve %s rpc error %d %s\n", probe, e.code, e.text.c_str()); }
            catch (const std::exception& e) { std::printf("resolve %s fail %s\n", probe, e.what()); }
        }
        m.close();
    } catch (const std::exception& e) { std::printf("session test fail: %s\n", e.what()); return 1; }
    return 0;
}

static int parser_test() {
    const char* bot = "d97a077f2217515979735e0d0200000015c4b51c0000000015c4b51c0100000083ccb8b12bc000021010000079735e0d02000000ee840197f02ef9270f5a616b61204149202d20407a616b610c7a616b61646565705f626f7400000006f7d182020000001d136b1b664e28570e010808d50b890e493de8a28a43670005000000920000007c3f0c00";
    const char* self = "15c4b51c0100000083ccb8b17b0400021000000086b916fc010000009cd1315f3e2d1563065178797a313700085178797a313333370000000d38383031383136313134343639000006f7d182020000007e0f6b1b05ac38560f010808b68a1b0173ebed8a28a2981f050000003f708c0049ec316b";
    Peer p;
    bool ok = parseResolvedPeer(from_hex(bot), p);
    std::printf("bot parse ok=%d kind=%d id=%lld access=%lld username=%s title=%s\n", (int)ok, p.kind, (long long)p.id, (long long)p.access_hash, p.username.c_str(), p.title.c_str());
    SelfUser me;
    bool ok2 = parseUsersFirst(from_hex(self), me);
    std::printf("self parse ok=%d id=%lld username=%s first=%s\n", (int)ok2, (long long)me.id, me.username.c_str(), me.first_name.c_str());
    return (ok && ok2) ? 0 : 1;
}

static int config_test() {
    AppConfig cfg;
    bool loaded = load_config(cfg);
    std::printf("loaded=%d entries=%zu\n", (int)loaded, cfg.entries.size());
    if (!cfg.entries.empty()) {
        const Entry& e = cfg.entries[0];
        std::printf("first target=%s message=%s random=%d start=%s end=%s zone=%s planned=%lld\n", wide_to_utf8(e.target).c_str(), wide_to_utf8(e.message).c_str(), (int)e.random_time, wide_to_utf8(e.start_time).c_str(), wide_to_utf8(e.end_time).c_str(), wide_to_utf8(e.zone).c_str(), (long long)e.planned_utc);
    }
    Entry e2;
    e2.id = make_entry_id();
    e2.target = L"@second_bot";
    e2.message = L"/hello world";
    e2.random_time = true;
    e2.start_time = L"22:00";
    e2.end_time = L"22:30";
    e2.zone = L"America/New_York";
    cfg.entries.push_back(e2);
    if (!save_config(cfg)) { std::printf("save failed\n"); return 1; }
    AppConfig back;
    load_config(back);
    std::printf("reloaded entries=%zu second zone=%s random=%d\n", back.entries.size(), back.entries.size() > 1 ? wide_to_utf8(back.entries[1].zone).c_str() : "", back.entries.size() > 1 ? (int)back.entries[1].random_time : -1);
    return (back.entries.size() == 2 && back.entries[1].zone == L"America/New_York" && back.entries[1].random_time) ? 0 : 1;
}

static int pyimport_test() {
    AuthState st;
    bool ok = import_python_session(st);
    std::printf("import ok=%d dc=%d host=%s port=%d keylen=%zu\n", (int)ok, st.dc_id, st.host.c_str(), st.port, st.auth_key.size());
    return ok && st.auth_key.size() == 256 ? 0 : 1;
}

int main(int argc, char** argv) {
    std::string mode = argc > 1 ? argv[1] : "unit";
    if (mode == "unit") return unit_tests();
    if (mode == "net") return net_test();
    if (mode == "session") return session_test();
    if (mode == "parser") return parser_test();
    if (mode == "config") return config_test();
    if (mode == "pyimport") return pyimport_test();
    return 2;
}

