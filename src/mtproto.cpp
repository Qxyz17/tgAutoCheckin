#include "mtproto.hpp"
#include "rsa_keys.hpp"
#include "tl.hpp"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#endif
#include <chrono>
#include <ctime>
#include <cstring>
#include <cstdlib>
#include <algorithm>

extern "C" {
#include "zlib.h"
}

namespace tgc {

#ifdef _WIN32
using sock_t = SOCKET;
static const uintptr_t kInvalid = ~(uintptr_t)0;
static bool winsock_ready() {
    static bool ready = false;
    if (!ready) {
        WSADATA wd;
        if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return false;
        ready = true;
    }
    return true;
}
static sock_t asSock(uintptr_t v) { return (sock_t)v; }
static void closeSock(sock_t s) { if (s != INVALID_SOCKET) closesocket(s); }
#else
using sock_t = int;
static const uintptr_t kInvalid = ~(uintptr_t)0;
static bool winsock_ready() { return true; }
static sock_t asSock(uintptr_t v) { return (sock_t)v; }
static void closeSock(sock_t s) { if (s >= 0) ::close(s); }
#endif

// ---- 大整数辅助 ----
static uint64_t mul_mod(uint64_t a, uint64_t b, uint64_t m) {
    uint64_t res = 0;
    a %= m;
    while (b) {
        if (b & 1) res = (res >= m - a) ? res - (m - a) : res + a;
        b >>= 1;
        if (b) a = (a >= m - a) ? a - (m - a) : a + a;
    }
    return res;
}
static uint64_t pow_mod(uint64_t a, uint64_t e, uint64_t m) {
    uint64_t r = 1 % m;
    a %= m;
    while (e) {
        if (e & 1) r = mul_mod(r, a, m);
        a = mul_mod(a, a, m);
        e >>= 1;
    }
    return r;
}
static uint64_t gcd64(uint64_t a, uint64_t b) { while (b) { uint64_t t = a % b; a = b; b = t; } return a; }
static bool rho(uint64_t n, uint64_t& factor) {
    if (n % 2 == 0) { factor = 2; return true; }
    for (uint64_t c = 1; c < 200; c++) {
        uint64_t x = 2, y = 2, d = 1;
        auto f = [&](uint64_t v) { return (mul_mod(v, v, n) + c) % n; };
        while (d == 1) {
            x = f(x); y = f(f(y));
            uint64_t diff = x > y ? x - y : y - x;
            d = gcd64(diff, n);
        }
        if (d != n) { factor = d; return true; }
    }
    // 尝试试除
    for (uint64_t p = 3; p < 100000; p += 2) {
        if (n % p == 0) { factor = p; return true; }
    }
    return false;
}

static Bytes be_from_u64(uint64_t v) {
    Bytes b(8);
    for (int i = 0; i < 8; i++) b[7 - i] = (uint8_t)(v >> (8 * i));
    size_t i = 0;
    while (i < 7 && b[i] == 0) i++;
    return Bytes(b.begin() + i, b.end());
}
static Bytes be_trim(const Bytes& b) {
    size_t i = 0;
    while (i + 1 < b.size() && b[i] == 0) i++;
    return Bytes(b.begin() + i, b.end());
}
// a - b，a >= b
static Bytes be_sub(const Bytes& a, const Bytes& b) {
    Bytes out(a.size(), 0);
    int borrow = 0;
    for (int i = (int)a.size() - 1; i >= 0; i--) {
        int bi = (int)b.size() - 1 - ((int)a.size() - 1 - i);
        int v = (int)a[i] - borrow - (bi >= 0 ? b[bi] : 0);
        if (v < 0) { v += 256; borrow = 1; } else borrow = 0;
        out[i] = (uint8_t)v;
    }
    return be_trim(out);
}

static Bytes gzip_unpack(const Bytes& z) {
    z_stream st{};
    if (inflateInit2(&st, 16 + MAX_WBITS) != Z_OK) throw TransportError("gzip init");
    std::vector<uint8_t> out(1 << 16);
    st.next_in = (Bytef*)z.data();
    st.avail_in = (uInt)z.size();
    Bytes result;
    int rc;
    do {
        if (result.size() + out.size() > 16 * 1024 * 1024) { inflateEnd(&st); throw TransportError("gzip too large"); }
        st.next_out = out.data();
        st.avail_out = (uInt)out.size();
        rc = inflate(&st, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) { inflateEnd(&st); throw TransportError("gzip inflate"); }
        result.insert(result.end(), out.begin(), out.begin() + (out.size() - st.avail_out));
    } while (rc != Z_STREAM_END);
    inflateEnd(&st);
    return result;
}

MtProto::MtProto() {}
MtProto::~MtProto() { close(); }

void MtProto::setAuth(const AuthState& st) { auth_ = st; }
void MtProto::invalidateAuth() { auth_.auth_key.clear(); }
void MtProto::switchDc(int dc_id) {
    close();
    std::string ip;
    int port = 443;
    for (const auto& d : auth_.dc_options) {
        if (d.id == dc_id) { ip = d.ip; port = d.port; break; }
    }
    if (ip.empty()) {
        switch (dc_id) {
        case 1: ip = "149.154.175.50"; break;
        case 2: ip = "149.154.167.51"; break;
        case 3: ip = "149.154.175.100"; break;
        case 4: ip = "149.154.167.92"; break;
        case 5: ip = "91.108.56.149"; break;
        default: ip = "149.154.167.51"; break;
        }
        port = 443;
    }
    auth_.dc_id = dc_id;
    auth_.host = ip;
    auth_.port = port;
    auth_.auth_key.clear();
}

void MtProto::transportConnect() {
    if (!winsock_ready()) throw TransportError("winsock init failed");
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* res = nullptr;
    std::string port = std::to_string(auth_.port);
    if (getaddrinfo(auth_.host.c_str(), port.c_str(), &hints, &res) != 0 || !res) throw TransportError("resolve host failed");
    sock_t s = (sock_t)-1;
#ifdef _WIN32
    for (addrinfo* ai = res; ai; ai = ai->ai_next) {
        s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        u_long nb = 1;
        ioctlsocket(s, FIONBIO, &nb);
        int rc = ::connect(s, ai->ai_addr, (int)ai->ai_addrlen);
        if (rc == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set wf, ef;
            FD_ZERO(&wf); FD_ZERO(&ef);
            FD_SET(s, &wf); FD_SET(s, &ef);
            timeval tv{ 15, 0 };
            rc = select(0, nullptr, &wf, &ef, &tv);
            int soerr = 0;
            int slen = sizeof(soerr);
            if (rc > 0 && FD_ISSET(s, &wf) && getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&soerr, &slen) == 0 && soerr == 0) rc = 0;
            else rc = SOCKET_ERROR;
        }
        if (rc == 0) { nb = 0; ioctlsocket(s, FIONBIO, &nb); break; }
        closesocket(s);
        s = INVALID_SOCKET;
    }
    if (s == INVALID_SOCKET) { freeaddrinfo(res); throw TransportError("connect failed"); }
    DWORD to = 30000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&to, sizeof(to));
