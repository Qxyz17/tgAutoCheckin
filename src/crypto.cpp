#include "util.hpp"
#include <cstring>
#include <stdexcept>
#include <algorithm>

extern "C" {
#include "mbedtls/aes.h"
#include "mbedtls/sha1.h"
#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/bignum.h"
#include "zlib.h"
}

namespace tgc {

Bytes sha1(const uint8_t* p, size_t n) {
    Bytes out(20);
    mbedtls_sha1_ret(p, n, out.data());
    return out;
}
Bytes sha256(const uint8_t* p, size_t n) {
    Bytes out(32);
    mbedtls_sha256_ret(p, n, out.data(), 0);
    return out;
}
Bytes sha512(const uint8_t* p, size_t n) {
    Bytes out(64);
    mbedtls_sha512_ret(p, n, out.data(), 0);
    return out;
}

Bytes hmac_sha256(const Bytes& key, const Bytes& data) {
    Bytes k = key;
    if (k.size() > 64) k = sha256(k.data(), k.size());
    k.resize(64, 0);
    Bytes ipad(64), opad(64);
    for (int i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    Bytes inner = concat({ ipad, data });
    Bytes h = sha256(inner.data(), inner.size());
    Bytes outer = concat({ opad, h });
    return sha256(outer.data(), outer.size());
}

Bytes pbkdf2_hmac_sha512(const Bytes& password, const Bytes& salt, uint32_t iterations, uint32_t dklen) {
    mbedtls_md_context_t ctx;
    mbedtls_md_init(&ctx);
    const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA512);
    if (!info || mbedtls_md_setup(&ctx, info, 1) != 0) {
        mbedtls_md_free(&ctx);
        throw std::runtime_error("md setup failed");
    }
    Bytes out(dklen);
    int rc = mbedtls_pkcs5_pbkdf2_hmac(&ctx, password.data(), password.size(), salt.data(), salt.size(), iterations, dklen, out.data());
    mbedtls_md_free(&ctx);
    if (rc != 0) throw std::runtime_error("pbkdf2 failed");
    return out;
}

static Bytes trim_be(const uint8_t* p, size_t n) {
    size_t i = 0;
    while (i < n && p[i] == 0) i++;
    if (i == n) return Bytes{ 0 };
    return Bytes(p + i, p + n);
}

int bn_cmp_be(const Bytes& a, const Bytes& b) {
    size_t ia = 0, ib = 0;
    while (ia < a.size() && a[ia] == 0) ia++;
    while (ib < b.size() && b[ib] == 0) ib++;
    size_t la = a.size() - ia, lb = b.size() - ib;
    if (la != lb) return la < lb ? -1 : 1;
    for (size_t i = 0; i < la; i++) {
        if (a[ia + i] != b[ib + i]) return a[ia + i] < b[ib + i] ? -1 : 1;
    }
    return 0;
}

Bytes mod_pow_be(const Bytes& base, const Bytes& exp, const Bytes& mod) {
    Bytes ba = trim_be(base.data(), base.size());
    Bytes ea = trim_be(exp.data(), exp.size());
    Bytes ma = trim_be(mod.data(), mod.size());
    mbedtls_mpi B, E, M, R;
    mbedtls_mpi_init(&B); mbedtls_mpi_init(&E); mbedtls_mpi_init(&M); mbedtls_mpi_init(&R);
    Bytes out;
    do {
        if (mbedtls_mpi_read_binary(&B, ba.data(), ba.size()) != 0) break;
        if (mbedtls_mpi_read_binary(&E, ea.data(), ea.size()) != 0) break;
        if (mbedtls_mpi_read_binary(&M, ma.data(), ma.size()) != 0) break;
        if (mbedtls_mpi_exp_mod(&R, &B, &E, &M, nullptr) != 0) break;
        size_t sz = mbedtls_mpi_size(&R);
        out.resize(sz);
        if (sz && mbedtls_mpi_write_binary(&R, out.data(), sz) != 0) { out.clear(); break; }
    } while (false);
    mbedtls_mpi_free(&B); mbedtls_mpi_free(&E); mbedtls_mpi_free(&M); mbedtls_mpi_free(&R);
    if (out.empty()) throw std::runtime_error("mod_pow failed");
    return out;
}

static mbedtls_mpi mpi_from(const Bytes& b) {
    mbedtls_mpi x;
    mbedtls_mpi_init(&x);
    if (!b.empty() && mbedtls_mpi_read_binary(&x, b.data(), b.size()) != 0) throw std::runtime_error("mpi read");
    return x;
}
static Bytes mpi_to(const mbedtls_mpi& x) {
    size_t n = mbedtls_mpi_size(&x);
    Bytes out(n);
    if (n) mbedtls_mpi_write_binary(&x, out.data(), n);
    return out;
}

Bytes bn_add_be(const Bytes& a, const Bytes& b) {
    mbedtls_mpi A = mpi_from(a), B = mpi_from(b), R;
    mbedtls_mpi_init(&R);
    int rc = mbedtls_mpi_add_mpi(&R, &A, &B);
    Bytes out = rc == 0 ? mpi_to(R) : Bytes();
    mbedtls_mpi_free(&A); mbedtls_mpi_free(&B); mbedtls_mpi_free(&R);
    if (rc != 0) throw std::runtime_error("mpi add");
    return out;
}
Bytes bn_sub_mod_be(const Bytes& a, const Bytes& b, const Bytes& mod) {
    mbedtls_mpi A = mpi_from(a), B = mpi_from(b), M = mpi_from(mod), R;
    mbedtls_mpi_init(&R);
    int rc = mbedtls_mpi_sub_abs(&R, &A, &B);
    if (rc == 0) rc = mbedtls_mpi_mod_mpi(&R, &R, &M);
    else { mbedtls_mpi_free(&R); mbedtls_mpi_init(&R); rc = mbedtls_mpi_sub_mpi(&R, &A, &B); if (rc == 0) rc = mbedtls_mpi_mod_mpi(&R, &R, &M); }
    Bytes out = rc == 0 ? mpi_to(R) : Bytes();
    mbedtls_mpi_free(&A); mbedtls_mpi_free(&B); mbedtls_mpi_free(&M); mbedtls_mpi_free(&R);
    if (rc != 0) throw std::runtime_error("mpi sub");
    return out;
}
Bytes bn_mul_mod_be(const Bytes& a, const Bytes& b, const Bytes& mod) {
    mbedtls_mpi A = mpi_from(a), B = mpi_from(b), M = mpi_from(mod), R;
    mbedtls_mpi_init(&R);
    int rc = mbedtls_mpi_mul_mpi(&R, &A, &B);
    if (rc == 0) rc = mbedtls_mpi_mod_mpi(&R, &R, &M);
    Bytes out = rc == 0 ? mpi_to(R) : Bytes();
    mbedtls_mpi_free(&A); mbedtls_mpi_free(&B); mbedtls_mpi_free(&M); mbedtls_mpi_free(&R);
    if (rc != 0) throw std::runtime_error("mpi mul");
    return out;
}
Bytes pad_be256(const Bytes& a) {
    Bytes out(256, 0);
    if (a.size() > 256) return Bytes(a.end() - 256, a.end());
    std::copy(a.begin(), a.end(), out.begin() + (256 - a.size()));
    return out;
}

bool aes_ige_encrypt(const Bytes& key, const Bytes& iv, const uint8_t* in, size_t len, Bytes& out) {
    if (key.size() != 32 || iv.size() != 32 || len % 16 != 0) return false;
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    int rc = mbedtls_aes_setkey_enc(&ctx, key.data(), 256);
    out.assign(len, 0);
    uint8_t iv1[16], iv2[16], tmp[16], cblk[16];
    memcpy(iv1, iv.data(), 16);
    memcpy(iv2, iv.data() + 16, 16);
    for (size_t off = 0; off < len && rc == 0; off += 16) {
        for (int i = 0; i < 16; i++) tmp[i] = in[off + i] ^ iv1[i];
        rc = mbedtls_aes_crypt_ecb(&ctx, MBEDTLS_AES_ENCRYPT, tmp, cblk);
        for (int i = 0; i < 16; i++) out[off + i] = cblk[i] ^ iv2[i];
        memcpy(iv1, out.data() + off, 16);
        memcpy(iv2, in + off, 16);
    }
    mbedtls_aes_free(&ctx);
    return rc == 0;
}

bool aes_ige_decrypt(const Bytes& key, const Bytes& iv, const uint8_t* in, size_t len, Bytes& out) {
    if (key.size() != 32 || iv.size() != 32 || len % 16 != 0) return false;
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    int rc = mbedtls_aes_setkey_dec(&ctx, key.data(), 256);
    out.assign(len, 0);
    uint8_t iv1[16], iv2[16], tmp[16], pblk[16];
    memcpy(iv1, iv.data(), 16);
    memcpy(iv2, iv.data() + 16, 16);
    for (size_t off = 0; off < len && rc == 0; off += 16) {
        for (int i = 0; i < 16; i++) tmp[i] = in[off + i] ^ iv2[i];
        rc = mbedtls_aes_crypt_ecb(&ctx, MBEDTLS_AES_DECRYPT, tmp, pblk);
        for (int i = 0; i < 16; i++) out[off + i] = pblk[i] ^ iv1[i];
        memcpy(iv2, out.data() + off, 16);
        memcpy(iv1, in + off, 16);
    }
    mbedtls_aes_free(&ctx);
    return rc == 0;
}

uint64_t crc32_ieee(const uint8_t* data, size_t len) {
    return (uint64_t)crc32(0L, data, (uInt)len);
}

} // namespace tgc
