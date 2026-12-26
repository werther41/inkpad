#pragma once
#include <string>

// Helpers for the setup web page.
bool formField(const std::string& body, const std::string& name, std::string& out);
std::string htmlEscape(const std::string& s);

struct TimeZone {
    const char* name;
    const char* posix;
};
extern const TimeZone kTimeZones[];
extern const int kTimeZoneCount;