#else
    for (addrinfo* ai = res; ai; ai = ai->ai_next) {
        s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s < 0) continue;
        int flags = fcntl(s, F_GETFL, 0);
        fcntl(s, F_SETFL, flags | O_NONBLOCK);
        int rc = ::connect(s, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && errno == EINPROGRESS) {
            struct pollfd pfd{};
            pfd.fd = s;
            pfd.events = POLLOUT;
            int pr = ::poll(&pfd, 1, 15000);
            int soerr = 0;
            socklen_t slen = sizeof(soerr);
            if (pr > 0 && getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &slen) == 0 && soerr == 0) rc = 0;
        }
        if (rc == 0) { fcntl(s, F_SETFL, flags); break; }
        ::close(s);
        s = -1;
    }
    if (s < 0) { freeaddrinfo(res); throw TransportError("connect failed"); }
    struct timeval to{};
    to.tv_sec = 30;
    to.tv_usec = 0;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof(to));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof(to));
#endif
    freeaddrinfo(res);
    int nodelay = 1;
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&nodelay, sizeof(nodelay));
    sock_ = (uintptr_t)s;
    send_seq_ = 0;
}

static bool recv_all(sock_t s, uint8_t* p, size_t n) {
    size_t off = 0;
    while (off < n) {
        int r = recv(s, (char*)p + off, (int)(n - off), 0);
        if (r <= 0) return false;
        off += (size_t)r;
    }
    return true;
}

