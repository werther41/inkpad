#include "muse/protocol.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <memory>
#include "cJSON.h"

namespace muse {
namespace {
constexpr size_t kMaxControl = 256 * 1024, kMaxLine = 256 * 1024, kMaxText = 16 * 1024, kMaxHeldBytes = 128 * 1024;
constexpr uint32_t kQuietMs = 3000;

struct Free {
    void operator()(cJSON* j) const { cJSON_Delete(j); }
};
using Json = std::unique_ptr<cJSON, Free>;
Json parse(const std::string& s) { return Json(cJSON_ParseWithLength(s.data(), s.size())); }
const cJSON* get(const cJSON* j, const char* key) { return cJSON_GetObjectItemCaseSensitive(j, key); }
std::string str(const cJSON* j, const char* key) {
    const cJSON* v = get(j, key);
    return cJSON_IsString(v) ? v->valuestring : "";
}
std::string print(const Json& j) {
    char* p = cJSON_PrintUnformatted(j.get());
    std::string s = p ? p : "";
    cJSON_free(p);
    return s;
}
std::string either(const std::string& a, const std::string& b) { return a.empty() ? b : a; }
bool headerSafe(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c > ' ' && c < 127; });
}
// Drops control characters other than new lines; tabs become spaces.
std::string clean(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); i++) {
        const uint8_t c = s[i];
        if (c == '\t') out += ' ';
        else if (c == 0xC2 && i + 1 < s.size() && static_cast<uint8_t>(s[i + 1]) < 0xA0) i++;
        else if (c == '\n' || (c >= 0x20 && c != 0x7F)) out += s[i];
    }
    return out;
}
bool terminal(const std::string& s) {
    return s == "completed" || s == "failed" || s == "errored" || s == "cancelled" || s == "canceled";
}
// The last assistant message in Muse's structured transcript.
std::string transcript(const cJSON* t) {
    if (cJSON_IsString(t)) return t->valuestring;
    std::string out;
    const cJSON* message;
    cJSON_ArrayForEach(message, get(t, "messages")) {
        if (str(message, "role") != "assistant") continue;
        out.clear();
        const cJSON* part;
        cJSON_ArrayForEach(part, get(message, "content")) {
            if (str(part, "type") == "text") out += (out.empty() ? "" : "\n") + str(part, "text");
        }
    }
    return out;
}
}  // namespace

VmList parseVmList(const std::string& json, Vm& out) {
    const Json root = parse(json);
    const cJSON* list = get(root.get(), "vm_list");
    if (!cJSON_IsArray(list)) return VmList::Bad;
    bool found = false;
    const cJSON* e;
    cJSON_ArrayForEach(e, list) {
        Vm vm{str(e, "vm_id"), str(e, "vm_auth_token"), str(e, "vm_state") == "SUSPENDED", ""};
        if (vm.id.empty()) {  // the first part of its address
            const std::string url = either(str(e, "vm_ws_url"), str(e, "vm_url"));
            const size_t from = url.find("://"), dot = url.find('.', from == std::string::npos ? 0 : from);
            if (from != std::string::npos && dot != std::string::npos) vm.id = url.substr(from + 3, dot - from - 3);
        }
        if (vm.id.size() > 127 || !headerSafe(vm.id) || !headerSafe(vm.token)) continue;
        const bool preferred = cJSON_IsTrue(get(e, "default"));
        // Short plain words only, to find out how Muse says that it sleeps. Never tokens, names or addresses.
        const cJSON* f;
        cJSON_ArrayForEach(f, e) {
            const std::string key = f->string ? f->string : "", value = cJSON_IsString(f) ? f->valuestring : cJSON_IsBool(f) ? cJSON_IsTrue(f) ? "yes" : "no" : "";
            const auto has = [&](const char* s) { return key.find(s) != std::string::npos; };
            const bool plain = !value.empty() && value.size() <= 20 && value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_-") == std::string::npos;
            const bool telling = cJSON_IsBool(f) || has("stat") || has("phase") || has("health");
            vm.about += (vm.about.empty() ? "" : ", ") + key.substr(0, 24) + (plain && telling && !has("token") && !has("name") && !has("id") ? "=" + value : "");
        }
        if (!found || preferred) out = vm;
        found = true;
        if (preferred) break;
    }
    return found ? VmList::Ok : VmList::Empty;
}

bool parseTokens(const std::string& json, Tokens& io) {
    const Json root = parse(json);
    const cJSON* j = root.get();
    if (cJSON_IsObject(get(j, "payload"))) j = get(j, "payload");
    const std::string access = str(j, "access_token"), refresh = str(j, "refresh_token");
    if (!headerSafe(access) || !headerSafe(refresh)) return false;
    io.access = access;
    io.refresh = refresh;
    return true;
}

