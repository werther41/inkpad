#pragma once
#include <cstdint>

enum class Button : uint8_t { Up, Down, Middle, Boot, Power, Count };
enum class Press : uint8_t { Tap, Hold, Release, Repeat };  // Release only follows a Hold. Repeat: Up or Down held down

struct ButtonEvent {
    Button button;
    Press press;
};

// Turns raw levels, sampled about every 10 ms, into taps and holds.
class ButtonTracker {
public:
    // Up and Down tap at once and repeat while held; the others tap on release.
    ButtonTracker(Button b, uint32_t holdMs, bool repeats) : button_(b), holdMs_(holdMs), repeats_(repeats) {}
    // Returns true when `out` holds a new event.
    bool update(bool down, uint32_t nowMs, ButtonEvent* out);
    bool isDown() const { return stable_; }
    void setHold(uint32_t ms) { holdMs_ = ms; }

private:
    Button button_;
    uint32_t holdMs_;
    bool repeats_;
    bool raw_ = false, stable_ = false, held_ = false;
    bool armed_ = false;  // ignore a button already down at power-on until it is let go
    uint32_t rawSince_ = 0, downSince_ = 0, nextRepeat_ = 0;
    bool started_ = false;
};
