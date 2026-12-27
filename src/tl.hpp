#pragma once
#include "util.hpp"
#include <stdexcept>

namespace tgc {

struct TlError : std::runtime_error {
    explicit TlError(const std::string& m) : std::runtime_error(m) {}
};

class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    explicit Reader(const Bytes& b) : p_(b.data()), n_(b.size()) {}

    size_t remaining() const { return n_ - pos_; }
    bool eof() const { return pos_ >= n_; }
    const uint8_t* cur() const { return p_ + pos_; }
    size_t pos() const { return pos_; }
    void need(size_t k) const { if (remaining() < k) throw TlError("tl underflow"); }

    uint8_t u8() { need(1); return p_[pos_++]; }
    uint32_t u32() { need(4); uint32_t v = rd32(p_ + pos_); pos_ += 4; return v; }
    int32_t i32() { return (int32_t)u32(); }
    uint64_t u64() { need(8); uint64_t v = rd64(p_ + pos_); pos_ += 8; return v; }
    int64_t i64() { return (int64_t)u64(); }
    Bytes raw(size_t k) { need(k); Bytes b(p_ + pos_, p_ + pos_ + k); pos_ += k; return b; }
    void skip(size_t k) { need(k); pos_ += k; }
    Bytes bytes() {
        size_t len = u8();
        if (len == 254) { len = (size_t)p_[pos_] | ((size_t)p_[pos_ + 1] << 8) | ((size_t)p_[pos_ + 2] << 16); need(3); pos_ += 3; }
        Bytes b = raw(len);
        size_t pad = (4 - ((len + (len >= 254 ? 4 : 1)) % 4)) % 4;
        skip(pad);
        return b;
    }
    std::string str() { Bytes b = bytes(); return std::string(b.begin(), b.end()); }
    void vector_begin(int32_t& count) {
        uint32_t c = u32();
        if (c != 0x1cb5c415u) throw TlError("not a vector");
        count = i32();
        if (count < 0 || count > 1000000) throw TlError("bad vector count");
    }
    uint32_t peek_ctor() const { need(4); return rd32(p_ + pos_); }

private:
    const uint8_t* p_;
    size_t n_;
    size_t pos_ = 0;
};

class Writer {
public:
    Bytes b;
    void u32(uint32_t v) { put32(b, v); }
    void i32(int32_t v) { put_i32(b, v); }
    void u64(uint64_t v) { put64(b, v); }
    void i64(int64_t v) { put_i64(b, v); }
    void bytes(const Bytes& v) {
        if (v.size() <= 253) b.push_back((uint8_t)v.size());
        else { b.push_back(254); b.push_back((uint8_t)(v.size() & 0xff)); b.push_back((uint8_t)((v.size() >> 8) & 0xff)); b.push_back((uint8_t)((v.size() >> 16) & 0xff)); }
        b.insert(b.end(), v.begin(), v.end());
        size_t units = v.size() + (v.size() <= 253 ? 1 : 4);
        while (units % 4) { b.push_back(0); units++; }
    }
    void str(const std::string& s) { bytes(Bytes(s.begin(), s.end())); }
    void raw(const Bytes& v) { b.insert(b.end(), v.begin(), v.end()); }
    void ctor(uint32_t id) { u32(id); }
};

// TL 长度前缀
void put_tl_bytes(Bytes& out, const uint8_t* p, size_t n);

} // namespace tgc