std::string refreshHeader(const std::string& t) {  // the prefix may already be there; twice is refused
    const size_t colon = t.rfind(':');
    return "Bearer hatch_refresh:" + (colon == std::string::npos ? t : t.substr(colon + 1));
}

std::string refreshBody(const std::string& node, const std::string& gadgetToken) {
    const Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "device_id", node.c_str());
    if (!gadgetToken.empty()) cJSON_AddStringToObject(j.get(), "sdk_token", gadgetToken.c_str());
    return print(j);
}

std::string wakeBody(const std::string& vmId) {
    const Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "vm_id", vmId.c_str());
    return print(j);
}

std::string packTokens(const Tokens& t) { return t.node + '\n' + t.access + '\n' + t.refresh; }

bool unpackTokens(const std::string& s, Tokens& out) {
    const size_t a = s.find('\n'), b = a == std::string::npos ? a : s.find('\n', a + 1);
    if (b == std::string::npos) return false;
    Tokens t{s.substr(0, a), s.substr(a + 1, b - a - 1), s.substr(b + 1)};
    if (!headerSafe(t.node) || !headerSafe(t.access) || !headerSafe(t.refresh)) return false;
    out = t;
    return true;
}

bool validGadgetToken(const std::string& s) {
    return s.size() > 5 && s.size() <= 96 && s.compare(0, 5, "mgst_") == 0 &&
           std::all_of(s.begin(), s.end(), [](unsigned char c) { return isalnum(c) || c == '_' || c == '-' || c == '.'; });
}

constexpr const char* kGuide =
    "# inkpad\n\nA pocket e-paper notebook: 480x800, black and white, no touch, with buttons and a microphone. Its owner reads notes, todos and books on it, "
    "records voice notes, and talks to you by holding the BOOT button on its Muse screen.\n\n"
    "- Your answers appear as text in short pages. Headings, lists and bold work; pictures, tables and links don't.\n"
    "- You can't draw on its screen, press its buttons, or read its notes, recordings or books.\n"
    "- It is only reachable while its Muse screen is in use. It sleeps after a few minutes, and only its owner can wake it.\n";

std::string registerMessage(const std::string& requestId, const std::string& node, const std::string& version) {
    const Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "type", "req");
    cJSON_AddStringToObject(j.get(), "id", requestId.c_str());
    cJSON_AddStringToObject(j.get(), "method", "link.register");
    cJSON* p = cJSON_AddObjectToObject(j.get(), "params");
    cJSON_AddStringToObject(p, "node_id", node.c_str());
    // The name it had while pairing, as the SDK's gadgets do.
    std::string name = "MuseGadget-" + node.substr(node.rfind('-') + 1);
    std::transform(name.begin() + 11, name.end(), name.begin() + 11, [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    cJSON_AddStringToObject(p, "display_name", name.c_str());
    cJSON_AddStringToObject(p, "platform", "esp32");
    cJSON_AddStringToObject(p, "version", version.c_str());
    cJSON_AddStringToObject(p, "device_family", "gadget");
    cJSON_AddStringToObject(p, "model_id", "inkpad");
    cJSON_AddStringToObject(cJSON_AddObjectToObject(p, "metadata"), "model_name", "inkpad");
    cJSON_AddBoolToObject(p, "is_wakeup_supported", false);
    // The two every gadget has. Both only read; Muse can't make inkpad do anything.
    cJSON* commands = cJSON_AddObjectToObject(p, "commands_v2");
    for (const auto& [command, about] : {std::pair{"device.health", "Report inkpad's battery level (percent), voltage, and whether it is charging or on USB power (null if not known)"},
                                         std::pair{"device.guide", "This device's usage guide (Markdown): what it is, its controls and limits."}}) {
        cJSON* c = cJSON_AddObjectToObject(commands, command);
        cJSON_AddStringToObject(c, "description", about);
        cJSON_AddObjectToObject(c, "required");
        cJSON_AddObjectToObject(c, "optional");
    }
    return print(j);
}

const char* const kHeartbeat = R"({"method":"link.heartbeat"})";

std::string invokeAnswer(const std::string& invokeId, const std::string& command, const Health& h) {
    const Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "method", "link.result");
    cJSON_AddStringToObject(j.get(), "id", invokeId.c_str());
    const bool health = command == "device.health", guide = command == "device.guide";
    cJSON_AddBoolToObject(j.get(), "ok", health || guide);
    if (!health && !guide) cJSON_AddStringToObject(j.get(), "error", "inkpad doesn't have this command");
    else if (cJSON* p = cJSON_AddObjectToObject(j.get(), "payload"); guide) {
        cJSON_AddStringToObject(p, "format", "markdown");
        cJSON_AddStringToObject(p, "guide", kGuide);
    } else {
        if (h.battery >= 0) cJSON_AddNumberToObject(p, "battery_percent", h.battery);
        else cJSON_AddNullToObject(p, "battery_percent");
        if (h.millivolts > 0) cJSON_AddNumberToObject(p, "battery_mv", h.millivolts);
        else cJSON_AddNullToObject(p, "battery_mv");
        cJSON_AddBoolToObject(p, "charging", h.charging);
        cJSON_AddBoolToObject(p, "usb_power", h.usb);
    }
    return print(j);
}

