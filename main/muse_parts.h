#pragma once
#include <atomic>
#include <string>
#include "core/app.h"
#include "muse/protocol.h"

// The two halves of the Muse test. Both run on the "muse" task (muse_test.cpp).
namespace musetest {
using Note = void (*)(MusePhase phase, const std::string& note);

// Turns Bluetooth on, waits for the phone, and turns it off again. Empty result: paired.
std::string runPairing(const std::string& gadgetToken, const std::atomic<bool>& cancel, Note note);
void pressConfirm();

struct Answer {
    std::string error;  // empty: worked
    std::string text;
    bool pairAgain = false;
    int freeLowKb = 0;  // least free internal memory at any moment
};
// `saving` is true while a new sign-in is being fetched and stored: don't cut the power then.
Answer ask(const std::string& message, const std::atomic<bool>& cancel, std::atomic<bool>& saving, Note note);
}  // namespace musetest