void MtProto::sendFrame(const Bytes& payload) {
    Bytes frame;
    put32(frame, (uint32_t)(payload.size() + 12));
    put32(frame, (uint32_t)send_seq_++);
    frame.insert(frame.end(), payload.begin(), payload.end());
    uint32_t c = (uint32_t)crc32_ieee(frame.data(), frame.size());
    put32(frame, c);
    sock_t s = asSock(sock_);
    size_t off = 0;
    while (off < frame.size()) {
#ifdef MSG_NOSIGNAL
        int r = ::send(s, (const char*)frame.data() + off, (int)(frame.size() - off), MSG_NOSIGNAL);
#else
        int r = send(s, (const char*)frame.data() + off, (int)(frame.size() - off), 0);
#endif
        if (r <= 0) throw TransportError("socket send failed");
        off += (size_t)r;
    }
}

Bytes MtProto::recvFrame() {
    sock_t s = asSock(sock_);
    uint8_t hdr[8];
    if (!recv_all(s, hdr, 8)) throw TransportError("socket recv failed");
    uint32_t len = rd32(hdr);
    if (len < 12 || len > 64 * 1024 * 1024) throw TransportError("bad frame length");
    Bytes body(len - 8);
    if (!recv_all(s, body.data(), body.size())) throw TransportError("socket recv body failed");
    uint32_t crc = rd32(body.data() + body.size() - 4);
    Bytes tmp(8 + len - 12);
    memcpy(tmp.data(), hdr, 8);
    memcpy(tmp.data() + 8, body.data(), len - 12);
    if ((uint32_t)crc32_ieee(tmp.data(), tmp.size()) != crc) throw TransportError("crc mismatch");
    body.resize(body.size() - 4);
    return body;
}

Bytes MtProto::plainRequest(const Bytes& body) {
    uint64_t mid = nextMsgId();
    Bytes payload;
    put64(payload, 0);
    put64(payload, mid);
    put32(payload, (uint32_t)body.size());
    payload.insert(payload.end(), body.begin(), body.end());
    sendFrame(payload);
    Bytes resp = recvFrame();
    Reader r(resp);
    if (r.remaining() < 20) throw TransportError("plain response too short");
    r.u64();
    r.u64();
    uint32_t len = r.u32();
    if (len > r.remaining()) throw TransportError("plain response length");
    return r.raw(len);
}