std::string chatBody(const std::string& node, const std::string& text) {
    const Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "node_id", node.c_str());
    cJSON_AddStringToObject(j.get(), "message", text.c_str());
    cJSON_AddStringToObject(j.get(), "output_modality", "text");
    return print(j);
}

void voiceBody(const std::string& node, std::string& before, std::string& after) {
    const Json j(cJSON_CreateObject());
    cJSON_AddStringToObject(j.get(), "node_id", node.c_str());
    cJSON_AddStringToObject(j.get(), "message", "");
    cJSON_AddStringToObject(j.get(), "output_modality", "text");
    cJSON* item = cJSON_CreateObject();
    cJSON_AddItemToArray(cJSON_AddArrayToObject(j.get(), "items"), item);
    cJSON_AddStringToObject(item, "type", "file");
    cJSON_AddStringToObject(item, "mime_type", "audio/wav");
    cJSON_AddStringToObject(item, "filename", "voice_note.wav");
    cJSON_AddStringToObject(item, "data_base64", "@");  // last, so that the audio can go in between
    const std::string s = print(j);
    const size_t at = s.rfind("\"@\"");
    before = at == std::string::npos ? "" : s.substr(0, at + 1);
    after = at == std::string::npos ? "" : s.substr(at + 2);
}

std::string withLength(const std::string& json) {
    std::string s;
    for (int i = 0; i < 4; i++) s += static_cast<char>(json.size() >> (8 * i));
    return s + json;
}

bool Control::feed(const uint8_t* data, size_t len, std::vector<Item>& out) {
    buf_.append(reinterpret_cast<const char*>(data), len);
    while (buf_.size() >= 4) {
        size_t n = 0;
        for (int i = 0; i < 4; i++) n |= static_cast<size_t>(static_cast<uint8_t>(buf_[i])) << (8 * i);
        if (n > kMaxControl) return false;
        if (buf_.size() < 4 + n) break;
        const Json j = parse(buf_.substr(4, n));
        buf_.erase(0, 4 + n);
        if (!cJSON_IsObject(j.get())) continue;  // empty ones keep the connection open
        const std::string id = str(j.get(), "id"), method = str(j.get(), "method"), event = str(j.get(), "event");
        if (id == id_ && method.empty()) {
            const cJSON* error = get(j.get(), "error");
            const bool bad = (error && !cJSON_IsNull(error) && !cJSON_IsFalse(error)) || cJSON_IsFalse(get(j.get(), "ok"));
            out.push_back({bad ? Event::Rejected : Event::Registered, id, str(get(j.get(), "result"), "status")});
        } else if (event == "link.unpaired" || event == "node.unpaired") {
            out.push_back({Event::Unpaired, id, ""});
        } else if (method == "link.invoke" && !id.empty()) {
            out.push_back({Event::Invoke, id, str(j.get(), "command")});
        }
    }
    return true;
}

Turn::Reply* Turn::find(const std::string& id) {
    for (auto& r : replies_)
        if (r.id == id) return &r;
    return nullptr;
}

void Turn::begin() {
    std::string rest = std::move(buf_);  // half a line may already be here
    const bool skipping = skipping_;
    *this = Turn();
    buf_ = std::move(rest);
    skipping_ = skipping;
    asking_ = true;
}

bool Turn::feed(const uint8_t* data, size_t len, uint32_t nowMs) {
    if (skipping_) {
        const void* stop = memchr(data, '\n', len);
        if (!stop) return true;
        const size_t n = static_cast<const uint8_t*>(stop) - data + 1;
        data += n, len -= n;
        skipping_ = false;
    }
    buf_.append(reinterpret_cast<const char*>(data), len);
    size_t from = 0;
    for (size_t end; (end = buf_.find('\n', from)) != std::string::npos; from = end + 1) line(buf_.substr(from, end - from), nowMs);
    buf_.erase(0, from);
    if (buf_.size() > kMaxLine) buf_.clear(), skipping_ = true;  // far too long to be an answer
    return !overflow_;
}

