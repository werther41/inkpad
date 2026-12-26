#pragma once
#include <string>
#include <string_view>

// Reads XML and HTML one tag or piece of text at a time. Forgiving: it never fails and always moves on.
struct Token {
    enum Kind { End, Text, Open, Close } kind = End;
    bool empty = false;       // <br/>
    std::string name;         // lower case, without a prefix: "dc:title" gives "title"
    std::string_view body;    // the attributes, or the text with its entities
    bool exact = false;       // text from CDATA, which has no entities
};
class Markup {
public:
    explicit Markup(std::string_view s) : s_(s) {}
    bool next(Token& t);
    void skipTo(const std::string& name);  // past </name>, for scripts and styles

private:
    std::string_view s_;
    size_t at_ = 0;
};
std::string attribute(std::string_view attributes, std::string_view name);  // also finds "opf:role" for "role"
void decodeText(std::string_view s, std::string& out);                       // entities to letters
std::string plainText(const Token& t);
std::string tidy(const std::string& s);            // what the fonts can show, with single spaces and none at the ends
std::string toUtf8(std::string s);                 // from UTF-16 or Windows-1252 if it says so