void MtProto::handshake() {
    Bytes nonce(16);
    if (!random_bytes(nonce.data(), 16)) throw TransportError("rng failed");
    // Step 1
    Writer w;
    w.ctor(0xbe7e8ef1u); w.raw(nonce);
    Bytes res = plainRequest(w.b);
    Reader r(res);
    if (r.u32() != 0x05162463u) throw TransportError("expected ResPQ");
    Bytes s_nonce = r.raw(16);
    if (s_nonce != nonce) throw TransportError("nonce mismatch");
    Bytes server_nonce = r.raw(16);
    Bytes pq = r.bytes();
    if (r.u32() != 0x1cb5c415u) throw TransportError("bad fingerprints vector");
    int32_t cnt = r.i32();
    std::vector<int64_t> fps;
    for (int i = 0; i < cnt; i++) fps.push_back(r.i64());
    if (pq.size() > 8) throw TransportError("pq too large");
    uint64_t pqv = 0;
    for (uint8_t b : pq) pqv = (pqv << 8) | b;
    uint64_t pv = 0, qv = 0;
    if (!rho(pqv, pv)) throw TransportError("factorize failed");
    qv = pqv / pv;
    if (pv > qv) std::swap(pv, qv);
    if (pv * qv != pqv) throw TransportError("factor mismatch");
    Bytes p = be_from_u64(pv), q = be_from_u64(qv);
    // new_nonce 为小端整数语义，直接存32随机字节
    Bytes new_nonce(32);
    if (!random_bytes(new_nonce.data(), 32)) throw TransportError("rng failed");
    // PQInnerData
    Writer inner;
    inner.ctor(0x83c95aecu);
    inner.bytes(pq); inner.bytes(p); inner.bytes(q);
    inner.raw(nonce); inner.raw(server_nonce); inner.raw(new_nonce);
    // 选择一个可用的公钥
    const rsa_keys::Key* rsaKey = nullptr;
    int64_t chosen = 0;
    for (int i = 0; i < (int)fps.size(); i++)
    for (int64_t fp : fps) { if ((rsaKey = rsa_keys::find(fp)) && !rsaKey->old) { chosen = fp; break; } }
    if (!rsaKey) {
        for (int64_t fp : fps) { if ((rsaKey = rsa_keys::find(fp))) { chosen = fp; break; } }
    }
    if (!rsaKey) throw TransportError("no known RSA key");
    Bytes nbin = from_hex(rsaKey->n_hex);
    Bytes data = inner.b;
    if (data.size() > 235) throw TransportError("inner too big");
    Bytes to_enc = sha1(data.data(), data.size());
    to_enc.insert(to_enc.end(), data.begin(), data.end());
    Bytes pad(235 - data.size());
    if (!random_bytes(pad.data(), pad.size())) throw TransportError("rng failed");
    to_enc.insert(to_enc.end(), pad.begin(), pad.end());
    Bytes exp = { 0x01, 0x00, 0x01 };
    Bytes cipher = mod_pow_be(to_enc, exp, nbin);
    // 补零到256字节
    if (cipher.size() < 256) cipher.insert(cipher.begin(), 256 - cipher.size(), 0);
    if (cipher.size() > 256) throw TransportError("rsa output too big");
    // Step 2
    Writer w2;
    w2.ctor(0xd712e4beu);
    w2.raw(nonce); w2.raw(server_nonce);
    w2.bytes(p); w2.bytes(q);
    w2.i64(chosen); w2.bytes(cipher);
    Bytes res2 = plainRequest(w2.b);
    Reader r2(res2);
    uint32_t c2 = r2.u32();
    if (c2 == 0x79cb045du) throw TransportError("server dh params fail");
    if (c2 != 0xd0e8075cu) throw TransportError("expected ServerDHParamsOk");
    if (r2.raw(16) != nonce) throw TransportError("nonce2 mismatch");
    if (r2.raw(16) != server_nonce) throw TransportError("server nonce mismatch");
    Bytes enc_answer = r2.bytes();
    if (enc_answer.size() % 16 != 0) throw TransportError("dh answer not aligned");
    // 密钥派生
    Bytes h1in = concat({ new_nonce, server_nonce });
    Bytes h2in = concat({ server_nonce, new_nonce });
    Bytes h3in = concat({ new_nonce, new_nonce });
    Bytes hash1 = sha1(h1in.data(), h1in.size());
    Bytes hash2 = sha1(h2in.data(), h2in.size());
    Bytes hash3 = sha1(h3in.data(), h3in.size());
    Bytes key = concat({ hash1, Bytes(hash2.begin(), hash2.begin() + 12) });
    Bytes iv;
    iv.insert(iv.end(), hash2.begin() + 12, hash2.begin() + 20);
    iv.insert(iv.end(), hash3.begin(), hash3.end());
    iv.insert(iv.end(), new_nonce.begin(), new_nonce.begin() + 4);
    Bytes plain;
    if (!aes_ige_decrypt(key, iv, enc_answer.data(), enc_answer.size(), plain)) throw TransportError("aes decrypt");
    Reader rd(plain.data() + 20, plain.size() - 20);
    if (rd.u32() != 0xb5890dbau) throw TransportError("expected ServerDHInnerData");
    if (rd.raw(16) != nonce) throw TransportError("inner nonce mismatch");
    if (rd.raw(16) != server_nonce) throw TransportError("inner server nonce mismatch");
    int32_t g = rd.i32();
    Bytes dh_prime = rd.bytes();
    Bytes g_a = rd.bytes();
    int32_t server_time = rd.i32();
    int64_t now = (int64_t)time(nullptr);
    time_offset_ = (int64_t)server_time - now;
    // 校验
    Bytes one = { 1 };
    Bytes pminus = be_sub(dh_prime, one);
    if (!(g > 1) || bn_cmp_be(Bytes{ (uint8_t)g }, pminus) >= 0) throw TransportError("bad g");
    if (bn_cmp_be(g_a, one) <= 0 || bn_cmp_be(g_a, pminus) >= 0) throw TransportError("bad g_a");
    Bytes b(256);
    if (!random_bytes(b.data(), 256)) throw TransportError("rng failed");
    Bytes gbytes = be_from_u64((uint64_t)g);
    Bytes g_b = mod_pow_be(gbytes, b, dh_prime);
    Bytes gab = mod_pow_be(g_a, b, dh_prime);
    Bytes safety(249, 0);
    safety[0] = 1; // 2^1984
    Bytes upper = be_sub(dh_prime, safety);
    if (bn_cmp_be(g_a, safety) < 0 || bn_cmp_be(g_a, upper) > 0) throw TransportError("g_a out of range");
    if (bn_cmp_be(g_b, safety) < 0 || bn_cmp_be(g_b, upper) > 0) throw TransportError("g_b out of range");
    // ClientDHInnerData
    Writer ci;
    ci.ctor(0x6643b654u);
    ci.raw(nonce); ci.raw(server_nonce); ci.i64(0); ci.bytes(g_b);
    Bytes ci_hash = sha1(ci.b.data(), ci.b.size());
    Bytes ci_all = concat({ ci_hash, ci.b });
    while (ci_all.size() % 16) ci_all.push_back(0);
    Bytes enc_ci;
    if (!aes_ige_encrypt(key, iv, ci_all.data(), ci_all.size(), enc_ci)) throw TransportError("aes encrypt");
    Writer w3;
    w3.ctor(0xf5045f1fu);
    w3.raw(nonce); w3.raw(server_nonce); w3.bytes(enc_ci);
    Bytes res3 = plainRequest(w3.b);
    Reader r3(res3);
    uint32_t c3 = r3.u32();
    if (c3 != 0x3bcbf734u && c3 != 0x46dc1fb9u && c3 != 0xa69dae02u) throw TransportError("unexpected dh gen");
    if (r3.raw(16) != nonce) throw TransportError("dh gen nonce mismatch");
    if (r3.raw(16) != server_nonce) throw TransportError("dh gen server nonce mismatch");
    Bytes new_hash = r3.raw(16);
    Bytes ak = sha1(gab.data(), gab.size());
    uint64_t aux = rd64(ak.data());
    uint64_t num = (c3 == 0x3bcbf734u) ? 1 : (c3 == 0x46dc1fb9u ? 2 : 3);
    Bytes hashin = new_nonce;
    hashin.push_back((uint8_t)num);
    put64(hashin, aux);
    Bytes nh = sha1(hashin.data(), hashin.size());
    if (memcmp(nh.data() + 4, new_hash.data(), 16) != 0) throw TransportError("dh gen hash mismatch");
    if (c3 != 0x3bcbf734u) throw TransportError("dh gen not ok");
    if (gab.size() < 256) gab.insert(gab.begin(), 256 - gab.size(), 0);
    auth_.auth_key = gab;
    auth_.auth_key.resize(256);
}

