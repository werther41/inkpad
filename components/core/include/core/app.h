#pragma once
#include <string>
#include "core/buttons.h"
#include "core/canvas.h"
#include "core/soak.h"

enum class Wifi { NotSetUp, Off, Connecting, Connected, Failed };
enum class Portal { Off, Open, Failed };
enum class MusePhase { NoToken, NotPaired, Ready, Pairing, Confirm, Saving, Testing, Stopping, Answered };

struct MuseState {
    MusePhase phase = MusePhase::NoToken;
    std::string note;   // what it is doing, or what went wrong
    std::string reply;
    int seconds = 0;                       // how long the answer took
    int freeBeforeKb = 0, freeLowKb = 0;   // internal memory
    bool busy() const { return phase >= MusePhase::Pairing && phase <= MusePhase::Stopping; }
};

// Everything the screens show that comes from the outside.
struct Model {
    std::string version;
    std::string time, day, date;  // "2:14 PM", "Saturday", "December 26"; time empty if unknown
    std::string shortDate;        // "Saturday, Dec 26"
    Wifi wifi = Wifi::Off;
    std::string wifiName, address;
    int battery = -1;  // percent, -1 = unknown
    int batteryMv = 0;
    bool charging = false, usb = false;
    bool sdOk = false, clockOk = false, powerChipOk = false;
    int sdTotalMb = 0, sdFreeMb = 0;
    int crashReports = 0;
    Portal portal = Portal::Off;
    std::string portalName, portalPassword;
    SoakRecord soak;
    MuseState muse;
};

enum class Screen : uint8_t { Home, Soak, Check, TextSizes, Muse, Setup, PowerMenu, Standby, PoweredOff, BatteryEmpty };
enum class Action { None, Sleep, PowerOff, StartPortal, StopPortal, StartSoak, StopSoak, RefreshCheck, MusePair, MuseConfirm, MuseTest, MuseCancel };

class App {
public:
    Action onButton(const ButtonEvent& e, const Model& m);
    void render(Canvas& c, const Model& m) const;
    Screen screen() const { return screen_; }
    int selected() const { return sel_; }
    void show(Screen s);
    void restore(uint8_t screen, uint8_t selected);  // after waking; ignores nonsense
    uint32_t idleLimitMs(const Model& m) const;      // 0 = stay awake

private:
    Screen screen_ = Screen::Home, before_ = Screen::Home;
    int sel_ = 0, homeSel_ = 0, beforeSel_ = 0;
    int size_ = 1;
    bool bootHeld_ = false;
    int presses_[static_cast<int>(Button::Count)] = {};
    Action select(const Model& m);
    Action back(const Model& m);
};

// Decides between a quick update and a full, flashing one that clears ghosting.
class RefreshPolicy {
public:
    bool needsFull(bool screenChanged) const { return first_ || quick_ >= kHard || (screenChanged && quick_ >= kSoft); }
    void done(bool full) {
        first_ = false;
        quick_ = full ? 0 : quick_ + 1;
    }
    void reset() { first_ = true; }
    int quick() const { return quick_; }

private:
    static constexpr int kSoft = 8, kHard = 20;
    bool first_ = true;
    int quick_ = 0;
};
