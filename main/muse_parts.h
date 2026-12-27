#pragma once
#include <atomic>
#include <functional>
#include <string>
#include "core/app.h"
#include "muse/protocol.h"

// The two halves of Muse, pairing and talking. Both run on the "muse" task (muse_chat.cpp).
namespace musechat {
using Note = void (*)(MusePhase phase, const std::string& note);

// Turns Bluetooth on, waits for the phone, and turns it off again. Empty result: paired.
std::string runPairing(const std::string& gadgetToken, const std::atomic<bool>& cancel, Note note);
void pressConfirm();

struct Question {
    std::string text;
    size_t audio = 0;  // or a WAV file of this many bytes, read in pieces
    std::function<size_t(size_t at, void* to, size_t n)> read;
};

// What the connection needs from the rest of inkpad, and tells it.
class Host {
public:
    virtual ~Host() = default;
    virtual bool stay() = 0;                 // false: hang up, nobody is looking
    virtual bool next(Question& q) = 0;      // a question that waits. It keeps waiting until sending().
    virtual muse::Health health() = 0;
    virtual void sending() = 0;              // from here on it may have arrived, so it isn't sent again by itself
    virtual void phase(MusePhase p, const std::string& note = {}) = 0;     // Connecting, Waking, Online, Sending, Thinking
    virtual void heard(const std::string& said) = 0;
    virtual void answered(const std::string& text) = 0;
    // This question; the connection may still be fine. `part`: what had arrived of the answer.
    virtual void failed(const std::string& why, const std::string& part = {}) = 0;
};

struct End {
    std::string error;       // empty: hung up on purpose, or cancelled
    bool pairAgain = false;
    bool dropped = false;    // it worked, and then the connection was lost: connecting again makes sense
    int freeLowKb = 0;       // least free internal memory while connecting
};
// Connects and stays connected. `saving` is true while a new sign-in is being fetched and stored: don't cut the power then.
End serve(Host& host, const std::atomic<bool>& cancel, std::atomic<bool>& saving);
}  // namespace musechat