void MtProto::connect() {
    close();
    transportConnect();
    if (!hasAuthKey()) handshake();
    initialized_ = false;
    session_id_ = 0;
    random_bytes((uint8_t*)&session_id_, 8);
    salt_ = 0;
    seq_ = 0;
    last_msg_id_ = 0;
}

void MtProto::close() {
    if (sock_ != kInvalid) {
        closeSock(asSock(sock_));
        sock_ = kInvalid;
    }
    initialized_ = false;
}

Bytes MtProto::invoke(const Bytes& query) {
    if (sock_ == kInvalid) throw TransportError("not connected");
    Bytes body = initialized_ ? query : initWrapper(query);
    Bytes result = sendAndWait(body);
    if (!initialized_) initialized_ = true;
    return result;
}

uint64_t MtProto::nextMsgId() {
    auto now = std::chrono::system_clock::now().time_since_epoch();
    int64_t secs = std::chrono::duration_cast<std::chrono::seconds>(now).count() + time_offset_;
    int64_t nanos = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count() % 1000000000LL;
    if (nanos < 0) nanos = 0;
    uint64_t id = ((uint64_t)secs << 32) | ((uint64_t)(nanos & 0x3FFFFFFF) << 2);
    if (last_msg_id_ >= id) id = last_msg_id_ + 4;
    last_msg_id_ = id;
    return id;
}

