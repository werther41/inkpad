// Runs the device's real connection code once and prints the outcome. Driven by run.py.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>
#include <unistd.h>
#include "cJSON.h"
#include "muse_parts.h"
#include "esp_timer.h"
#include "services.h"

static muse::Tokens s_tokens{"gadget-f70518", "access-1", "refresh-1"};
std::string settings::museToken() { return "mgst_test"; }
bool settings::loadMuse(muse::Tokens& t) { t = s_tokens; return true; }
bool settings::saveMuse(const muse::Tokens& t) {
    if (getenv("SAVE_FAILS")) return false;
    s_tokens = t;
    return true;
}

static int number(const char* name, int otherwise) { return getenv(name) ? atoi(getenv(name)) : otherwise; }

// Asks QUESTIONS things one after the other and connects again when the connection drops, like muse_chat.cpp.
class Phone : public musechat::Host {
public:
    int left = number("QUESTIONS", 1), audio = number("AUDIO", 0), sent = 0;
    bool asking = false;
    std::string phases, said, text, error;
    int64_t online = 0;
    bool stay() override {
        // STAY: seconds to stay connected without asking anything.
        if (const int s = number("STAY", 0); s && !left) return !online || esp_timer_get_time() - online < s * 1000000LL;
        return left || asking;
    }
    bool next(musechat::Question& q) override {
        if (!left || asking) return false;
        if (const int s = number("PAUSE", 0); s && sent && esp_timer_get_time() - online < s * 1000000LL) return false;
        q.text = getenv("LETTERS") ? std::string(number("LETTERS", 0), 'x') : "Hello?";
        q.audio = audio;
        q.read = [](size_t at, void* to, size_t n) -> size_t {
            if (getenv("CARD_FAILS") && at > 20000) return 0;
            for (size_t i = 0; i < n; i++) static_cast<uint8_t*>(to)[i] = static_cast<uint8_t>((at + i) * 31 >> 3);
            return n;
        };
        return true;
    }
    muse::Health health() override { return {82, 3900, false, true}; }
    void sending() override { asking = true, left--, sent++; }
    void phase(MusePhase p, const std::string& = {}) override {
        phases += static_cast<char>('0' + static_cast<int>(p));
        if (p == MusePhase::Online) online = esp_timer_get_time();
    }
    void heard(const std::string& s) override { said = s; }
    void answered(const std::string& s) override { text += (text.empty() ? "" : "|") + s, asking = false; }
    void failed(const std::string& s, const std::string& part = {}) override { error = s, text += part, asking = false; }
};

int main() {
    signal(SIGPIPE, SIG_IGN);
    std::atomic<bool> cancel{false}, saving{false};
    if (const char* ms = getenv("CANCEL_MS")) std::thread([&, n = atoi(ms)] { std::this_thread::sleep_for(std::chrono::milliseconds(n)); cancel = true; }).detach();
    Phone h;
    musechat::End e;
    int connections = 0;
    do {
        connections++;
        e = musechat::serve(h, cancel, saving);
        fprintf(stderr, "ended: %s\n", e.error.c_str());
    } while (e.dropped && h.stay() && connections < 3);
    cJSON* j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "error", (h.error.empty() ? e.error : h.error).c_str());
    cJSON_AddStringToObject(j, "text", h.text.c_str());
    cJSON_AddStringToObject(j, "heard", h.said.c_str());
    cJSON_AddStringToObject(j, "phases", h.phases.c_str());
    cJSON_AddNumberToObject(j, "sent", h.sent);
    cJSON_AddNumberToObject(j, "connections", connections);
    cJSON_AddBoolToObject(j, "pairAgain", e.pairAgain);
    cJSON_AddBoolToObject(j, "saving", saving);
    cJSON_AddStringToObject(j, "access", s_tokens.access.c_str());
    puts(cJSON_PrintUnformatted(j));
    fflush(stdout);
    _exit(0);
}
