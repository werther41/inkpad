#include "books/zip.h"
#include <algorithm>
#include <cstring>
#include <memory>

namespace books {
namespace {
constexpr size_t kWindow = 32768, kMaxEntries = 20000, kMaxDirectory = 2 * 1024 * 1024;

// How many codes there are of each length, and the symbols in order of their codes.
struct Huffman {
    uint16_t count[16];
    uint16_t symbol[288];
    bool build(const uint8_t* length, int n) {
        memset(count, 0, sizeof count);
        for (int i = 0; i < n; i++) count[length[i]]++;
        int left = 1;
        for (int l = 1; l < 16; l++) {
            left = left * 2 - count[l];
            if (left < 0) return false;  // more codes than fit
        }
        const int used = n - count[0];
        if (left > 0 && used > 1) return false;  // only a single code may leave others unused
        uint16_t at[16];
        at[1] = 0;
        for (int l = 1; l < 15; l++) at[l + 1] = at[l] + count[l];
        for (int i = 0; i < n; i++)
            if (length[i]) symbol[at[length[i]]++] = static_cast<uint16_t>(i);
        return true;
    }
};

class Inflater {
public:
    Inflater(const In& in, const Out& out) : in_(in), out_(out) {}
    Unpacked run() {
        bool last = false;
        while (!last && ok_ && !enough_) {
            last = bits(1);
            switch (bits(2)) {
                case 0: stored(); break;
                case 1: fixed(); break;
                case 2: dynamic(); break;
                default: ok_ = false;
            }
        }
        if (ok_ && !enough_) flush();
        return !ok_ ? Unpacked::Damaged : enough_ ? Unpacked::Enough : Unpacked::Ok;
    }

private:
    int byte() {
        if (at_ == have_) {
            have_ = in_(buffer_, sizeof buffer_);
            at_ = 0;
            if (!have_) return ok_ = false, 0;
        }
        return buffer_[at_++];
    }
    uint32_t bits(int n) {
        while (held_ < n && ok_) hold_ |= static_cast<uint32_t>(byte()) << held_, held_ += 8;
        const uint32_t v = hold_ & ((1u << n) - 1);
        hold_ >>= n;
        held_ -= n;
        return v;
    }
    int decode(const Huffman& h) {
        int code = 0, first = 0, index = 0;
        for (int l = 1; l < 16 && ok_; l++) {
            code |= static_cast<int>(bits(1));
            const int n = h.count[l];
            if (code - n < first) return h.symbol[index + code - first];
            index += n;
            first = (first + n) << 1;
            code <<= 1;
        }
        ok_ = false;
        return 0;
    }
    void put(uint8_t b) {
        window_[pos_++] = b;
        if (pos_ == kWindow) flush();
    }
    void flush() {
        if (pos_ && !out_(window_, pos_)) enough_ = true;
        if (pos_ == kWindow) full_ = true;
        pos_ = 0;
    }
    void stored() {
        hold_ = 0, held_ = 0;  // never holds a whole byte here
        uint32_t n = byte();
        n |= byte() << 8;
        uint32_t check = byte();
        check |= byte() << 8;
        if ((n ^ check) != 0xFFFF) ok_ = false;
        while (n-- && ok_ && !enough_) put(static_cast<uint8_t>(byte()));
    }
    void fixed() {
        uint8_t l[288];
        for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
        lengths_.build(l, 288);
        // All 30 distances have 5 bits. The two missing codes must not be used, so this isn't built the usual way.
        memset(distances_.count, 0, sizeof distances_.count);
        distances_.count[5] = 30;
        for (int i = 0; i < 30; i++) distances_.symbol[i] = static_cast<uint16_t>(i);
        codes();
    }
    void dynamic() {
        static constexpr uint8_t kOrder[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int nl = bits(5) + 257, nd = bits(5) + 1, nc = bits(4) + 4;
        uint8_t l[320] = {};
        if (nl > 286 || nd > 30) return void(ok_ = false);
        for (int i = 0; i < nc; i++) l[kOrder[i]] = static_cast<uint8_t>(bits(3));
        if (!ok_ || !lengths_.build(l, 19)) return void(ok_ = false);
        memset(l, 0, sizeof l);
        for (int i = 0; i < nl + nd && ok_;) {
            const int s = decode(lengths_);
            if (s < 16) {
                l[i++] = static_cast<uint8_t>(s);
                continue;
            }
            if (s == 16 && !i) return void(ok_ = false);
            const uint8_t v = s == 16 ? l[i - 1] : 0;
            int n = s == 16 ? 3 + bits(2) : s == 17 ? 3 + bits(3) : 11 + bits(7);
            if (i + n > nl + nd) return void(ok_ = false);
            while (n--) l[i++] = v;
        }
        if (!ok_ || !l[256] || !lengths_.build(l, nl) || !distances_.build(l + nl, nd)) return void(ok_ = false);
        codes();
    }
    void codes() {
        static constexpr uint16_t kLength[] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr uint8_t kLengthBits[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static constexpr uint16_t kDistance[] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        while (ok_ && !enough_) {
            int s = decode(lengths_);
            if (!ok_ || s == 256) return;
            if (s < 256) {
                put(static_cast<uint8_t>(s));
                continue;
            }
            s -= 257;
            if (s >= 29) return void(ok_ = false);
            int n = kLength[s] + bits(kLengthBits[s]);
            const int d = decode(distances_);
            if (!ok_ || d >= 30) return void(ok_ = false);
            const size_t back = kDistance[d] + bits(d < 4 ? 0 : d / 2 - 1);
            if (!ok_ || back > (full_ ? kWindow : pos_)) return void(ok_ = false);
            while (n-- && !enough_) put(window_[(pos_ + kWindow - back) % kWindow]);
        }
    }
    const In& in_;
    const Out& out_;
    bool ok_ = true, enough_ = false, full_ = false;
    uint32_t hold_ = 0;
    int held_ = 0;
    size_t at_ = 0, have_ = 0, pos_ = 0;
    Huffman lengths_, distances_;
    uint8_t buffer_[8192];
    uint8_t window_[kWindow];
};

uint32_t crc32(uint32_t crc, const uint8_t* p, size_t n) {
    static constexpr uint32_t kTable[] = {0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
                                          0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c};
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = kTable[crc & 15] ^ crc >> 4;
        crc = kTable[crc & 15] ^ crc >> 4;
    }
    return ~crc;
}

uint32_t u16(const uint8_t* p) { return p[0] | p[1] << 8; }
uint32_t u32(const uint8_t* p) { return u16(p) | u16(p + 2) << 16; }
std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return s;
}
}  // namespace

Unpacked inflate(const In& in, const Out& out) {
    const auto i = std::make_unique<Inflater>(in, out);  // about 42 KB, too much for a stack
    return i->run();
}

bool Zip::open(Source& s) {
    entries_.clear();
    const int64_t size = s.size();
    if (size < 22 || size > INT32_MAX) return false;
    // The list of files is found from the end, which may be followed by a comment.
    std::vector<uint8_t> b(static_cast<size_t>(std::min<int64_t>(size, 22 + 65535)));
    size_t tail = std::min<size_t>(b.size(), 1024);  // nearly always enough
    const uint8_t* end = nullptr;
    while (!end) {
        if (s.read(static_cast<size_t>(size) - tail, b.data(), tail) != tail) return false;
        for (size_t i = tail - 22 + 1; i-- > 0 && !end;)
            if (!memcmp(&b[i], "PK\5\6", 4)) end = &b[i];
        if (!end && tail == b.size()) return false;
        if (!end) tail = b.size();
    }
    const size_t count = u16(end + 10), length = u32(end + 12), offset = u32(end + 16);
    if (count > kMaxEntries || length > kMaxDirectory || offset > static_cast<size_t>(size) || length > static_cast<size_t>(size) - offset) return false;
    b.assign(length, 0);
    if (s.read(offset, b.data(), length) != length) return false;
    for (size_t at = 0, i = 0; i < count; i++) {
        if (length - at < 46 || memcmp(&b[at], "PK\1\2", 4)) return false;
        const uint8_t* p = &b[at];
        const size_t name = u16(p + 28), all = 46 + name + u16(p + 30) + u16(p + 32);
        if (length - at < all) return false;
        Entry e;
        e.name.assign(reinterpret_cast<const char*>(p + 46), name);
        e.flags = static_cast<uint16_t>(u16(p + 8)), e.method = static_cast<uint16_t>(u16(p + 10));
        e.crc = u32(p + 16), e.packed = u32(p + 20), e.size = u32(p + 24), e.offset = u32(p + 42);
        entries_.push_back(std::move(e));
        at += all;
    }
    std::sort(entries_.begin(), entries_.end(), [](const Entry& x, const Entry& y) { return x.name < y.name; });
    return true;
}

const Zip::Entry* Zip::find(const std::string& name) const {
    const auto it = std::lower_bound(entries_.begin(), entries_.end(), name, [](const Entry& e, const std::string& n) { return e.name < n; });
    if (it != entries_.end() && it->name == name) return &*it;
    const std::string low = lower(name);
    for (const auto& e : entries_)
        if (e.name.size() == name.size() && lower(e.name) == low) return &e;
    return nullptr;
}

bool Zip::read(Source& s, const Entry& e, std::string& out, size_t from, size_t to) const {
    out.clear();
    to = std::min<size_t>(to, e.size);
    if (from >= to) return from == 0 && e.size == 0;
    uint8_t h[30];
    if (e.flags & 1 || (e.method != 0 && e.method != 8) || s.read(e.offset, h, sizeof h) != sizeof h || memcmp(h, "PK\3\4", 4)) return false;
    size_t at = e.offset + sizeof h + u16(h + 26) + u16(h + 28), left = e.packed, done = 0;
    uint32_t crc = 0;
    out.reserve(std::min<size_t>(to - from, 4 * 1024 * 1024));  // the size may be a lie
    const In in = [&](uint8_t* p, size_t n) {
        n = s.read(at, p, std::min(n, left));
        at += n, left -= n;
        return n;
    };
    const Out take = [&](const uint8_t* p, size_t n) {
        crc = crc32(crc, p, n);
        const size_t a = std::max(from, done), b = std::min(to, done + n);
        if (a < b) out.append(reinterpret_cast<const char*>(p + (a - done)), b - a);
        done += n;
        return done < to || (to == e.size && done == to);
    };
    bool ok;
    if (e.method == 8) {
        const Unpacked r = inflate(in, take);
        ok = r == Unpacked::Enough ? to < e.size : r == Unpacked::Ok;
    } else {
        const auto piece = std::make_unique<uint8_t[]>(8192);
        while (const size_t n = in(piece.get(), 8192))
            if (!take(piece.get(), n)) break;
        ok = done >= to;
    }
    if (ok && to == e.size) ok = done == e.size && crc == e.crc;
    if (!ok) out.clear();
    return ok;
}
}  // namespace books