uint64_t MtProto::sendEncrypted(const Bytes& body, bool contentRelated) {
    uint64_t mid = nextMsgId();
    int32_t seqno = contentRelated ? (int32_t)(seq_ * 2 + 1) : (int32_t)(seq_ * 2);
    if (contentRelated) seq_++;
    int32_t length = (int32_t)body.size();
    Bytes plain;
    put64(plain, (uint64_t)salt_);
    put64(plain, session_id_);
    put64(plain, mid);
    put32(plain, (uint32_t)seqno);
    put32(plain, (uint32_t)length);
    plain.insert(plain.end(), body.begin(), body.end());
    size_t pad = (size_t)(((-(int)(plain.size() + 12) % 16) + 16) % 16 + 12);
    Bytes padb(pad);
    if (!random_bytes(padb.data(), padb.size())) throw TransportError("rng failed");
    plain.insert(plain.end(), padb.begin(), padb.end());
    Bytes tmpin;
    tmpin.insert(tmpin.end(), auth_.auth_key.begin() + 88, auth_.auth_key.begin() + 120);
    tmpin.insert(tmpin.end(), plain.begin(), plain.end());
    Bytes msgkey_large = sha256(tmpin.data(), tmpin.size());
    Bytes msg_key(msgkey_large.begin() + 8, msgkey_large.begin() + 24);
    // 计算 key/iv
    Bytes a_in; a_in.insert(a_in.end(), msg_key.begin(), msg_key.end());
    a_in.insert(a_in.end(), auth_.auth_key.begin(), auth_.auth_key.begin() + 36);
    Bytes sha_a = sha256(a_in.data(), a_in.size());
    Bytes b_in; b_in.insert(b_in.end(), auth_.auth_key.begin() + 40, auth_.auth_key.begin() + 76);
    b_in.insert(b_in.end(), msg_key.begin(), msg_key.end());
    Bytes sha_b = sha256(b_in.data(), b_in.size());
    Bytes aes_key, aes_iv;
    aes_key.insert(aes_key.end(), sha_a.begin(), sha_a.begin() + 8);
    aes_key.insert(aes_key.end(), sha_b.begin() + 8, sha_b.begin() + 24);
    aes_key.insert(aes_key.end(), sha_a.begin() + 24, sha_a.begin() + 32);
    aes_iv.insert(aes_iv.end(), sha_b.begin(), sha_b.begin() + 8);
    aes_iv.insert(aes_iv.end(), sha_a.begin() + 8, sha_a.begin() + 24);
    aes_iv.insert(aes_iv.end(), sha_b.begin() + 24, sha_b.begin() + 32);
    Bytes cipher;
    if (!aes_ige_encrypt(aes_key, aes_iv, plain.data(), plain.size(), cipher)) throw TransportError("aes encrypt failed");
    Bytes aki = sha1(auth_.auth_key.data(), auth_.auth_key.size());
    Bytes payload;
    put64(payload, rd64(aki.data() + 12));
    payload.insert(payload.end(), msg_key.begin(), msg_key.end());
    payload.insert(payload.end(), cipher.begin(), cipher.end());
    sendFrame(payload);
    return mid;
}

void MtProto::sendAcks(const std::vector<int64_t>& ids) {
    if (ids.empty()) return;
    Writer w;
    w.ctor(0x62d6b459u);
    w.u32(0x1cb5c415u);
    w.i32((int32_t)ids.size());
    for (int64_t id : ids) w.i64(id);
    sendEncrypted(w.b, false);
}

