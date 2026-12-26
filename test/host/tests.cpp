// Runs on the Mac:  cmake -S test/host -B build-host -G Ninja && ninja -C build-host && build-host/tests build-host
// Also saves every screen as a .pgm picture in the folder given.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "core/app.h"
#include "core/form.h"
#include "core/text.h"

static int checks = 0;
#define CHECK(x)                                                       \
    do {                                                               \
        checks++;                                                      \
        if (!(x)) {                                                    \
            fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); \
            exit(1);                                                   \
        }                                                              \
    } while (0)

static std::vector<ButtonEvent> play(ButtonTracker& t, uint32_t& now, bool down, uint32_t ms) {
    std::vector<ButtonEvent> out;
    for (uint32_t end = now + ms; now != end; now += 10) {
        ButtonEvent e;
        if (t.update(down, now, &e)) out.push_back(e);
    }
    return out;
}

static void testButtons() {
    uint32_t now = 0xFFFFFF00 - 0xFFFFFF00 % 10;  // also covers the clock wrapping around
    ButtonTracker b(Button::Middle, 600, false);
    CHECK(play(b, now, true, 2000).empty());  // held since power-on: ignored
    CHECK(play(b, now, false, 100).empty());
    CHECK(play(b, now, true, 10).empty());  // bounce
    CHECK(play(b, now, false, 100).empty());
    CHECK(play(b, now, true, 200).empty());
    auto e = play(b, now, false, 100);
    CHECK(e.size() == 1 && e[0].press == Press::Tap);
    e = play(b, now, true, 1500);
    CHECK(e.size() == 1 && e[0].press == Press::Hold);
    e = play(b, now, false, 100);
    CHECK(e.size() == 1 && e[0].press == Press::Release);

    ButtonTracker up(Button::Up, 0, true);
    play(up, now, false, 100);
    CHECK(play(up, now, true, 100).size() == 1);    // at once, not on release
    CHECK(play(up, now, true, 1200).size() == 3);   // then repeats
    CHECK(play(up, now, false, 100).empty());
}

static void testText() {
    size_t pos = 0;
    CHECK(nextChar("é", pos) == 0xE9 && pos == 2);
    for (std::string bad : {"\xFF", "\xC3", "\xE2\x80", "\xF0\x9F\x98", "\x80\x80"})
        for (size_t p = 0; p < bad.size();) CHECK(nextChar(bad, p) == 0xFFFD);
    const Font& f = fonts::r30;
    const std::string s = "Ask the garage about the noise when braking, and Donaudampfschifffahrtsgesellschaftskapitän too";
    std::string joined;
    for (auto& l : wrapText(s, f, 300)) {
        CHECK(textWidth(l, f) <= 300);
        joined += l;
    }
    std::string a, b;
    for (char c : s) if (c != ' ') a += c;
    for (char c : joined) if (c != ' ') b += c;
    CHECK(a == b);  // nothing lost
    CHECK(wrapText("", f, 300).size() == 1);
    CHECK(wrapText("a\n\nb", f, 300).size() == 3);
    CHECK(wrapText("WWW", f, 1).size() == 3);  // narrower than any letter still ends
    CHECK(textWidth(ellipsize(s, f, 200), f) <= 200);
    CHECK(ellipsize("short", f, 200) == "short");
    CHECK(f.find(0x4E2D) == f.find('?'));  // unsupported letters show as ?
}

static void testForm() {
    std::string v;
    CHECK(formField("ssid=My+Home%21&pass=a%26b%3Dc&tz=0", "ssid", v) && v == "My Home!");
    CHECK(formField("ssid=My+Home%21&pass=a%26b%3Dc&tz=0", "pass", v) && v == "a&b=c");
    CHECK(formField("a=1&b=", "b", v) && v.empty());
    CHECK(!formField("xpass=1", "pass", v));
    CHECK(!formField("pass=%4", "pass", v));
    CHECK(!formField("pass=%zz", "pass", v));
    CHECK(!formField("pass=a%00b", "pass", v));
    CHECK(!formField("", "pass", v));
    CHECK(htmlEscape("<b>\"A&B'") == "&lt;b&gt;&quot;A&amp;B&#39;");
}

