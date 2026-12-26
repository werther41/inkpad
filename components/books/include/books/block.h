#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// A piece of text ready to be laid out: a paragraph, a heading, a list item. Notes and books both become these.
struct Block {
    enum Kind : uint8_t { Text, Heading, Item, More, Code, Row, Rule };  // More: another paragraph of the item above
    enum Mark : uint8_t { None, Bullet, Open, Done };
    enum Gap : uint8_t { Small = 1, Half = 4 };
    Kind kind = Text;
    uint8_t level = 1;  // of a heading; of an item, how deep it is
    Mark mark = None;
    bool quote = false;
    uint8_t after = 0;  // space below: Small, Half or a sum of them
    std::string text;   // may contain line breaks
};
struct Blocks {
    std::vector<Block> list;
    std::vector<std::pair<std::string, size_t>> anchors;  // places that links point to: name and which block
};

Blocks markdownBlocks(const std::string& s);              // without front matter
Blocks htmlBlocks(const std::string& s);                  // never fails; broken markup gives what can be read
