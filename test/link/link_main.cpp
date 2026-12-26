// Runs the device's real connection code once and prints the outcome. Driven by run.py.
#include <chrono>
#include <csignal>
#include <cstdio>
#include <thread>
#include <unistd.h>
#include "cJSON.h"
#include "muse_parts.h"
#include "services.h"

static muse::Tokens s_tokens{"gadget-f70518", "access-1", "refresh-1"};
std::string settings::museToken() { return "mgst_test"; }
bool settings::loadMuse(muse::Tokens& t) { t = s_tokens; return true; }
bool settings::saveMuse(const muse::Tokens& t) {
    if (getenv("SAVE_FAILS")) return false;
    s_tokens = t;
    return true;
}

int main() {
    signal(SIGPIPE, SIG_IGN);
    std::atomic<bool> cancel{false}, saving{false};
    if (const char* ms = getenv("CANCEL_MS")) std::thread([&, n = atoi(ms)] { std::this_thread::sleep_for(std::chrono::milliseconds(n)); cancel = true; }).detach();
    const auto a = musetest::ask("Hello?", cancel, saving, [](MusePhase, const std::string& s) { fprintf(stderr, "note: %s\n", s.c_str()); });
    cJSON* j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "error", a.error.c_str());
    cJSON_AddStringToObject(j, "text", a.text.c_str());
    cJSON_AddBoolToObject(j, "pairAgain", a.pairAgain);
    cJSON_AddBoolToObject(j, "saving", saving);
    cJSON_AddStringToObject(j, "access", s_tokens.access.c_str());
    puts(cJSON_PrintUnformatted(j));
    fflush(stdout);
    _exit(0);
}
