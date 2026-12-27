#include "telegram.hpp"
#include "tl.hpp"
#include <cstring>
#include <algorithm>
#include <stdexcept>

namespace tgc {

// 跳过任意嵌套 TL 对象
struct ObjSkipper : public Reader {
    using Reader::Reader;

    void skiplong(int64_t) {}
    void vec() {
        int32_t c = i32();
        if (c != 0x1cb5c415) { pos_rewind(c); return; }
        int32_t n = i32();
        for (int i = 0; i < n; i++) object();
    }
    void pos_rewind(int32_t /*count*/) {}

    void object() {
        uint32_t c = u32();
        switch (c) {
        case 0x997275b5u: case 0xbc799737u: return;
        case 0x82d1f706u: { int32_t f = i32(); u64(); if (f & 2) bytes(); i32(); return; }
        case 0x4f11bae1u: return;
        case 0xedb93949u: case 0x008c703fu: case 0x7b197dc8u: case 0x541a1d1au: case 0x65899777u: case 0x09d05049u:
            return;
        case 0xe7ff068au: { int32_t f = i32(); u64(); if (f & 1) i32(); return; }
        case 0x2de11aaeu: return;
        case 0x7184603bu: { int32_t f = i32(); u64(); u64(); str(); str(); u64(); i32(); i32(); i32(); i32(); if (f & 1) i32(); return; }
        case 0xd072acb4u: str(); str(); str(); return;
        case 0xb4073647u: i32(); str(); return;
        case 0xb54b5acfu: { int32_t f = i32(); if (f & 1) i32(); if (f & 2) u64(); return; }
        case 0xb9c0639au: {
            int32_t f = i32(); u64(); u64(); u64(); i32();
            vec_ints(); if (f & 1) i32(); if (f & 2) vec_ints(); return;
        }
        case 0x5fb224d5u: i32(); return;
        case 0x9f120418u: i32(); i32(); return;
        case 0x1c6e1c11u: { int32_t f = i32(); u64(); if (f & 2) bytes(); i32(); return; }
        case 0x37c1011cu: return;
        case 0x2331b22du: return;
        case 0xfb197a65u: {
            int32_t f = i32(); u64(); u64(); bytes(); i32();
            int32_t n = i32(); if (n == 0x1cb5c415) n = i32();
            for (int i = 0; i < n; i++) object();
            if (f & 2) { int32_t vs = i32(); if (vs == 0x1cb5c415) vs = i32(); for (int i = 0; i < vs; i++) object(); }
            i32(); return;
        }
        case 0x75c78e60u: str(); i32(); i32(); i32(); return;
        case 0x0e17e23cu: str(); return;
        case 0xfa3efb95u: str(); i32(); i32(); vec_ints(); return;
        case 0x021e1ad6u: str(); i32(); i32(); bytes(); return;
        case 0xd8214d41u: str(); bytes(); return;
        case 0x711d692du: { int32_t f = i32(); if (f & 2) i32(); return; }
        case 0x8fd4c4d8u: {
            int32_t f = i32(); u64(); u64(); bytes(); i32(); str(); u64();
            if (f & 1) vec_any();
            if (f & 2) vec_any();
            i32(); vec_any(); return;
        }
        case 0xa437c3edu: { u64(); int32_t f = i32(); u64(); str(); object(); if (f & 4) object(); return; }
        case 0xe0804116u: { u64(); int32_t f = i32(); if (f & 4) object(); return; }
        case 0x1c570ed1u: { str(); u64(); i32(); str(); vec_any(); return; }
        case 0xb2a2f663u: { int32_t f = i32(); u64(); u64(); u64(); if (f & 1) i32(); return; }
        case 0xeafc32bcu: return;
        case 0x52928bcau: i32(); return;
        case 0x661d4037u: vec_any(); return;
        case 0x1b2286b8u: str(); return;
        case 0x8935fc73u: u64(); return;
        case 0x523da4ebu: return;
        case 0x9852d6d2u: i32(); str(); str(); return;
        case 0xc7b57ce6u: str(); str(); return;
        case 0xf72e0ed9u: u64(); u64(); object(); return;
        case 0x145ade0bu: u64(); u32(); return;
        case 0x1cb5c415u: { int32_t n = i32(); for (int i = 0; i < n; i++) object(); return; }
        default: throw TlError("unknown tl constructor in object");
        }
    }
    void vec_ints() {
        int32_t n = i32();
        if (n == 0x1cb5c415) n = i32();
        for (int i = 0; i < n; i++) i32();
    }
    void vec_any() {
        int32_t n = i32();
        if (n == 0x1cb5c415) n = i32();
        for (int i = 0; i < n; i++) object();
    }
};

// 解析指定类型对象并推进游标
static void skip_object(Reader& parent) {
    ObjSkipper sk(parent.cur(), parent.remaining());
    sk.object();
    parent.skip(parent.remaining() - sk.remaining());
}

struct ParsedUser { int64_t id = 0; int64_t access_hash = 0; std::string first, last, username; bool bot = false; };

static ParsedUser parse_user_obj(Reader& r) {
    if (r.u32() != 0xb1b8cc83u) throw TlError("expected User");
    ParsedUser u;
    int32_t f = r.i32();
    int32_t f2 = r.i32();
    u.bot = (f & 16384) != 0;
    u.id = r.i64();
    if (f & 1) u.access_hash = r.i64();
    if (f & 2) u.first = r.str();
    if (f & 4) u.last = r.str();
    if (f & 8) u.username = r.str();
    if (f & 16) r.str();
    if (f & 32) skip_object(r);
    if (f & 64) skip_object(r);
    if (f & 16384) r.i32();
    if (f & 262144) { int32_t n = r.i32(); if (n == 0x1cb5c415) n = r.i32(); for (int i = 0; i < n; i++) skip_object(r); }
    if (f & 524288) r.str();
    if (f & 4194304) r.str();
    if (f & 1073741824) skip_object(r);
    if (f2 & 1) { int32_t n = r.i32(); if (n == 0x1cb5c415) n = r.i32(); for (int i = 0; i < n; i++) skip_object(r); }
    if (f2 & 32) skip_object(r);
    if (f2 & 256) skip_object(r);
    if (f2 & 512) skip_object(r);
    if (f2 & 4096) r.i32();
    if (f2 & 16384) r.i64();
    if (f2 & 32768) r.i64();
    if (f2 & 2097152) r.i64();
    return u;
}

struct ParsedChannel { int64_t id = 0; int64_t access_hash = 0; std::string title, username; };

static ParsedChannel parse_channel_obj(Reader& r) {
    if (r.u32() != 0x7ad15240u) throw TlError("expected Channel");
    ParsedChannel ch;
    int32_t f = r.i32();
    int32_t f2 = r.i32();
    ch.id = r.i64();
    if (f & 8192) ch.access_hash = r.i64();
    ch.title = r.str();
    if (f & 64) ch.username = r.str();
    skip_object(r); // photo
    r.i32(); // date
    if (f & 512) { int32_t n = r.i32(); if (n == 0x1cb5c415) n = r.i32(); for (int i = 0; i < n; i++) skip_object(r); }
    if (f & 16384) skip_object(r);
    if (f & 32768) skip_object(r);
    if (f & 262144) skip_object(r);
    if (f & 131072) r.i32();
    if (f2 & 1) { int32_t n = r.i32(); if (n == 0x1cb5c415) n = r.i32(); for (int i = 0; i < n; i++) skip_object(r); }
    if (f2 & 16) skip_object(r);
    if (f2 & 128) skip_object(r);
    if (f2 & 256) skip_object(r);
    if (f2 & 512) skip_object(r);
    if (f2 & 1024) r.i32();
    if (f2 & 2048) r.i32();
    if (f2 & 8192) r.i64();
    if (f2 & 16384) r.i64();
    if (f2 & 262144) r.i64();
    if (f2 & 1048576) r.i64();
    if (f2 & 4194304) r.i32();
    return ch;
}

static bool parse_authorization_user(Reader& r, SelfUser& me) {
    if (r.u32() != 0x2ea2c0d4u) return false;
    int32_t f = r.i32();
    if (f & 2) r.i32();
    if (f & 1) r.i32();
    if (f & 4) r.bytes();
    if (r.u32() != 0xb1b8cc83u) return false;
    int32_t uf = r.i32();
    int32_t uf2 = r.i32();
    me = SelfUser{};
    me.id = r.i64();
    if (uf & 1) r.i64();
    if (uf & 2) me.first_name = r.str();
    if (uf & 4) r.str();
    if (uf & 8) me.username = r.str();
    (void)uf2;
    return true;
}

std::string make_username_from(const std::string& input) {
    std::string s = input;
    while (!s.empty() && (s.front() == '@' || s.front() == ' ')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    if (s.rfind("https://t.me/", 0) == 0) s = s.substr(13);
    else if (s.rfind("http://t.me/", 0) == 0) s = s.substr(12);
    else if (s.rfind("t.me/", 0) == 0) s = s.substr(5);
    auto q = s.find('?');
    if (q != std::string::npos) s = s.substr(0, q);
    return s;
}

bool parseLoginToken(const Bytes& res, int64_t& expires, Bytes& token) {
    if (res.size() < 4 || rd32(res.data()) != 0x629f1980u) return false;
    try {
        Reader r(res); r.u32();
        expires = r.i32();
        token = r.bytes();
        return !token.empty();
    } catch (...) { return false; }
}

bool parseLoginTokenMigrate(const Bytes& res, int& dc, Bytes& token) {
    if (res.size() < 4 || rd32(res.data()) != 0x068e9916u) return false;
    try {
        Reader r(res); r.u32();
        dc = r.i32();
        token = r.bytes();
        return true;
    } catch (...) { return false; }
}

bool parseLoginTokenSuccess(const Bytes& res, SelfUser& me) {
    return parseLoginTokenSuccessAny(res, me);
}

bool parseLoginTokenSuccessAny(const Bytes& res, SelfUser& me) {
    if (res.size() < 4 || rd32(res.data()) != 0x390d5c5eu) return false;
    try {
        Reader r(res); r.u32();
        return parse_authorization_user(r, me);
    } catch (...) { return false; }
}

bool parseResolvedPeer(const Bytes& res, Peer& out) {
    if (res.size() < 4 || rd32(res.data()) != 0x7f077ad9u) return false;
    try {
        Reader r(res); r.u32();
        uint32_t pc = r.u32();
        if (pc == 0x59511722u) {
            out.kind = 0;
            out.id = r.i64();
        } else if (pc == 0x36c6019au) {
            out.kind = 1;
            out.id = r.i64();
        } else if (pc == 0xa2a5371eu) {
            out.kind = 2;
            out.id = r.i64();
        } else throw TlError("unknown peer");
        // chats
        int32_t n = r.i32(); if (n == 0x1cb5c415) n = r.i32();
        for (int i = 0; i < n; i++) {
            uint32_t c = r.u32();
            size_t startRemain = r.remaining() + 4;
            if (c == 0x7ad15240u) {
                Reader rr(r.cur() - 4, startRemain);
                ParsedChannel ch = parse_channel_obj(rr);
                r.skip(startRemain - rr.remaining());
                if (ch.id == out.id) { out.title = ch.title; out.username = ch.username; out.access_hash = ch.access_hash; }
            } else {
                Reader rr(r.cur() - 4, startRemain);
                ObjSkipper sk(rr.cur(), rr.remaining());
                sk.object();
                r.skip(startRemain - sk.remaining());
            }
        }
        n = r.i32(); if (n == 0x1cb5c415) n = r.i32();
        for (int i = 0; i < n; i++) {
            uint32_t c = r.u32();
            size_t startRemain = r.remaining() + 4;
            if (c == 0xb1b8cc83u) {
                Reader rr(r.cur() - 4, startRemain);
                ParsedUser u = parse_user_obj(rr);
                r.skip(startRemain - rr.remaining());
                if (u.id == out.id) {
                    out.title = (u.first + (u.last.empty() ? "" : " " + u.last));
                    out.username = u.username;
                    out.access_hash = u.access_hash;
                }
            } else {
                Reader rr(r.cur() - 4, startRemain);
                ObjSkipper sk(rr.cur(), rr.remaining());
                sk.object();
                r.skip(startRemain - sk.remaining());
            }
        }
        return out.id != 0;
    } catch (const std::exception&) { return false; }
}

Bytes makeExportLoginToken() {
    Writer w;
    w.ctor(0xb7e085feu);
    w.i32(MtProto::kApiId);
    w.str(MtProto::kApiHash);
    w.u32(0x1cb5c415u);
    w.i32(0);
    return w.b;
}

Bytes makeImportLoginToken(const Bytes& token) {
    Writer w;
    w.ctor(0x95ac5ce4u);
    w.bytes(token);
    return w.b;
}

Bytes makeGetState() {
    Writer w;
    w.ctor(0xedd4882au);
    return w.b;
}

Bytes makeGetPassword() {
    Writer w;
    w.ctor(0x548a30f5u);
    return w.b;
}

bool parseAuthorization(const Bytes& res, SelfUser& me) {
    try {
        Reader r(res);
        return parse_authorization_user(r, me);
    } catch (...) { return false; }
}

Bytes makeGetConfig() {
    Writer w;
    w.ctor(0xc4f9186bu);
    return w.b;
}

Bytes makePingDelay(int64_t pingId, int32_t disconnectDelay) {
    Writer w;
    w.ctor(0xf3427b8cu);
    w.i64(pingId);
    w.i32(disconnectDelay);
    return w.b;
}

Bytes makePing(int64_t pingId) {
    Writer w;
    w.ctor(0x7abe77ecu);
    w.i64(pingId);
    return w.b;
}

Bytes makeResolveUsername(const std::string& username) {
    Writer w;
    w.ctor(0x725afbbcu);
    w.i32(0);
    w.str(username);
    return w.b;
}

Bytes makeSendMessage(int64_t peerId, int64_t accessHash, int kind, const std::string& text, int64_t randomId) {
    Writer w;
    w.ctor(0xfef48f62u);
    w.i32(0);
    if (kind == 0) {
        w.ctor(0xdde8a54cu); // InputPeerUser
        w.i64(peerId);
        w.i64(accessHash);
    } else if (kind == 1) {
        w.ctor(0x35a95cb9u); // InputPeerChat
        w.i64(peerId);
    } else {
        w.ctor(0x27bcbbfcu); // InputPeerChannel
        w.i64(peerId);
        w.i64(accessHash);
    }
    w.str(text);
    w.i64(randomId);
    return w.b;
}

Bytes makeGetSelf() {
    Writer w;
    w.ctor(0x0d91a548u); // users.GetUsers
    w.u32(0x1cb5c415u);
    w.i32(1);
    w.ctor(0xf7c1b13fu); // InputUserSelf
    return w.b;
}

bool parseUsersFirst(const Bytes& res, SelfUser& me) {
    try {
        Reader r(res);
        int32_t n = r.i32();
        if (n == 0x1cb5c415) n = r.i32();
        for (int i = 0; i < n; i++) {
            uint32_t c = r.u32();
            if (c == 0xb1b8cc83u) {
                ParsedUser u = parse_user_obj(r);
                me = SelfUser{};
                me.id = u.id;
                me.username = u.username;
                me.first_name = u.first;
                return true;
            }
            return false;
        }
    } catch (...) {}
    return false;
}

bool parseRpcUpdates(const Bytes& res, int32_t& pts) {
    pts = 0;
    if (res.size() < 4) return false;
    uint32_t c = rd32(res.data());
    if (c == 0x74ae4240u) { // Updates
        try {
            Reader r(res); r.u32();
            int32_t n = r.i32(); if (n == 0x1cb5c415) n = r.i32();
            for (int i = 0; i < n; i++) skip_object(r);
            n = r.i32(); if (n == 0x1cb5c415) n = r.i32();
            for (int i = 0; i < n; i++) skip_object(r);
            Reader rr(r.cur(), r.remaining());
            rr.u32(); pts = rr.i32();
            return true;
        } catch (...) { return false; }
    }
    if (c == 0x9015e101u) return true; // UpdateShortSentMessage
    if (c == 0x78d4dec1u || c == 0x15051f54u) return true; // UpdateShort/UpdatesCombined
    try {
        Reader r(res);
        if (c == 0x1b0c3c29u) return true; // UpdateShortMessage
        return false;
    } catch (...) { return false; }
}

bool isAuthorizedResult(const Bytes& res) {
    return res.size() >= 4 && rd32(res.data()) == 0xa56c2a3eu;
}

bool parseAccountPassword(const Bytes& res, PasswordInfo& out) {
    if (res.size() < 4 || rd32(res.data()) != 0x957b50fbu) return false;
    try {
        Reader r(res); r.u32();
        int32_t flags = r.i32();
        out.hasPassword = (flags & 4) != 0;
        if (out.hasPassword) {
            if (r.u32() != 0x3a912d4au) return false;
            out.salt1 = r.bytes();
            out.salt2 = r.bytes();
            out.g = r.i32();
            out.p = r.bytes();
            out.srpB = r.bytes();
            out.srpId = r.i64();
        }
        if (flags & 8) out.hint = r.str();
        return true;
    } catch (...) { return false; }
}

static Bytes xor_bytes(const Bytes& a, const Bytes& b) {
    Bytes out(std::min(a.size(), b.size()));
    for (size_t i = 0; i < out.size(); i++) out[i] = a[i] ^ b[i];
    return out;
}

Bytes makeCheckPassword(const PasswordInfo& info, const std::string& password) {
    // hash1 = sha256(salt1 + password + salt1)
    Bytes h1in;
    h1in.insert(h1in.end(), info.salt1.begin(), info.salt1.end());
    h1in.insert(h1in.end(), password.begin(), password.end());
    h1in.insert(h1in.end(), info.salt1.begin(), info.salt1.end());
    Bytes hash1 = sha256(h1in.data(), h1in.size());
    Bytes h2in;
    h2in.insert(h2in.end(), info.salt2.begin(), info.salt2.end());
    h2in.insert(h2in.end(), hash1.begin(), hash1.end());
    h2in.insert(h2in.end(), info.salt2.begin(), info.salt2.end());
    Bytes hash2 = sha256(h2in.data(), h2in.size());
    Bytes hash3 = pbkdf2_hmac_sha512(hash2, info.salt1, 100000, 64);
    Bytes h4in;
    h4in.insert(h4in.end(), info.salt2.begin(), info.salt2.end());
    h4in.insert(h4in.end(), hash3.begin(), hash3.end());
    h4in.insert(h4in.end(), info.salt2.begin(), info.salt2.end());
    Bytes pw_hash = sha256(h4in.data(), h4in.size());
    Bytes p = info.p;
    Bytes p_for_hash(256, 0);
    if (p.size() <= 256) std::copy(p.begin(), p.end(), p_for_hash.begin() + (256 - p.size()));
    else return Bytes();
    Bytes gbig(256, 0);
    gbig[255] = (uint8_t)info.g;
    // 实际上 g 为 int32 大端
    {
        Bytes gb;
        uint32_t gv = (uint32_t)info.g;
        uint8_t tmp[4] = { (uint8_t)(gv >> 24), (uint8_t)(gv >> 16), (uint8_t)(gv >> 8), (uint8_t)gv };
        gbig.assign(256, 0);
        size_t start = 0; while (start < 4 && tmp[start] == 0) start++;
        std::copy(tmp + start, tmp + 4, gbig.begin() + (256 - (4 - start)));
    }
    Bytes gbytes_be;
    {
        uint32_t gv = (uint32_t)info.g;
        while (gv && (gv >> 24) == 0) gv <<= 8;
        for (int i = 3; i >= 0; i--) { uint8_t b = (uint8_t)(((uint32_t)info.g >> (8 * i)) & 0xff); if (!gbytes_be.empty() || b) gbytes_be.push_back(b); }
    }
    Bytes g_x = mod_pow_be(gbytes_be, pw_hash, p);
    Bytes pg = p_for_hash; pg.insert(pg.end(), gbig.begin(), gbig.end());
    Bytes sha_pg = sha256(pg.data(), pg.size());
    Bytes tmpk(sha_pg.begin(), sha_pg.end());
    Bytes k = tmpk; // 作为整数使用
    Bytes kgx = bn_mul_mod_be(k, g_x, p);
    Bytes g_b = bn_sub_mod_be(info.srpB, kgx, p);
    // a 随机 256 字节
    Bytes a(256);
    if (!random_bytes(a.data(), 256)) throw std::runtime_error("rng");
    Bytes a_trim;
    { size_t i = 0; while (i < a.size() && a[i] == 0) i++; a_trim.assign(a.begin() + i, a.end()); }
    if (a_trim.empty()) a_trim.push_back(1);
    Bytes A = mod_pow_be(gbytes_be, a_trim, p);
    Bytes a_for_hash = pad_be256(A);
    Bytes b_for_hash = pad_be256(info.srpB);
    Bytes uin = a_for_hash; uin.insert(uin.end(), b_for_hash.begin(), b_for_hash.end());
    Bytes u = sha256(uin.data(), uin.size());
    Bytes ux = bn_mul_mod_be(u, pw_hash, p);
    Bytes a_ux = bn_add_be(a_trim, ux);
    Bytes S = mod_pow_be(g_b, a_ux, p);
    Bytes K = sha256(pad_be256(S).data(), 256);
    Bytes shp = sha256(p_for_hash.data(), p_for_hash.size());
    Bytes shg = sha256(gbig.data(), gbig.size());
    Bytes x1 = xor_bytes(shp, shg);
    Bytes shs1 = sha256(info.salt1.data(), info.salt1.size());
    Bytes shs2 = sha256(info.salt2.data(), info.salt2.size());
    Bytes m1in;
    m1in.insert(m1in.end(), x1.begin(), x1.end());
    m1in.insert(m1in.end(), shs1.begin(), shs1.end());
    m1in.insert(m1in.end(), shs2.begin(), shs2.end());
    m1in.insert(m1in.end(), a_for_hash.begin(), a_for_hash.end());
    m1in.insert(m1in.end(), b_for_hash.begin(), b_for_hash.end());
    m1in.insert(m1in.end(), K.begin(), K.end());
    Bytes M1 = sha256(m1in.data(), m1in.size());
    Writer w;
    w.ctor(0xd18b4d16u);
    w.ctor(0xd27ff082u);
    w.i64(info.srpId);
    w.bytes(A);
    w.bytes(M1);
    return w.b;
}

} // namespace tgc
