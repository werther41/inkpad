#include "core/form.h"

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

bool formField(const std::string& body, const std::string& name, std::string& out) {
    size_t pos = 0;
    while (pos <= body.size()) {
        size_t end = body.find('&', pos);
        if (end == std::string::npos) end = body.size();
        if (body.compare(pos, name.size() + 1, name + "=") == 0) {
            out.clear();
            for (size_t i = pos + name.size() + 1; i < end; i++) {
                char c = body[i];
                if (c == '+') c = ' ';
                else if (c == '%') {
                    if (i + 2 >= end || hex(body[i + 1]) < 0 || hex(body[i + 2]) < 0) return false;
                    c = static_cast<char>(hex(body[i + 1]) << 4 | hex(body[i + 2]));
                    i += 2;
                }
                if (c == '\0') return false;
                out += c;
            }
            return true;
        }
        pos = end + 1;
    }
    return false;
}

std::string htmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&#39;"; break;
            default: out += c;
        }
    return out;
}

const TimeZone kTimeZones[] = {
    {"Pacific", "PST8PDT,M3.2.0,M11.1.0"},
    {"Mountain", "MST7MDT,M3.2.0,M11.1.0"},
    {"Arizona", "MST7"},
    {"Central", "CST6CDT,M3.2.0,M11.1.0"},
    {"Eastern", "EST5EDT,M3.2.0,M11.1.0"},
    {"Alaska", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"Hawaii", "HST10"},
    {"UTC", "UTC0"},
    {"London", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Central Europe", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"India", "IST-5:30"},
    {"China", "CST-8"},
    {"Japan", "JST-9"},
    {"Sydney", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
};
const int kTimeZoneCount = sizeof(kTimeZones) / sizeof(kTimeZones[0]);
