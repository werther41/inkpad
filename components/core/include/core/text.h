#pragma once
#include <string>
#include <vector>
#include "core/font.h"

// Reads one character and moves pos on. Broken UTF-8 gives U+FFFD, never an endless loop.
uint32_t nextChar(const std::string& s, size_t& pos);
int textWidth(const std::string& s, const Font& f);
std::vector<std::string> wrapText(const std::string& s, const Font& f, int width);
std::string ellipsize(const std::string& s, const Font& f, int width);