Bytes MtProto::initWrapper(const Bytes& query) {
    Writer w;
    w.ctor(0xda9b0d0du);
    w.i32(kLayer);
    w.ctor(0xc1cd5ea9u);
    w.i32(0); // flags
    w.i32(kApiId);
    w.str("Desktop");
    w.str("Windows 10");
    w.str("5.5.1");
    w.str("en-US");
    w.str("");
    w.str("en");
    w.raw(query);
    return w.b;
}

static Bytes unwrap_gzip_result(const Bytes& b) {
    if (b.size() >= 4 && rd32(b.data()) == 0x3072cfa1u) {
        Reader r(b);
        r.u32();
        return gzip_unpack(r.bytes());
    }
    return b;
}

void MtProto::dispatchFrame(const Bytes& frame, uint64_t myId, bool& got, Bytes& result, bool& retry, std::vector<int64_t>& toAck) {
    if (frame.size() < 24) throw TransportError("encrypted frame too short");
    uint64_t keyId = rd64(frame.data());
    Bytes aki = sha1(auth_.auth_key.data(), auth_.auth_key.size());
    if (keyId != rd64(aki.data() + 12)) throw TransportError("auth key id mismatch");
    Bytes msg_key(frame.begin() + 8, frame.begin() + 24);
    Bytes a_in; a_in.insert(a_in.end(), msg_key.begin(), msg_key.end());
    a_in.insert(a_in.end(), auth_.auth_key.begin() + 8, auth_.auth_key.begin() + 8 + 36);
    Bytes sha_a = sha256(a_in.data(), a_in.size());
    Bytes b_in; b_in.insert(b_in.end(), auth_.auth_key.begin() + 8 + 40, auth_.auth_key.begin() + 8 + 76);
    b_in.insert(b_in.end(), msg_key.begin(), msg_key.end());
    Bytes sha_b = sha256(b_in.data(), b_in.size());
    Bytes aes_key, aes_iv;
    aes_key.insert(aes_key.end(), sha_a.begin(), sha_a.begin() + 8);
    aes_key.insert(aes_key.end(), sha_b.begin() + 8, sha_b.begin() + 24);
    aes_key.insert(aes_key.end(), sha_a.begin() + 24, sha_a.begin() + 32);
    aes_iv.insert(aes_iv.end(), sha_b.begin(), sha_b.begin() + 8);
    aes_iv.insert(aes_iv.end(), sha_a.begin() + 8, sha_a.begin() + 24);
    aes_iv.insert(aes_iv.end(), sha_b.begin() + 24, sha_b.begin() + 32);
    Bytes plain;
    if (!aes_ige_decrypt(aes_key, aes_iv, frame.data() + 24, frame.size() - 24, plain)) throw TransportError("aes decrypt failed");
    Bytes tmp;
    tmp.insert(tmp.end(), auth_.auth_key.begin() + 96, auth_.auth_key.begin() + 128);
    tmp.insert(tmp.end(), plain.begin(), plain.end());
    Bytes chk = sha256(tmp.data(), tmp.size());
    if (memcmp(chk.data() + 8, msg_key.data(), 16) != 0) throw TransportError("msg_key mismatch");
    if (plain.size() < 32) throw TransportError("plain too short");
    Reader r(plain);
    r.u64(); // salt
    uint64_t sid = r.u64();
    uint64_t serverMid = r.u64();
    int32_t seq = r.i32();
    uint32_t len = r.u32();
    (void)seq;
    if (sid != session_id_) throw TransportError("session id mismatch");
    if (len > r.remaining()) throw TransportError("msg length invalid");
    Bytes body = r.raw(len);
    toAck.push_back((int64_t)serverMid);
    std::vector<uint32_t> ctorStack;
    struct Walker {
        MtProto* self;
        uint64_t myId;
        uint64_t serverMid;
        bool& got;
        Bytes& result;
        bool& retry;
        void walk(const Bytes& b) {
            if (b.size() < 4) return;
            uint32_t c = rd32(b.data());
            if (c == 0x73f1f8dcu) { // msg_container
                Reader rr(b); rr.u32();
                int32_t n = rr.i32();
                for (int i = 0; i < n; i++) {
                    rr.i64(); rr.i32(); uint32_t l = rr.u32();
                    if (l > rr.remaining()) throw TransportError("container inner length");
                    walk(rr.raw(l));
                }
            } else if (c == 0x3072cfa1u) { // gzip_packed
                Reader rr(b); rr.u32();
                walk(gzip_unpack(rr.bytes()));
            } else if (c == 0x62d6b459u) { // msgs_ack
            } else if (c == 0xf35c6d01u) { // rpc_result
                Reader rr(b); rr.u32();
                int64_t reqId = rr.i64();
                Bytes res = rr.raw(rr.remaining());
                if ((uint64_t)reqId != myId) return;
                Bytes inner = unwrap_gzip_result(res);
                if (inner.size() >= 4 && rd32(inner.data()) == 0x2144ca19u) {
                    Reader er(inner); er.u32();
                    int32_t code = er.i32();
                    std::string msg = er.str();
                    throw RpcError(code, msg);
                }
                got = true;
                result = inner;
            } else if (c == 0xedab447bu) { // bad_server_salt
                Reader rr(b); rr.u32();
                int64_t badId = rr.i64(); rr.i32(); rr.i32(); int64_t ns = rr.i64();
                if ((uint64_t)badId == myId) { self->salt_ = ns; retry = true; }
            } else if (c == 0xa7eff811u) { // bad_msg_notification
                Reader rr(b); rr.u32();
                int64_t badId = rr.i64(); rr.i32(); int32_t code = rr.i32();
                if ((uint64_t)badId == myId) {
                    if (code == 16 || code == 17) {
                        self->time_offset_ = (int64_t)(serverMid >> 32) - (int64_t)time(nullptr);
                        self->last_msg_id_ = 0;
                    } else if (code == 32) self->seq_ += 64;
                    else if (code == 33) self->seq_ -= 16;
                    else throw RpcError(-code, "bad_msg_notification");
                    retry = true;
                }
            } else if (c == 0x9ec20908u) { // new_session_created
                Reader rr(b); rr.u32();
                rr.i64(); rr.i64();
                self->salt_ = rr.i64();
            } else if (c == 0x347773c5u) { // pong: msg_id(8) + ping_id(8)
                got = true;
                result = b;
            }
            // 其他忽略
        }
    } walker{ this, myId, serverMid, got, result, retry };
    walker.walk(body);
}

