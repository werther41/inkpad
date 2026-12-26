#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace books {
// A file on the card, read in pieces.
struct Source {
    virtual ~Source() = default;
    virtual int64_t size() = 0;
    virtual size_t read(size_t offset, void* data, size_t size) = 0;  // less than asked for at the end or on an error
};

using In = std::function<size_t(uint8_t*, size_t)>;            // gives the next bytes; 0 = no more
using Out = std::function<bool(const uint8_t*, size_t)>;       // takes the next bytes; false = enough
enum class Unpacked { Ok, Enough, Damaged };
Unpacked inflate(const In& in, const Out& out);

class Zip {
public:
    struct Entry {
        std::string name;
        uint32_t offset, packed, size, crc;
        uint16_t method, flags;
    };
    bool open(Source& s);
    const Entry* find(const std::string& name) const;  // upper and lower case may differ if there is no exact match
    // The bytes from..to of a file, or fewer if it is shorter. A whole file is checked against its checksum.
    bool read(Source& s, const Entry& e, std::string& out, size_t from = 0, size_t to = SIZE_MAX) const;

private:
    std::vector<Entry> entries_;  // sorted by name
};
}  // namespace books