static void testSoak() {
    SoakRecord r;
    CHECK(soakVerdict(r) == SoakVerdict::NotRun);
    soakOnBoot(r, BootKind::Crash);
    CHECK(r.crashes == 0);
    soakStart(r, 1000);
    CHECK(soakVerdict(r) == SoakVerdict::Running);
    int sleeps = 0;
    for (r.rounds = 1; r.rounds <= 100; r.rounds++) sleeps += soakShouldSleep(r);
    CHECK(sleeps == 10);
    r.expectSleep = 1;
    soakOnBoot(r, BootKind::PlannedWake);
    CHECK(r.sleeps == 1 && r.crashes == 0 && !r.expectSleep);
    soakSeen(r, 1060);
    CHECK(r.elapsed == 60);
    soakSeen(r, 1060 + 8 * 3600);  // the clock was corrected by hours: must not count as testing
    CHECK(r.elapsed == 60);
    soakSeen(r, 2000);  // and backwards
    CHECK(r.elapsed == 60);
    soakSeen(r, 2090);
    CHECK(r.elapsed == 150);
    r.elapsed = kSoakTargetSeconds - 1;
    r.expectSleep = 1;
    soakEnd(r);
    CHECK(!r.running && !r.expectSleep);
    CHECK(soakVerdict(r) == SoakVerdict::Stopped);
    r.elapsed++;
    CHECK(soakVerdict(r) == SoakVerdict::Passed);
    r.wifiErrors = 3;
    CHECK(soakVerdict(r) == SoakVerdict::Passed);
    r.wifiErrors = 40;
    CHECK(soakVerdict(r) == SoakVerdict::Failed);
    r.wifiErrors = 0;
    r.running = 1;
    r.expectSleep = 1;  // crashed on the way into sleep
    soakOnBoot(r, BootKind::Crash);
    CHECK(r.crashes == 1 && r.sleeps == 1);
    r.running = 0;
    CHECK(soakVerdict(r) == SoakVerdict::Failed);

    LeakWatch steady, leaking;
    for (int i = 0; i < 45; i++) {
        steady.sample(100000 + (i * 7919) % 3000);
        leaking.sample(100000 - i * 200);
    }
    CHECK(steady.lost() <= kLeakLimit);
    CHECK(leaking.lost() > kLeakLimit);
}

static void testRefresh() {
    RefreshPolicy p;
    CHECK(p.needsFull(false));
    p.done(true);
    CHECK(!p.needsFull(true));
    for (int i = 0; i < 8; i++) p.done(false);
    CHECK(p.needsFull(true) && !p.needsFull(false));
    for (int i = 0; i < 12; i++) p.done(false);
    CHECK(p.needsFull(false));
}

static Model sample() {
    Model m;
    m.version = "0.1.0";
    m.time = "2:14 PM", m.day = "Saturday", m.date = "December 26", m.shortDate = "Saturday, Dec 26";
    m.wifi = Wifi::Connected, m.wifiName = "A very long home network name 24", m.address = "192.168.1.123";
    m.battery = 82, m.batteryMv = 4012;
    m.sdOk = m.clockOk = m.powerChipOk = true;
    m.sdTotalMb = 30436, m.sdFreeMb = 30102;
    m.portalName = "inkpad-setup", m.portalPassword = "48213907";
    return m;
}

static ButtonEvent tap(Button b) { return {b, Press::Tap}; }
static ButtonEvent hold(Button b) { return {b, Press::Hold}; }