Bytes MtProto::sendAndWait(const Bytes& body) {
    for (int attempt = 0; attempt < 6; attempt++) {
        uint64_t myId = sendEncrypted(body, true);
        bool got = false, retry = false;
        Bytes result;
        std::vector<int64_t> toAck;
        for (int guard = 0; guard < 200 && !got && !retry; guard++) {
            Bytes frame = recvFrame();
            dispatchFrame(frame, myId, got, result, retry, toAck);
            if (!toAck.empty() && !retry) { sendAcks(toAck); toAck.clear(); }
        }
        if (got) return result;
        if (!retry) throw TransportError("no response");
    }
    throw TransportError("request retries exceeded");
}

std::vector<DcOption> parse_config_dcs(const Bytes& res) {
    std::vector<DcOption> out;
    try {
        Reader r(res);
        if (r.u32() != 0xcc1a241eu) return out;
        r.i32(); // flags
        r.i32(); r.i32(); // date, expires
        r.u32(); // test_mode
        r.i32(); // this_dc
        if (r.u32() != 0x1cb5c415u) return out;
        int32_t n = r.i32();
        for (int i = 0; i < n && i < 256; i++) {
            if (r.u32() != 0x18b7a10du) break;
            int32_t f = r.i32();
            DcOption d;
            d.id = r.i32();
            d.ip = r.str();
            d.port = r.i32();
            if (f & 1024) r.bytes();
            out.push_back(d);
        }
    } catch (...) { return out; }
    return out;
}

} // namespace tgc
