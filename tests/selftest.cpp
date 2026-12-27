#include "../src/util.hpp"
#include "../src/mtproto.hpp"
#include "../src/telegram.hpp"
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

using namespace tgc;

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { std::printf("FAIL: %s\n", msg); failures++; } else { std::printf("ok: %s\n", msg); } } while (0)
static Bytes as_bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }

#include "../src/config.hpp"
#include <windows.h>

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
            auto t0 = GetTickCount64();
            Bytes pong = m.invoke(makePingDelay(12345, 300));
            std::printf("ping ctor=0x%08x len=%zu took=%llums\n", pong.size() >= 4 ? rd32(pong.data()) : 0, pong.size(), (unsigned long long)(GetTickCount64() - t0));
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
    wchar_t buf[4096];
    std::string hex;
    if (GetEnvironmentVariableW(L"TGC_AUTH_HEX", buf, 4096) > 0) hex = wide_to_utf8(buf);
    if (hex.empty()) { std::printf("no TGC_AUTH_HEX\n"); return 2; }
    AuthState st;
    st.auth_key = from_hex(hex);
    st.dc_id = GetEnvironmentVariableW(L"TGC_DC", buf, 4096) > 0 ? _wtoi(buf) : 5;
    if (GetEnvironmentVariableW(L"TGC_HOST", buf, 4096) > 0) st.host = wide_to_utf8(buf);
    else st.host = "91.108.56.149";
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
            std::printf("getself ok=%d id=%lld username=%s first=%s len=%zu\n", (int)ok, (long long)u.id, u.username.c_str(), u.first_name.c_str(), me.size());
        } catch (const RpcError& e) { std::printf("getself rpc error %d %s\n", e.code, e.text.c_str()); }
        m.close();
    } catch (const std::exception& e) { std::printf("session test fail: %s\n", e.what()); return 1; }
    return 0;
}

int main(int argc, char** argv) {
    std::string mode = argc > 1 ? argv[1] : "unit";
    if (mode == "unit") return unit_tests();
    if (mode == "net") return net_test();
    if (mode == "session") return session_test();
    return 2;
}