bool Turn::acknowledge(const std::string& json, uint32_t nowMs) {
    const Json root = parse(json);
    const cJSON* j = root.get();
    if (get(j, "result")) j = get(j, "result");
    for (const char* key : {"message_id", "reply_to_message_id"})
        if (const std::string id = str(j, key); !id.empty()) mine_.insert(id);
    if (mine_.empty()) return false;
    session_ = str(j, "session_id");
    acked_ = true;
    last_ = nowMs;
    const std::string held = std::move(held_);
    held_.clear();
    for (size_t from = 0, end; (end = held.find('\n', from)) != std::string::npos; from = end + 1) line(held.substr(from, end - from), nowMs);
    return true;
}

void Turn::line(const std::string& json, uint32_t nowMs) {
    if (!asking_) return;
    const Json root = parse(json);
    const cJSON* p = get(root.get(), "payload");
    if (str(root.get(), "type") != "event" || !cJSON_IsObject(p)) return;
    const std::string name = str(root.get(), "event");
    const bool status = name == "agent.status" || name == "task.status";
    const bool done = name == "delta.message_done", whole = name == "message.assistant", append = name == "delta.text_append", user = name == "message.user";
    if (!status && !user && !done && !whole && !append && name != "delta.message_start") return;
    if (!acked_) {
        if (heldLines_ >= 1000 || held_.size() + json.size() > kMaxHeldBytes) overflow_ = true;
        else {
            held_ += json + '\n';
            heldLines_++;
        }
        return;
    }
    const std::string session = either(str(p, "session_id"), str(root.get(), "session_id"));
    if (!session.empty() && !session_.empty() && session != session_) return;
    const std::string parent = either(str(p, "reply_to_message_id"), str(p, "parent_message_id"));
    const bool foreign = !parent.empty() && !mine_.count(parent);

    if (status) {
        if (foreign) return;
        const std::string state = str(p, "status"), activity = str(p, "activity_code");
        if (name == "task.status" && !state.empty()) finished_ = terminal(state);
        if (!activity.empty()) busy_ = activity != "online" && activity != "idle" && !terminal(activity);
        else if (!state.empty()) busy_ = state != "idle" && !terminal(state);
        if (finished_) busy_ = false;
        last_ = nowMs;
        return;
    }
    const std::string id = either(either(str(p, "message_id"), str(root.get(), "message_id")), str(p, "id"));
    if (user) {
        if (!mine_.count(id)) return;
        // "<what was said>\n[file:audio/wav ...]", or "[Voice note]" while Muse is still listening.
        std::string said = either(str(p, "display_text"), str(p, "content"));
        if (said.empty()) said = str(p, "text");
        said.resize(std::min(said.size(), said.find("[file:")));
        while (!said.empty() && static_cast<uint8_t>(said.back()) <= ' ') said.pop_back();
        if (!said.empty() && said != "[Voice note]" && said.size() <= kMaxText) heard_ = clean(said);
        last_ = nowMs;
        return;
    }
    if (id.empty() || str(p, "role") == "user") return;
    Reply* r = find(id);
    if (foreign || (!r && ignored_.count(id))) {
        if (!r && ignored_.size() < 256) ignored_.insert(id);
        return;
    }
    if (!r) {
        if (replies_.size() >= 16) {
            overflow_ = true;
            return;
        }
        replies_.push_back({id, "", false});
        r = &replies_.back();
        mine_.insert(id);  // later parts may answer this one
    }
    last_ = nowMs;
    if (append) r->text += clean(str(p, "text"));
    if (done || whole) {
        const cJSON* shown = get(p, "display_text");
        std::string final = cJSON_IsString(shown) ? shown->valuestring : transcript(get(p, "transcript"));
        if (final.empty() && !cJSON_IsString(shown)) final = str(p, "content");
        if (!final.empty()) r->text = clean(final);
        if (done || !cJSON_IsFalse(get(p, "display_text_ready"))) r->done = true;
    }
    if (r->text.size() > kMaxText) overflow_ = true;
}

bool Turn::complete(uint32_t nowMs) const {
    if (!acked_ || busy_ || text().empty()) return false;
    for (const auto& r : replies_)
        if (!r.done) return false;
    return finished_ || nowMs - last_ >= kQuietMs;
}

bool Turn::unanswered(uint32_t nowMs) const { return acked_ && finished_ && text().empty() && nowMs - last_ >= kQuietMs; }

