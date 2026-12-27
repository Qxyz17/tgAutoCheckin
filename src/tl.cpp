#include "tl.hpp"

namespace tgc {

void put_tl_bytes(Bytes& out, const uint8_t* p, size_t n) {
    if (n <= 253) out.push_back((uint8_t)n);
    else {
        out.push_back(254);
        out.push_back((uint8_t)(n & 0xff));
        out.push_back((uint8_t)((n >> 8) & 0xff));
        out.push_back((uint8_t)((n >> 16) & 0xff));
    }
    out.insert(out.end(), p, p + n);
    size_t units = n + (n <= 253 ? 1 : 4);
    while (units % 4) { out.push_back(0); units++; }
}

} // namespace tgc