static void testApp() {
    Model m = sample();
    App a;
    CHECK(a.onButton(tap(Button::Up), m) == Action::None && a.selected() == 0);
    a.onButton(tap(Button::Down), m);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::RefreshCheck && a.screen() == Screen::Check);
    CHECK(a.onButton(tap(Button::Power), m) == Action::None);  // only counted here
    a.onButton(hold(Button::Middle), m);
    CHECK(a.screen() == Screen::Home && a.selected() == 1);
    CHECK(a.onButton(tap(Button::Power), m) == Action::Sleep);
    a.onButton(hold(Button::Power), m);
    CHECK(a.screen() == Screen::PowerMenu && a.selected() == 0);  // Cancel is the default
    CHECK(a.onButton(tap(Button::Middle), m) == Action::None && a.screen() == Screen::Home && a.selected() == 1);
    a.onButton(hold(Button::Power), m);
    a.onButton(tap(Button::Down), m);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::PowerOff);

    App s;
    s.show(Screen::Soak);
    m.sdOk = false;
    CHECK(s.onButton(tap(Button::Middle), m) == Action::None);
    m.sdOk = true;
    CHECK(s.onButton(tap(Button::Middle), m) == Action::StartSoak);
    soakStart(m.soak, 0);
    CHECK(s.idleLimitMs(m) == 0);
    CHECK(s.onButton(tap(Button::Power), m) == Action::None);
    CHECK(s.onButton(tap(Button::Middle), m) == Action::None);
    CHECK(s.onButton(hold(Button::Middle), m) == Action::StopSoak);

    App r;
    r.restore(200, 9);
    CHECK(r.screen() == Screen::Home && r.selected() == 0);
    r.restore(static_cast<uint8_t>(Screen::PoweredOff), 0);
    CHECK(r.screen() == Screen::Home);
    r.restore(static_cast<uint8_t>(Screen::Setup), 3);
    CHECK(r.screen() == Screen::Setup);
}

static void save(const std::string& dir, const char* name, const App& a, const Model& m) {
    static uint8_t buf[kFrameBytes];
    Canvas c(buf);
    a.render(c, m);
    FILE* f = fopen((dir + "/" + name + ".pgm").c_str(), "wb");
    CHECK(f);
    fprintf(f, "P5 %d %d 255\n", kWidth, kHeight);
    for (int y = 0; y < kHeight; y++)
        for (int x = 0; x < kWidth; x++) fputc(c.get(x, y) ? 0 : 255, f);
    fclose(f);
}

static void pictures(const std::string& dir) {
    Model m = sample();
    App a;
    save(dir, "1-home", a, m);
    a.show(Screen::Soak);
    save(dir, "2-test-start", a, m);
    soakStart(m.soak, 0);
    m.usb = true;
    m.soak.elapsed = 45000, m.soak.rounds = 742, m.soak.sleeps = 70, m.soak.minFreeInternal = 151000;
    m.soak.lowestStack = 3120, m.soak.worstLeak = 212;
    save(dir, "3-test-running", a, m);
    a.onButton(hold(Button::Power), m);
    save(dir, "9-power-menu", a, m);
    m.soak = SoakRecord{};
    m.usb = false;
    App k;
    k.show(Screen::Check);
    for (int i = 0; i < 12; i++) k.onButton(tap(Button::Up), m);
    save(dir, "4-check", k, m);
    App t;
    t.show(Screen::TextSizes);
    save(dir, "5-text-sizes", t, m);
    App s;
    s.show(Screen::Setup);
    save(dir, "6-setup", s, m);
    m.portal = Portal::Open;
    save(dir, "7-setup-open", s, m);
    m.portal = Portal::Off;
    m.wifi = Wifi::Failed;
    save(dir, "8-setup-failed", s, m);
    for (auto [scr, n] : {std::pair{Screen::Standby, "10-standby"}, {Screen::PoweredOff, "11-powered-off"}, {Screen::BatteryEmpty, "12-battery-empty"}}) {
        App z;
        z.show(scr);
        save(dir, n, z, m);
    }
    App none;  // nothing known yet must still draw
    save(dir, "13-home-unknown", none, Model{});
}

int main(int argc, char** argv) {
    testButtons();
    testText();
    testForm();
    testSoak();
    testRefresh();
    testApp();
    if (argc > 1) pictures(argv[1]);
    printf("All %d checks passed\n", checks);
}