std::string Turn::text() const {
    std::string s;
    for (const auto& r : replies_) {
        const size_t a = r.text.find_first_not_of(" \n"), b = r.text.find_last_not_of(" \n");
        if (a != std::string::npos) s += (s.empty() ? "" : "\n\n") + r.text.substr(a, b - a + 1);
    }
    return s;
}

Exchange& Chat::add() {
    const int64_t id = list.empty() ? 1 : list.back().id + 1;
    if (list.size() >= kMax) list.erase(list.begin());
    list.emplace_back();
    list.back().id = id;
    return list.back();
}

Exchange* Chat::find(int64_t id) {
    for (auto& e : list)
        if (e.id == id) return &e;
    return nullptr;
}

std::string Chat::pack() const {
    const Json j(cJSON_CreateObject());
    cJSON* a = cJSON_AddArrayToObject(j.get(), "chat");
    for (const auto& e : list) {
        cJSON* o = cJSON_CreateObject();
        cJSON_AddItemToArray(a, o);
        cJSON_AddNumberToObject(o, "id", static_cast<double>(e.id));
        cJSON_AddBoolToObject(o, "spoken", e.spoken);
        cJSON_AddStringToObject(o, "you", e.you.c_str());
        cJSON_AddStringToObject(o, "muse", e.muse.c_str());
        cJSON_AddStringToObject(o, "error", e.error.c_str());
        if (e.recording) cJSON_AddNumberToObject(o, "recording", static_cast<double>(e.recording));
    }
    return print(j);
}

bool Chat::unpack(const std::string& s, Chat& out) {
    const Json j = parse(s);
    const cJSON* a = get(j.get(), "chat");
    if (!cJSON_IsArray(a)) return false;
    out.list.clear();
    const cJSON* o;
    cJSON_ArrayForEach(o, a) {
        const auto number = [&](const char* key) {
            const cJSON* v = get(o, key);
            return cJSON_IsNumber(v) && v->valuedouble > 0 && v->valuedouble < 1e15 ? static_cast<int64_t>(v->valuedouble) : 0;
        };
        const int64_t n = number("id");
        if (n <= (out.list.empty() ? 0 : out.list.back().id)) continue;
        out.list.push_back({n, !cJSON_IsFalse(get(o, "spoken")), str(o, "you"), str(o, "muse"), str(o, "error"), number("recording")});
        if (out.list.size() > kMax) out.list.erase(out.list.begin());
    }
    return true;
}

std::string wsHeader(uint8_t opcode, size_t len, const uint8_t mask[4]) {
    std::string h(1, static_cast<char>(0x80 | opcode));
    const int bytes = len < 126 ? 0 : len < 65536 ? 2 : 8;
    h += static_cast<char>(0x80 | (bytes == 0 ? len : bytes == 2 ? 126 : 127));
    for (int i = bytes - 1; i >= 0; i--) h += static_cast<char>(static_cast<uint64_t>(len) >> (8 * i));
    return h.append(reinterpret_cast<const char*>(mask), 4);
}

WsParse wsParse(const uint8_t* d, size_t len, size_t maxPayload, WsFrame& out) {
    if (len < 2) return WsParse::NeedMore;
    if (d[0] & 0x70 || d[1] & 0x80) return WsParse::Bad;  // extensions we never asked for, or masked by a server
    out.final = d[0] & 0x80;
    out.opcode = d[0] & 0x0F;
    const int bytes = (d[1] & 0x7F) < 126 ? 0 : (d[1] & 0x7F) == 126 ? 2 : 8;
    out.header = 2 + bytes;
    if (len < out.header) return WsParse::NeedMore;
    uint64_t size = bytes ? 0 : d[1] & 0x7F;
    for (int i = 0; i < bytes; i++) size = size << 8 | d[2 + i];
    if (size > maxPayload || (out.opcode >= 8 && (size > 125 || !out.final))) return WsParse::Bad;
    out.size = static_cast<size_t>(size);
    return len < out.header + out.size ? WsParse::NeedMore : WsParse::Ok;
}

int httpStatus(const std::string& h) {
    if (h.size() < 12 || h.compare(0, 5, "HTTP/") != 0 || h[8] != ' ') return 0;
    int n = 0;
    for (int i = 9; i < 12; i++) {
        if (h[i] < '0' || h[i] > '9') return 0;
        n = n * 10 + h[i] - '0';
    }
    return n;
}

std::string urlEscape(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (isalnum(c) || strchr("-_.!~*'()", c)) out += static_cast<char>(c);
        else {
            out += '%';
            out += "0123456789ABCDEF"[c >> 4];
            out += "0123456789ABCDEF"[c & 15];
        }
    }
    return out;
}
}  // namespace muse
