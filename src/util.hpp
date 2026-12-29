#pragma once
#include <cstdint>
#include <cstddef>
#include <cstdarg>
#include <string>
#include <vector>

namespace tgc {

using Bytes = std::vector<uint8_t>;

// 小端读取
uint32_t rd32(const uint8_t* p);
uint64_t rd64(const uint8_t* p);
int32_t rdi32(const uint8_t* p);
int64_t rdi64(const uint8_t* p);
void put32(Bytes& b, uint32_t v);
void put64(Bytes& b, uint64_t v);
void put_i32(Bytes& b, int32_t v);
void put_i64(Bytes& b, int64_t v);
Bytes concat(std::initializer_list<Bytes> parts);
std::string to_hex(const uint8_t* p, size_t n);
std::string to_hex(const Bytes& b);
Bytes from_hex(const std::string& s);
bool random_bytes(uint8_t* out, size_t n);
uint64_t monotonic_ms();
std::string base64url_nopad(const Bytes& b);
std::string base64_encode(const Bytes& b);
Bytes base64_decode(const std::string& s);
Bytes sha1(const uint8_t* p, size_t n);
Bytes sha256(const uint8_t* p, size_t n);
Bytes sha512(const uint8_t* p, size_t n);
Bytes hmac_sha256(const Bytes& key, const Bytes& data);
Bytes pbkdf2_hmac_sha512(const Bytes& password, const Bytes& salt, uint32_t iterations, uint32_t dklen);

// 大端字节与整数的模幂，base/exp/mod 均为大端去前导零
Bytes mod_pow_be(const Bytes& base, const Bytes& exp, const Bytes& mod);
int bn_cmp_be(const Bytes& a, const Bytes& b);
Bytes bn_add_be(const Bytes& a, const Bytes& b);
Bytes bn_mul_mod_be(const Bytes& a, const Bytes& b, const Bytes& mod);
Bytes bn_sub_mod_be(const Bytes& a, const Bytes& b, const Bytes& mod);
Bytes pad_be256(const Bytes& a);

// AES-256-IGE，输入输出长度必须为 16 的倍数
bool aes_ige_encrypt(const Bytes& key, const Bytes& iv, const uint8_t* in, size_t len, Bytes& out);
bool aes_ige_decrypt(const Bytes& key, const Bytes& iv, const uint8_t* in, size_t len, Bytes& out);

uint64_t crc32_ieee(const uint8_t* data, size_t len);

std::wstring utf8_to_wide(const std::string& s);
std::string wide_to_utf8(const std::wstring& s);
bool wide_iequals(const std::wstring& a, const std::wstring& b);
std::wstring wide_printf(const char* fmt, ...);

} // namespace tgc
