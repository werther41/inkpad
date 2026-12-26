#pragma once
#include <memory>
#include <string>
#include "cJSON.h"
#include "notes/sync.h"

// Reading JSON, and one question to the Fast Note Sync server.
namespace notes {
constexpr int kNotFound = 430, kNoMatch = 442, kNoVault = 420;

struct FreeJson {
    void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, FreeJson>;
const cJSON* get(const cJSON* j, const char* key);
bool text(const cJSON* j, const char* key, std::string& out);  // false: not there, or not text
int64_t number(const cJSON* j, const char* key);
std::string print(const cJSON* j);  // "" if there isn't enough memory

struct Answer {
    Json root;
    const cJSON* data = nullptr;
    int code = 0;  // the server's own number; it always uses HTTP 200
    bool ok = false;
    std::string error;
};
Answer ask(Api& api, const std::string& path, const std::string& body = "");
std::string explain(int http, int code);
}  // namespace notes
