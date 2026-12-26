#include "notes/server.h"

namespace notes {
const cJSON* get(const cJSON* j, const char* key) { return cJSON_GetObjectItemCaseSensitive(j, key); }

bool text(const cJSON* j, const char* key, std::string& out) {
    const cJSON* v = get(j, key);
    if (!cJSON_IsString(v)) return false;
    out = v->valuestring;
    return true;
}

int64_t number(const cJSON* j, const char* key) {
    const cJSON* v = get(j, key);
    return cJSON_IsNumber(v) ? static_cast<int64_t>(v->valuedouble) : 0;
}

std::string print(const cJSON* j) {
    char* p = cJSON_PrintUnformatted(j);
    std::string s = p ? p : "";
    cJSON_free(p);
    return s;
}

std::string explain(int http, int code) {
    switch (code) {
        case 306: case 307: case 308: case 309: return "The notes server didn't accept the token. Check it in Setup.";
        case 310: return "The notes token has expired. Make a new one and add it in Setup.";
        case 312: case 313: case 314: case 315: return "The notes token isn't allowed to do this. Check its permissions.";
        case kNoVault: return "The notes server has no vault with that name. Check it in Setup.";
        case 303: return "The notes server is busy. Try again later.";
        default: break;
    }
    if (http == 401 || http == 403) return "The notes server refused the connection (code " + std::to_string(http) + ").";
    if (!http) return "Couldn't reach your notes server.";
    return "The notes server had a problem (code " + std::to_string(code ? code : http) + ").";
}

Answer ask(Api& api, const std::string& path, const std::string& body) {
    Answer a;
    std::string reply;
    const int http = api.call(path, body, reply);
    if (http) a.root.reset(cJSON_ParseWithLength(reply.data(), reply.size()));
    a.code = static_cast<int>(number(a.root.get(), "code"));
    a.data = get(a.root.get(), "data");
    a.ok = http == 200 && cJSON_IsTrue(get(a.root.get(), "status"));
    if (!a.ok) a.error = explain(http, a.code);
    return a;
}
}  // namespace notes
