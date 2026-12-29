// Runs on the Mac:  cmake -S test/host -B build-host -G Ninja && ninja -C build-host && build-host/tests build-host
// Also saves every screen as a .pgm picture in the folder given.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "core/app.h"
#include "core/form.h"
#include "core/reader.h"
#include "core/text.h"
#include "muse/protocol.h"

#include "check.h"
int checks = 0;
void testNotes();
void testSyncRandom();
void testButtonsRandom(int seed);
void testVoice();
void testVoiceRandom();
void testBooks();
std::string sampleEpub();
std::unique_ptr<books::Source> memorySource(const std::string& s);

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
    {
        const auto more = play(up, now, true, 1200);  // then repeats
        CHECK(more.size() == 3 && more[0].press == Press::Repeat);
    }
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
    p.done(true);
    for (int i = 0; i < 34; i++) p.ticked();  // a minute and a half of recording
    CHECK(!p.needsFull(true));
    CHECK(shownSeconds(0) == 0 && shownSeconds(1) == 1 && shownSeconds(9) == 9 && shownSeconds(14) == 10 && shownSeconds(15) == 15 && shownSeconds(299) == 295);
}

static bool feed(muse::Turn& t, const std::string& s, uint32_t now, size_t step = 7) {
    for (size_t i = 0; i < s.size(); i += step) {
        const std::string part = s.substr(i, step);
        if (!t.feed(reinterpret_cast<const uint8_t*>(part.data()), part.size(), now)) return false;
    }
    return true;
}

static std::string event(const char* name, const std::string& payload) {
    return std::string("{\"type\":\"event\",\"event\":\"") + name + "\",\"payload\":{" + payload + "}}\n";
}

static void testMuse() {
    using namespace muse;
    Vm vm;
    CHECK(parseVmList("nonsense", vm) == VmList::Bad && parseVmList("[]", vm) == VmList::Bad);
    CHECK(parseVmList(R"({"vm_list":[]})", vm) == VmList::Empty);
    CHECK(parseVmList(R"({"vm_list":[{"vm_id":"a","vm_auth_token":""},{"vm_id":"b","vm_auth_token":"t\r\nX: y"}]})", vm) == VmList::Empty);
    CHECK(parseVmList(R"({"vm_list":[{"vm_id":"a","vm_auth_token":"ta"},{"vm_id":"b","vm_auth_token":"tb","default":true}]})", vm) == VmList::Ok);
    CHECK(vm.id == "b" && vm.token == "tb");
    CHECK(parseVmList(R"({"vm_list":[7,{"vm_url":"wss://abc-1.example.com/","vm_auth_token":"t"}]})", vm) == VmList::Ok && vm.id == "abc-1");

    Tokens t{"gadget-1a2b3c", "old", "older"}, u;
    CHECK(!parseTokens(R"({"access_token":"new"})", t) && t.access == "old");  // half a pair must not replace a good one
    CHECK(parseTokens(R"({"payload":{"access_token":"new","refresh_token":"hatch_refresh:r2"}})", t));
    CHECK(refreshHeader(t.refresh) == "Bearer hatch_refresh:r2" && refreshHeader("r3") == "Bearer hatch_refresh:r3");
    CHECK(unpackTokens(packTokens(t), u) && u.node == t.node && u.access == "new" && u.refresh == t.refresh);
    CHECK(!unpackTokens("", u) && !unpackTokens("a\nb", u) && !unpackTokens("a\n\nc", u));
    CHECK(validGadgetToken("mgst_abcDEF123") && !validGadgetToken("mgst_") && !validGadgetToken("mgst_a b") && !validGadgetToken("abc"));
    CHECK(refreshBody("n", "") == R"({"device_id":"n"})");
    CHECK(wakeBody("vm\"1") == R"({"vm_id":"vm\"1"})");
    CHECK(chatBody("n", "say \"hi\"") == R"({"node_id":"n","message":"say \"hi\"","output_modality":"text"})");

    Vm said;
    CHECK(parseVmList(R"({"vm_list":[{"vm_id":"v","vm_auth_token":"secret","vm_name":"Home","vm_state":"SUSPENDED","owner_id":"abc","status_token":"hidden","ready":false,"status_url":"https://x"}]})", said) == VmList::Ok);
    CHECK(said.asleep && !vm.asleep);
    CHECK(said.about == "vm_id, vm_auth_token, vm_name, vm_state=SUSPENDED, owner_id, status_token, ready=no, status_url");
    const std::string health = invokeAnswer("i", "device.health", {}), guide = invokeAnswer("i", "device.guide", {});
    CHECK(health == R"({"method":"link.result","id":"i","ok":true,"payload":{"battery_percent":null,"battery_mv":null,"charging":false,"usb_power":false}})");
    CHECK(guide.find("\"ok\":true") != std::string::npos && guide.size() < 2048 && invokeAnswer("i", "display.draw", {}).find("\"ok\":false") != std::string::npos);

    // Control stream, one byte at a time.
    Control c("req-1");
    std::vector<Control::Item> items;
    const std::string wire = withLength("") + withLength(R"({"id":"other","ok":true})") + withLength("broken{") +
                             withLength(R"({"type":"res","id":"req-1","ok":true})") +
                             withLength(R"({"method":"link.invoke","id":"i1","command":"x"})") + withLength(R"({"event":"link.unpaired"})");
    for (char b : wire) CHECK(c.feed(reinterpret_cast<const uint8_t*>(&b), 1, items));
    CHECK(items.size() == 3 && items[0].event == Control::Event::Registered && items[1].event == Control::Event::Invoke &&
          items[1].id == "i1" && items[1].what == "x" && items[2].event == Control::Event::Unpaired);
    items.clear();
    const std::string no = withLength(R"({"id":"req-1","error":{"message":"no"}})");
    CHECK(c.feed(reinterpret_cast<const uint8_t*>(no.data()), no.size(), items) && items[0].event == Control::Event::Rejected);
    const uint8_t huge[] = {255, 255, 255, 127};
    CHECK(!c.feed(huge, 4, items));

    // An answer that starts before the acknowledgement, with someone else's mixed in.
    Turn a;
    CHECK(feed(a, event("agent.status", R"("activity_code":"x")"), 1) && !a.busy());  // nothing was asked yet
    CHECK(feed(a, "{\"type\":", 1, 4096));
    a.begin();
    CHECK(feed(a, "\"half a line\"}\n", 2));
    CHECK(feed(a, event("delta.message_start", R"("message_id":"r1","reply_to_message_id":"m1","session_id":"s")"), 100));
    CHECK(feed(a, event("delta.text_append", R"("message_id":"r1","text":"Hel")"), 100));
    CHECK(feed(a, event("delta.text_append", R"("message_id":"x1","reply_to_message_id":"other","text":"not for us")"), 100));
    CHECK(a.text().empty());
    CHECK(a.acknowledge(R"({"message_id":"m1","session_id":"s"})", 200));
    CHECK(a.text() == "Hel" && !a.complete(9000));
    CHECK(feed(a, event("delta.text_append", R"("message_id":"x1","text":"still not for us")"), 210));
    CHECK(feed(a, event("message.assistant", R"("message_id":"y","session_id":"elsewhere","content":"no")"), 210));
    CHECK(feed(a, event("message.user", R"("message_id":"m1","content":"question\n[file:audio/wav a.wav]")"), 210) && a.heard() == "question");
    CHECK(feed(a, event("message.user", R"("message_id":"m7","content":"from the phone")"), 210) && a.heard() == "question");
    CHECK(feed(a, event("agent.status", R"("activity_code":"thinking","reply_to_message_id":"m1")"), 215));
    CHECK(feed(a, event("delta.text_append", R"("message_id":"r1","text":"lo\u0007\u001b[2J")"), 220));
    CHECK(a.text() == "Hello[2J");
    CHECK(feed(a, event("delta.message_done", R"("message_id":"r1","display_text":"Hello there.")"), 230));
    CHECK(a.text() == "Hello there." && !a.complete(9000));  // Muse says it is still working
    CHECK(feed(a, event("agent.status", R"("activity_code":"idle")"), 300));
    CHECK(!a.complete(400) && a.complete(3300));
    CHECK(feed(a, event("task.status", R"("status":"completed","reply_to_message_id":"m1")"), 400) && a.complete(400));

    Turn b;
    b.begin();
    CHECK(!b.acknowledge("{}", 0) && !b.acknowledge("oops", 0));
    CHECK(b.acknowledge(R"({"result":{"message_id":"m"}})", 0));
    CHECK(!b.complete(60000));  // silence is not an answer
    CHECK(feed(b, "garbage\n{\"type\":\"event\"}\n[]\n", 0));
    CHECK(feed(b, event("message.assistant", R"("id":"q","transcript":{"messages":[{"role":"user","content":[{"type":"text","text":"no"}]},{"role":"assistant","content":[{"type":"text","text":"Yes"}]}]})"), 5));
    CHECK(b.text() == "Yes");
    Turn e;
    e.begin();
    e.acknowledge(R"({"message_id":"m"})", 0);
    feed(e, event("task.status", R"("status":"failed")"), 10);
    CHECK(!e.complete(9000) && !e.unanswered(100) && e.unanswered(9000));
    Turn f;
    f.begin();
    CHECK(feed(f, std::string(600 * 1024, 'x') + "\n", 0, 4096));  // far too long: skipped
    CHECK(f.acknowledge(R"({"message_id":"m"})", 0) && feed(f, event("message.assistant", R"("message_id":"q","content":"Fine")"), 5) && f.text() == "Fine");
    f.end();
    CHECK(feed(f, event("message.assistant", R"("message_id":"r","content":"Later")"), 5) && f.text() == "Fine");
    Turn g;
    g.begin();
    bool ok = true;
    for (int i = 0; i < 1100 && ok; i++) ok = feed(g, event("agent.status", R"("activity_code":"idle")"), 0, 4096);
    CHECK(!ok);

    std::string before, after;
    voiceBody("gadget-1", before, after);
    CHECK(before == R"({"node_id":"gadget-1","message":"","output_modality":"text","items":[{"type":"file","mime_type":"audio/wav","filename":"voice_note.wav","data_base64":")" && after == "\"}]}");

    // The kept conversation.
    Chat chat, again;
    for (int i = 0; i < 25; i++) {
        auto& e = chat.add();
        e.you = "q" + std::to_string(i);
        if (i == 23) e.spoken = false, e.recording = 1798323240;
    }
    CHECK(chat.list.size() == Chat::kMax && chat.list[0].id == 6 && chat.find(25) && !chat.find(5));
    chat.find(25)->muse = "Line\n\"two\" é", chat.find(25)->error = "why";
    CHECK(Chat::unpack(chat.pack(), again) && again.list.size() == Chat::kMax && again.find(25)->muse == "Line\n\"two\" é" && again.find(25)->error == "why" && again.find(24)->you == "q23" && !again.find(24)->spoken && again.find(24)->recording == 1798323240 && !again.find(25)->recording);
    CHECK(!Chat::unpack("oops", again) && !Chat::unpack("{}", again) && Chat::unpack(R"({"chat":[{"id":3},{"id":2},{"id":"x"},7]})", again) && again.list.size() == 1);

    // WebSocket framing.
    const uint8_t mask[4] = {1, 2, 3, 4};
    CHECK(wsHeader(2, 5, mask).size() == 6 && wsHeader(2, 126, mask).size() == 8 && wsHeader(2, 70000, mask).size() == 14);
    CHECK(static_cast<uint8_t>(wsHeader(2, 300, mask)[2]) == 1 && static_cast<uint8_t>(wsHeader(2, 300, mask)[3]) == 44);
    WsFrame w;
    std::vector<uint8_t> d = {0x82, 126, 1, 44};
    CHECK(wsParse(d.data(), 1, 1000, w) == WsParse::NeedMore && wsParse(d.data(), 3, 1000, w) == WsParse::NeedMore);
    CHECK(wsParse(d.data(), 4, 1000, w) == WsParse::NeedMore);
    d.resize(304);
    CHECK(wsParse(d.data(), 304, 1000, w) == WsParse::Ok && w.header == 4 && w.size == 300 && w.final && w.opcode == 2);
    CHECK(wsParse(d.data(), 304, 299, w) == WsParse::Bad);
    const uint8_t huge2[] = {0x82, 127, 255, 255, 255, 255, 255, 255, 255, 255}, masked[] = {0x82, 0x81, 0};
    CHECK(wsParse(huge2, 10, 65536, w) == WsParse::Bad && wsParse(masked, 3, 65536, w) == WsParse::Bad);
    CHECK(httpStatus("HTTP/1.1 101 Switching") == 101 && httpStatus("HTTP/1.1 4x1 ") == 0 && httpStatus("") == 0);
    CHECK(urlEscape("a-1 &b=?") == "a-1%20%26b%3D%3F");
}

static const char* const kTodos =
    "# Home\n- [ ] Reply to the landlord\n- [ ] Book dentist for January\n- [x] Buy milk\n- [ ] Ask the garage about the noise when braking\n"
    "# Work\n- [ ] Send Q1 plan to the team\n- [ ] Review lab order\n- [ ] Return library books\n";

static Model sample() {
    Model m;
    m.version = "0.1.0";
    m.time = "2:14 PM", m.day = "Saturday", m.date = "December 26", m.shortDate = "Sat, Dec 26", m.climate = {true, 21.3f, 40.4f};
    m.wifi = Wifi::Connected, m.wifiName = "A very long home network name 24", m.address = "192.168.1.123";
    m.battery = 82, m.batteryMv = 4012;
    m.sdOk = m.clockOk = m.powerChipOk = true;
    m.sdTotalMb = 30436, m.sdFreeMb = 30102;
    m.portalName = "inkpad-setup", m.portalPassword = "48213907";
    m.now = 1798323240;  // Saturday, December 26, 2026, 2:14 PM Pacific
    m.sync.state = Sync::Done, m.sync.last = "2:10 PM";
    m.todos = std::make_shared<std::vector<notes::Todo>>(notes::parseTodos(kTodos));
    auto l = std::make_shared<notes::Library>();
    const struct { const char *path, *excerpt; int hours; } all[] = {
        {"Projects/Kitchen shelf plan.md", "Two oak shelves above the counter", 0}, {"Inbox/Voice note: garden ideas for spring.md", "Put the tomatoes along the south fence", 3},
        {"Travel/Trip packing list.md", "Passport, chargers", 26}, {"Recipes/Sourdough schedule.md", "Feed it the evening before", 70},
        {"Projects/Bike repair log.md", "Replaced the rear brake pads", 95}, {"Projects/Photo backup.md", "Copy the old laptop first", 170},
        {"Projects/Garden beds.md", "Three raised beds by the fence", 290}, {"Projects/Desk lamp fix.md", "The switch is loose, not the bulb", 400},
        {"Projects/Reading list.md", "Walden, then something shorter", 580}, {"Projects/Paint colors.md", "Hallway: warm white", 680},
        {"Projects/Old/Attic.md", "Boxes to sort", 9000}, {"Projects/Shed.md", "New roof felt", 9500}, {"Loose note.md", "", 9900}};
    for (const auto& n : all) l->notes.push_back({static_cast<int64_t>(l->notes.size() + 1), n.path, (m.now - n.hours * 3600LL - 540) * 1000, 1, 1, n.excerpt});
    m.library = l;
    m.gemini = true;
    auto rs = std::make_shared<voice::Recordings>();
    const auto add = [&](int minutes, int seconds, voice::Kind k, voice::Stage st) -> voice::Recording& {
        voice::Recording r;
        r.id = r.when = m.now - minutes * 60, r.seconds = seconds, r.kind = k, r.stage = st;
        rs->list.push_back(r);
        return rs->list.back();
    };
    add(2, 24, voice::Kind::Note, voice::Stage::Waiting);
    auto& garden = add(174, 68, voice::Kind::Note, voice::Stage::Saved);
    garden.title = "Garden ideas", garden.path = "Inbox/Voice note: garden ideas for spring.md";
    garden.text = "Put the tomatoes along the south fence this year, since they get the most sun there. Move the herbs closer to the kitchen door.\n\nAsk Priya which compost worked for the raised beds.";
    add(1500, 7, voice::Kind::Todo, voice::Stage::Saved).items = {"Buy milk", "Call Sam"};
    auto& bad = add(3000, 52, voice::Kind::Note, voice::Stage::Waiting);
    bad.failed = true, bad.error = "No speech was heard in this recording.";
    m.recordings = rs;
    return m;
}

static ButtonEvent tap(Button b) { return {b, Press::Tap}; }
static ButtonEvent hold(Button b) { return {b, Press::Hold}; }
static void toEnd(App& a, const Model& m) {  // holding Down stops at the last one
    for (int i = 0; i < 20; i++) a.onButton({Button::Down, Press::Repeat}, m);
}

// Hold PWR on any screen.
static void testQuickActions() {
    const auto pick = [](App& a, const Model& m, int row) {
        CHECK(a.onButton(hold(Button::Power), m) == Action::None && a.screen() == Screen::PowerMenu && a.selected() == 0);
        for (int i = 0; i < row; i++) a.onButton(tap(Button::Down), m);
        return a.onButton(tap(Button::Middle), m);
    };
    Model m = sample();
    m.muse.phase = MusePhase::Online;
    // From every screen that can be returned to.
    for (int s = 0; s <= static_cast<int>(Screen::TextSizes); s++) {
        const Screen from = static_cast<Screen>(s);
        const Action left = from == Screen::TextSizes ? Action::SaveTextSize : Action::None;
        App a;
        a.show(from);
        const int sel = a.selected();
        const App a0 = a;
        App b = a, c = a, d = a, e = a;
        CHECK(pick(a, m, 0) == left && a.screen() == Screen::Home);
        CHECK(pick(b, m, 1) == Action::SyncNow && b.screen() == from && b.selected() == sel);
        CHECK(pick(c, m, 2) == left && c.screen() == Screen::Muse && c.withMuse());
        c.onButton(hold(Button::Middle), m);
        CHECK(c.screen() == Screen::Home && c.selected() == 2);  // on Muse
        CHECK(pick(d, m, 3) == Action::None && d.screen() == Screen::PowerMenu);
        App off = d;
        CHECK(off.onButton(tap(Button::Middle), m) == Action::PowerOff);
        d.onButton(tap(Button::Down), m);  // round to Home, which forgets the first press
        CHECK(d.selected() == 0);
        d.onButton(tap(Button::Up), m);
        CHECK(d.selected() == 3 && d.onButton(tap(Button::Middle), m) == Action::None);
        CHECK(d.onButton(hold(Button::Middle), m) == Action::None && d.screen() == from && d.selected() == sel);
        CHECK(pick(d, m, 3) == Action::None);  // asks again
        e.onButton(hold(Button::Power), m);
        CHECK(e.place().screen == a0.place().screen && e.onButton(tap(Button::Power), m) == Action::Sleep);
    }
    // Leaving by the side door still finishes what was going on.
    App r;
    r.onButton(hold(Button::Boot), m);
    m.rec.phase = RecorderState::Done, m.rec.id = 5;
    r.tick(m);
    App r2 = r;
    CHECK(r.screen() == Screen::Recorded && pick(r, m, 0) == Action::KeepRecording && r.kind() == voice::Kind::Note && r.recordingId() == 5 && r.screen() == Screen::Home);
    CHECK(pick(r2, m, 1) == Action::SyncNow && r2.screen() == Screen::Recorded);
    m.rec = {};
    App p;
    p.show(Screen::Recordings);
    p.onButton(tap(Button::Middle), m);
    m.playing = p.recordingId();
    CHECK(pick(p, m, 0) == Action::StopPlaying && p.screen() == Screen::Home);
    m.playing = 0;
    App s;
    s.show(Screen::Setup);
    m.portal = Portal::Open;
    CHECK(pick(s, m, 1) == Action::None && s.screen() == Screen::PowerMenu);  // the setup page has the radio
    s.onButton(hold(Button::Middle), m);
    CHECK(pick(s, m, 0) == Action::StopPortal && s.screen() == Screen::Home);
    m.portal = Portal::Off;
    m.muse.phase = MusePhase::Pairing;
    App u;
    u.show(Screen::Muse);
    App u2 = u;
    CHECK(pick(u, m, 0) == Action::MuseCancel && u.screen() == Screen::Home);
    CHECK(pick(u2, m, 2) == Action::None && u2.screen() == Screen::Muse);
    // What can't be done now does nothing.
    m = sample();
    m.wifiOn = false;
    App w;
    CHECK(pick(w, m, 1) == Action::None && w.screen() == Screen::PowerMenu);
    m = sample();
    soakStart(m.soak, 0);
    for (int row = 0; row < 3; row++) {
        App k;
        k.show(Screen::Soak);
        CHECK(pick(k, m, row) == Action::None && k.screen() == Screen::PowerMenu);
    }
}

static void testApp() {
    Model m = sample();
    App a;
    CHECK(a.onButton(tap(Button::Up), m) == Action::None && a.selected() == 5);  // round to the last one
    a.onButton(tap(Button::Down), m);
    CHECK(a.selected() == 0);
    a.onButton({Button::Up, Press::Repeat}, m);
    CHECK(a.selected() == 0);
    toEnd(a, m);
    CHECK(a.selected() == 5 && a.onButton(tap(Button::Middle), m) == Action::None && a.screen() == Screen::Setup);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::SyncNow);
    toEnd(a, m);
    a.onButton(tap(Button::Middle), m);
    CHECK(a.screen() == Screen::Tools);
    toEnd(a, m);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::RefreshCheck && a.screen() == Screen::Check);
    CHECK(a.onButton(tap(Button::Power), m) == Action::None);  // only counted here
    a.onButton(hold(Button::Middle), m);
    CHECK(a.screen() == Screen::Tools && a.selected() == 2);
    CHECK(a.onButton(tap(Button::Power), m) == Action::Sleep);
    a.onButton(hold(Button::Power), m);
    CHECK(a.screen() == Screen::PowerMenu && a.selected() == 0);
    CHECK(a.onButton(hold(Button::Middle), m) == Action::None && a.screen() == Screen::Tools && a.selected() == 2);

    App t;  // text size: saved when leaving
    t.show(Screen::Setup);
    t.onButton(tap(Button::Down), m);
    CHECK(t.onButton(tap(Button::Middle), m) == Action::SwitchWifi);
    m.wifiOn = false, m.wifi = Wifi::Off;
    CHECK(t.onButton(tap(Button::Middle), m) == Action::SwitchWifi && t.screen() == Screen::Setup);
    t.onButton(tap(Button::Up), m);
    CHECK(t.onButton(tap(Button::Middle), m) == Action::None);  // no Wi-Fi to sync with
    t.onButton(tap(Button::Down), m);
    m.wifiOn = true, m.wifi = Wifi::NotSetUp;
    CHECK(t.onButton(tap(Button::Middle), m) == Action::None);
    m.wifi = Wifi::Connected;
    t.onButton(tap(Button::Down), m);
    CHECK(t.onButton(tap(Button::Middle), m) == Action::StartPortal);
    t.onButton(tap(Button::Down), m);
    t.onButton(tap(Button::Middle), m);
    t.onButton(tap(Button::Down), m);
    CHECK(t.onButton(hold(Button::Middle), m) == Action::SaveTextSize && t.textSize() == 2);

    // Hold BOOT, talk, let go, choose.
    App v;
    v.show(Screen::Todos);
    v.onButton(tap(Button::Down), m);
    CHECK(v.onButton(hold(Button::Boot), m) == Action::StartRecording && v.screen() == Screen::Recording);
    m.rec.phase = RecorderState::Running;
    CHECK(v.tick(m) == Action::None && !v.idleLimitMs(m) && v.onButton(tap(Button::Power), m) == Action::None && v.screen() == Screen::Recording);
    m.rec.phase = RecorderState::Done, m.rec.id = 77;
    CHECK(v.tick(m) == Action::None && v.screen() == Screen::Recorded && v.place().screen == static_cast<uint8_t>(Screen::Todos));
    App w = v;
    w.onButton(tap(Button::Down), m);
    CHECK(w.onButton(tap(Button::Middle), m) == Action::KeepRecording && w.kind() == voice::Kind::Todo && w.recordingId() == 77 && w.screen() == Screen::Todos && w.selected() == 1);
    m.up += 29999;
    CHECK(v.tick(m) == Action::None);
    m.up += 1;
    CHECK(v.tick(m) == Action::KeepRecording && v.kind() == voice::Kind::Note && v.screen() == Screen::Todos);
    v.onButton(hold(Button::Boot), m);
    m.rec.phase = RecorderState::Failed;
    CHECK(v.tick(m) == Action::None && v.screen() == Screen::Recording && v.onButton(tap(Button::Middle), m) == Action::None && v.screen() == Screen::Todos);
    v.show(Screen::Muse);
    CHECK(v.onButton(hold(Button::Boot), m) == Action::None && v.screen() == Screen::Muse);  // not paired
    m = sample();
    // Deleting audio that isn't transcribed takes two presses.
    v.show(Screen::Recordings);
    v.onButton(tap(Button::Middle), m);
    toEnd(v, m);
    CHECK(v.onButton(tap(Button::Middle), m) == Action::None && v.onButton(tap(Button::Middle), m) == Action::DeleteRecording && v.screen() == Screen::Recordings);
    m = sample();

    // A todo keeps its place on the screen after ticking, until the list is left.
    App d;
    d.show(Screen::Todos);
    d.onButton(tap(Button::Down), m);
    CHECK(d.onButton(tap(Button::Middle), m) == Action::TickTodo && d.todoLine() == "- [ ] Book dentist for January");
    notes::TodoFile f;
    f.base = kTodos;
    CHECK(f.toggle(d.todoLine()));
    m.todos = std::make_shared<std::vector<notes::Todo>>(notes::parseTodos("- [ ] New at the top\n" + f.shown()));
    CHECK(d.onButton(tap(Button::Middle), m) == Action::TickTodo && d.todoLine() == "- [x] Book dentist for January");
    d.show(Screen::Home);
    d.show(Screen::Todos);
    d.onButton(tap(Button::Down), m);
    d.onButton(tap(Button::Down), m);
    CHECK(d.onButton(tap(Button::Middle), m) == Action::TickTodo && d.todoLine() == "- [ ] Ask the garage about the noise when braking");
    m = sample();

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
    Place p;
    p.screen = 200, p.home = 9;
    r.restore(p);
    CHECK(r.screen() == Screen::Home && r.selected() == 0);
    p.screen = static_cast<uint8_t>(Screen::PoweredOff), p.from = static_cast<uint8_t>(Screen::Notes);
    r.restore(p);
    CHECK(r.screen() == Screen::Home);
    p.screen = static_cast<uint8_t>(Screen::Note), p.note = 3, p.page = 4;
    r.restore(p);
    CHECK(r.screen() == Screen::Note && r.noteId() == 3 && r.idleLimitMs(sample()) == 15 * 60 * 1000);
    Model syncing = sample();
    syncing.sync.state = Sync::Running;
    CHECK(App().idleLimitMs(syncing) == 45 * 60 * 1000 && App().idleLimitMs(sample()) == 5 * 60 * 1000);
}

// Record anywhere, then choose Send to Muse.
static void testSendToMuse() {
    Model m = sample();
    m.recordings = std::make_shared<voice::Recordings>();
    m.muse.phase = MusePhase::Online;
    const auto recorded = [&](int seconds) {
        App a;
        a.show(Screen::Books);
        m.rec = {};
        CHECK(a.onButton(hold(Button::Boot), m) == Action::StartRecording);
        m.rec.phase = RecorderState::Done, m.rec.id = 9, m.rec.seconds = seconds;
        a.tick(m);
        m.rec = {RecorderState::Off, seconds, 0, ""};
        for (int i = 0; i < 2; i++) a.onButton(tap(Button::Down), m);
        return a;
    };
    const auto sends = [&](int seconds) {
        App a = recorded(seconds);
        const Action act = a.onButton(tap(Button::Middle), m);
        if (act == Action::None) {
            CHECK(a.screen() == Screen::Recorded);
            return false;
        }
        CHECK(act == Action::KeepRecording && a.kind() == voice::Kind::Muse && a.recordingId() == 9 && a.screen() == Screen::Muse && a.withMuse());
        a.onButton(hold(Button::Middle), m);
        CHECK(a.screen() == Screen::Home && a.selected() == 2);
        return true;
    };
    m.gemini = true;
    CHECK(sends(5) && sends(19) && sends(20) && sends(300));
    m.gemini = false;
    CHECK(sends(19) && !sends(20));
    m.gemini = true, m.wifiOn = false;
    CHECK(!sends(5));
    m.wifiOn = true, m.muse.waiting = true;
    CHECK(!sends(5));
    m.muse.waiting = false;
    for (MusePhase p : {MusePhase::NoToken, MusePhase::NotPaired}) {
        m.muse.phase = p;
        CHECK(!sends(5));
    }
    m.muse.phase = MusePhase::Online;
    // One on its way keeps the next one, and BOOT on the Muse screen, waiting. A failed one doesn't.
    auto rs = std::make_shared<voice::Recordings>();
    voice::Recording r;
    r.id = 4, r.seconds = 50, r.kind = voice::Kind::Muse;
    rs->list = {r};
    m.recordings = rs;
    CHECK(!sends(5));
    App a;
    a.show(Screen::Muse);
    CHECK(a.onButton(hold(Button::Boot), m) == Action::None);
    rs->list[0].failed = true;
    CHECK(sends(5) && a.onButton(hold(Button::Boot), m) == Action::StartTalking);
    App d = recorded(5);
    d.onButton(tap(Button::Down), m);
    CHECK(d.onButton(tap(Button::Middle), m) == Action::DeleteRecording && d.screen() == Screen::Books);
}

static void testClimate() {
    // The checksum example of the sensor's maker: BE EF gives 92.
    const uint8_t good[] = {0xBE, 0xEF, 0x92, 0xBE, 0xEF, 0x92}, bad[] = {0xBE, 0xEF, 0x92, 0xBE, 0xEE, 0x92};
    const Climate c = readShtc3(good);
    CHECK(c.ok && c.celsius > 85.51f && c.celsius < 85.53f && c.humidity > 74.5f && c.humidity < 74.6f);
    CHECK(!readShtc3(bad).ok);
    // What the sensor felt after standby in a room of 23 degrees: seconds awake, degrees.
    const float felt[][2] = {{0, 23.10f}, {27, 23.52f}, {88, 23.89f}, {147, 23.97f}, {207, 24.22f}, {267, 24.56f}, {328, 24.95f}, {387, 25.14f}, {447, 25.45f}, {508, 25.72f},
                             {567, 25.94f}, {628, 26.16f}, {687, 26.30f}, {747, 26.48f}, {808, 26.38f}, {867, 26.17f}, {934, 26.49f}, {987, 26.88f}, {1048, 26.98f}};
    Warmth w;
    float before = 0;
    for (const auto& f : felt) {
        w.pass(f[0] - before, true), before = f[0];
        CHECK(std::abs(f[1] - w.degrees - 23) < 0.6f);
    }
    w.pass(-5, false);
    const float warm = w.degrees;
    CHECK(warm > 3 && warm < 4);
    w.pass(420, false);
    CHECK(w.degrees < 0.7f && w.degrees > 0);
    w.pass(1e9f, false);
    CHECK(w.degrees < 0.01f);
    w.pass(1e9f, true);
    CHECK(w.degrees > 4.49f && w.degrees <= 4.5f);
}

static void testMuseScreen() {
    Model m = sample();
    App a;
    a.show(Screen::Muse);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::None);  // no token yet
    m.muse.phase = MusePhase::NotPaired;
    CHECK(a.onButton(tap(Button::Middle), m) == Action::MusePair);
    m.muse.phase = MusePhase::Pairing;
    CHECK(a.onButton(tap(Button::Middle), m) == Action::None);
    CHECK(a.onButton(tap(Button::Boot), m) == Action::None);
    CHECK(a.idleLimitMs(m) == 10 * 60 * 1000);
    m.muse.phase = MusePhase::Confirm;
    CHECK(a.onButton(hold(Button::Middle), m) == Action::MuseCancel && a.screen() == Screen::Muse);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::MuseConfirm);
    m.muse.phase = MusePhase::Stopping;
    CHECK(a.onButton(hold(Button::Middle), m) == Action::None);
    m.muse.phase = MusePhase::Off;
    // Talking to it.
    m.wifiOn = false;
    CHECK(a.onButton(hold(Button::Boot), m) == Action::None);
    m.wifiOn = true;
    CHECK(a.onButton(hold(Button::Boot), m) == Action::StartTalking && a.screen() == Screen::Recording && a.withMuse());
    m.rec.phase = RecorderState::Running;
    CHECK(a.tick(m) == Action::None);
    m.rec.phase = RecorderState::Done, m.rec.id = 1;
    CHECK(a.tick(m) == Action::AskMuse && a.screen() == Screen::Muse && a.tick(m) == Action::None);
    m.rec.phase = RecorderState::Off;
    m.muse.waiting = true;
    CHECK(a.onButton(hold(Button::Boot), m) == Action::None && a.idleLimitMs(m) == 12 * 60 * 1000);  // one at a time
    m.muse.waiting = false;
    // Pages, then the questions before it.
    std::string text;
    for (int i = 0; i < 60; i++) text += "A sentence that takes up some room on the page. ";
    m.muse.talk = {layoutTalk(1, "First?", "Yes.", "", 1), layoutTalk(2, "Second?", text, "", 1)};
    CHECK(m.muse.talk[0]->count() == 1 && m.muse.talk[1]->count() > 2);
    const auto same = [&](const App& x, const App& y) {
        std::vector<uint8_t> p(kFrameBytes), q(kFrameBytes);
        Canvas c(p.data()), d(q.data());
        x.render(c, m), y.render(d, m);
        return p == q;
    };
    App top = a;
    a.onButton(tap(Button::Down), m);
    CHECK(!same(a, top));
    a.onButton(tap(Button::Up), m);
    CHECK(same(a, top));
    a.onButton(tap(Button::Up), m);
    const App older = a;
    CHECK(!same(older, top));
    a.onButton(tap(Button::Up), m);
    CHECK(same(a, older));  // nothing before the first
    a.onButton(tap(Button::Down), m);
    CHECK(same(a, top));
    // The menu.
    CHECK(a.onButton(tap(Button::Middle), m) == Action::None && a.screen() == Screen::MuseMenu && a.withMuse() && a.place().screen == static_cast<uint8_t>(Screen::Muse));
    CHECK(a.onButton(tap(Button::Middle), m) == Action::None && a.screen() == Screen::Muse);
    m.muse.failed = true;
    a.onButton(tap(Button::Middle), m);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::MuseRetry && a.screen() == Screen::Muse);
    a.onButton(tap(Button::Middle), m);
    a.onButton(tap(Button::Down), m);
    a.onButton(tap(Button::Middle), m);
    CHECK(a.screen() == Screen::TextSizes && a.withMuse() && a.onButton(hold(Button::Middle), m) == Action::SaveTextSize && a.screen() == Screen::MuseMenu);
    for (int i = 0; i < 2; i++) a.onButton(tap(Button::Down), m);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::None && a.onButton(tap(Button::Middle), m) == Action::MuseClear && a.screen() == Screen::Muse);
    a.onButton(tap(Button::Middle), m);
    toEnd(a, m);
    CHECK(a.onButton(tap(Button::Middle), m) == Action::MusePair && a.screen() == Screen::Muse);
    CHECK(a.onButton(hold(Button::Middle), m) == Action::None && a.screen() == Screen::Home && !a.withMuse());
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
    a.show(Screen::Todos);
    a.onButton(tap(Button::Down), m);
    a.onButton(tap(Button::Middle), m);
    notes::TodoFile f;
    f.base = kTodos;
    f.toggle(a.todoLine());
    m.todos = std::make_shared<std::vector<notes::Todo>>(notes::parseTodos(f.shown()));
    m.sync.waiting = 1;
    save(dir, "21-todos", a, m);
    m.todos = std::make_shared<std::vector<notes::Todo>>(notes::parseTodos("- [ ] Twice\n- [ ] Twice\n"));
    a.onButton(tap(Button::Middle), m);
    save(dir, "22-todo-twice", a, m);
    m = sample();
    a.show(Screen::Notes);
    save(dir, "23-notes", a, m);
    for (int i = 0; i < 5; i++) a.onButton(tap(Button::Down), m);
    a.onButton(tap(Button::Middle), m);
    save(dir, "24-folder", a, m);
    a.onButton(tap(Button::Middle), m);
    save(dir, "25-note-opening", a, m);
    m.doc = layoutNote(a.noteId(), "Projects/Kitchen shelf plan.md", "Changed today, 2:05 PM",
                       "Two oak shelves above the **counter**, deep enough for dinner plates.\n\n## Measurements\n- Wall space is 118 cm wide\n- Leave 40 cm above the "
                       "counter\n\n## To buy\n- [x] Oak boards\n- [ ] Four brackets\n- [ ] Wall anchors\n\n> Check for pipes before drilling near the sink.\n\n1. Measure\n2. Drill\n\nDone.\n\nMore on the next page, once this one is full.", 1);
    save(dir, "26-note", a, m);
    a = App();
    a.show(Screen::Tools);
    save(dir, "27-tools", a, m);
    a.show(Screen::NavTest);
    save(dir, "28-screen-test", a, m);
    m.nav = {false, 5000, 5000, 743, 0, 12, ""};
    save(dir, "29-screen-test-passed", a, m);
    m.sync = {Sync::NotSetUp, "", "", 0, 0, 0, ""};
    m.library = std::make_shared<notes::Library>();
    m.todos = std::make_shared<std::vector<notes::Todo>>();
    a.show(Screen::Home);
    save(dir, "30-home-not-set-up", a, m);
    m = sample();
    a = App();
    a.onButton(hold(Button::Boot), m);
    m.rec.phase = RecorderState::Running, m.rec.seconds = 24;
    save(dir, "31-recording", a, m);
    m.rec.phase = RecorderState::Done;
    a.tick(m);
    m.muse.phase = MusePhase::Online;
    save(dir, "32-recorded", a, m);
    for (int i = 0; i < 2; i++) a.onButton(tap(Button::Down), m);
    save(dir, "55-recorded-muse", a, m);
    m.rec.seconds = 8, m.wifiOn = false;
    save(dir, "56-recorded-no-wifi", a, m);
    m.wifiOn = true;
    {
        Model q = m;
        auto rs = std::make_shared<voice::Recordings>(*m.recordings);
        rs->list[0].kind = voice::Kind::Muse, rs->list[0].seconds = 48;
        q.recordings = rs, q.rec = {};
        App u;
        u.show(Screen::Muse);
        save(dir, "57-muse-writing-down", u, q);
        rs->list[1].kind = voice::Kind::Muse, rs->list[1].title = "Weekend trip ideas", rs->list[1].text = "What could we do in Portland for two days in January?";
        u.show(Screen::Recordings);
        save(dir, "58-recordings-muse", u, q);
        u.onButton(tap(Button::Down), q);
        u.onButton(tap(Button::Middle), q);
        save(dir, "59-one-recording-muse", u, q);
    }
    a.show(Screen::Recordings);
    m.transcribing = m.recordings->list[0].id;
    save(dir, "33-recordings", a, m);
    m.transcribing = 0, m.wifi = Wifi::Failed;
    save(dir, "34-recordings-offline", a, m);
    for (int i = 0; i < 4; i++) {
        a.show(Screen::Recordings);
        for (int k = 0; k < i; k++) a.onButton(tap(Button::Down), m);
        a.onButton(tap(Button::Middle), m);
        save(dir, (std::to_string(35 + i) + "-one-recording").c_str(), a, m);
        a.onButton(hold(Button::Middle), m);
        a.onButton(hold(Button::Middle), m);
    }
    m.wifi = Wifi::Connected;
    m = sample();
    a.show(Screen::Soak);
    save(dir, "2-test-start", a, m);
    soakStart(m.soak, 0);
    m.usb = true;
    m.soak.elapsed = 45000, m.soak.rounds = 742, m.soak.sleeps = 70, m.soak.minFreeInternal = 151000;
    m.soak.lowestStack = 3120, m.soak.worstLeak = 212;
    save(dir, "3-test-running", a, m);
    a.onButton(hold(Button::Power), m);
    a.onButton(tap(Button::Up), m);
    save(dir, "9-quick-actions-test", a, m);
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
    m.wifiOn = false, m.wifi = Wifi::Off, m.gemini = false;
    m.sync.state = Sync::Failed, m.sync.error = "The notes token isn't allowed to do this. Check its permissions.", m.sync.notice = "Your todo file wasn't found.";
    save(dir, "45-setup-wifi-off", s, m);
    m = sample();
    for (auto [scr, n] : {std::pair{Screen::Standby, "10-standby"}, {Screen::PoweredOff, "11-powered-off"}, {Screen::BatteryEmpty, "12-battery-empty"}}) {
        App z;
        z.show(scr);
        save(dir, n, z, m);
    }
    m.wifi = Wifi::Connected;
    App u;
    u.show(Screen::Muse);
    save(dir, "14-muse-no-token", u, m);
    m.muse.phase = MusePhase::NotPaired;
    save(dir, "15-muse-not-paired", u, m);
    m.muse.phase = MusePhase::Pairing;
    m.muse.note = "In the Muse app, choose MuseGadget-F70518.";
    save(dir, "16-muse-pairing", u, m);
    m.muse.phase = MusePhase::Confirm;
    save(dir, "17-muse-confirm", u, m);
    m.muse.phase = MusePhase::Off;
    m.muse.note = "Muse isn't answering. Try again later.";
    m.muse.failed = true;
    save(dir, "18-muse-failed", u, m);
    m.muse = {};
    m.muse.phase = MusePhase::Online;
    m.muse.talk = {layoutTalk(1, "What's a quick dinner with eggs and spinach?", "Try a **spinach omelette**. Cook the spinach first until it wilts, then set it aside.\n\n1. Beat three eggs\n2. Add spinach and cheese\n3. Fold once the edges are firm\n\nIt takes about ten minutes.", "", 1)};
    save(dir, "19-muse-answer", u, m);
    std::string answer;
    for (int i = 0; i < 12; i++) answer += "Hello from Muse, your inkpad is connected. ";
    m.muse.talk.push_back(layoutTalk(2, "And one that is long?", answer + "\n\n## More\n" + answer, "", 1));
    save(dir, "46-muse-long", u, m);
    u.onButton(tap(Button::Up), m);
    save(dir, "47-muse-older", u, m);
    u.onButton(tap(Button::Down), m);
    m.muse.talk.push_back(layoutTalk(3, "(a spoken message)", "", "", 1));
    m.muse.phase = MusePhase::Waking, m.muse.waiting = true, m.muse.note = "Muse is asleep. Open the Muse app on your phone to wake it.";
    save(dir, "20-muse-waking", u, m);
    m.muse.talk.back() = layoutTalk(3, "(a spoken message)", "", "The connection dropped while Muse was answering. Look in the Muse app on your phone.", 1);
    m.muse.phase = MusePhase::Online, m.muse.waiting = false, m.muse.failed = true, m.muse.note.clear();
    save(dir, "48-muse-error", u, m);
    u.onButton(tap(Button::Middle), m);
    save(dir, "49-muse-menu", u, m);
    m.muse.talk.clear();
    u.show(Screen::Muse);
    save(dir, "50-muse-empty", u, m);
    u.onButton(hold(Button::Boot), m);
    m.rec.phase = RecorderState::Running, m.rec.seconds = 7;
    save(dir, "51-muse-talking", u, m);
    m = sample();
    // Books
    auto shelf = std::make_shared<books::Shelf>();
    shelf->adopt({{"walden.epub", 1}, {"Austen/pride.epub", 1}, {"Guides/router.md", 1}, {"broken.epub", 1}, {"alice.epub", 1}});
    const auto book = [&](const char* path, const char* title, const char* author, int percent, int64_t opened) {
        auto* e = shelf->find(books::idOf(path));
        e->title = title, e->author = author, e->percent = percent, e->opened = opened, e->known = true;
        return e;
    };
    book("walden.epub", "Walden, and On The Duty Of Civil Disobedience", "Henry David Thoreau", 34, 90);
    book("Austen/pride.epub", "Pride and Prejudice", "Jane Austen", 100, 80);
    book("Guides/router.md", "Router guide", "", 0, 0);
    book("alice.epub", "Alice's Adventures in Wonderland", "Lewis Carroll", 3, 70);
    book("broken.epub", "broken", "", 0, 0)->error = "This book is damaged, or isn't a book inkpad can read.";
    shelf->sort();
    m = sample();
    m.shelf = std::make_shared<books::Shelf>();
    App b;
    b.show(Screen::Books);
    save(dir, "39-no-books", b, m);
    m.shelf = shelf;
    save(dir, "40-books", b, m);
    {
        App d;
        d.show(Screen::Books);
        d.onButton(tap(Button::Up), m);
        save(dir, "60-books-add", d, m);
        d.onButton(tap(Button::Middle), m);
        Model q = m;
        q.address = "192.168.68.75";
        q.adding.phase = Adding::Open, q.adding.code = "482913";
        save(dir, "61-add-books", d, q);
        q.adding.web.receiving = "Pride and Prejudice.epub";
        save(dir, "62-add-books-receiving", d, q);
        q.adding.web.receiving.clear(), q.adding.web.last = "Pride and Prejudice.epub", q.adding.web.added = 2;
        save(dir, "63-add-books-added", d, q);
    }
    App home;
    save(dir, "1-home", home, m);
    home.onButton(tap(Button::Down), m);
    save(dir, "52-home-notes", home, m);
    home.onButton(hold(Button::Power), m);
    save(dir, "53-quick-actions", home, m);
    home.onButton(tap(Button::Up), m);
    home.onButton(tap(Button::Middle), m);
    save(dir, "54-quick-power-off", home, m);
    Reader reader([](const std::string&) { return memorySource(sampleEpub()); });
    const auto follow = [&](Action act) {
        for (; act == Action::OpenBook; act = b.tick(m)) m.reading = reader.open(b.bookRequest(), "a.epub", m.textSize);
        b.tick(m);
    };
    const Action opened = b.onButton(tap(Button::Middle), m);
    save(dir, "41-opening", b, m);
    follow(opened);
    for (int i = 0; i < 4; i++) follow(b.onButton(tap(Button::Down), m));
    save(dir, "42-reading", b, m);
    b.onButton(tap(Button::Middle), m);
    save(dir, "43-book-menu", b, m);
    b.onButton(tap(Button::Down), m);
    b.onButton(tap(Button::Middle), m);
    save(dir, "44-contents", b, m);
    App none;  // nothing known yet must still draw
    save(dir, "13-home-unknown", none, Model{});
}

int main(int argc, char** argv) {
    setenv("TZ", "PST8PDT,M3.2.0,M11.1.0", 1);
    tzset();
    // The slow groups can run beside each other: tests FOLDER basic | sync | buttons | buttons2 | voice | books. All of them without a name.
    const std::string group = argc > 2 ? argv[2] : "";
    if (group.empty() || group == "sync") testSyncRandom();
    if (group.empty() || group == "buttons") testButtonsRandom(1);
    if (group.empty() || group == "buttons2") testButtonsRandom(2);
    if (group.empty() || group == "voice") testVoiceRandom();
    if (group.empty() || group == "books") testBooks();
    if (group.empty() || group == "basic") {
        testVoice();
        testButtons();
        testText();
        testForm();
        testSoak();
        testRefresh();
        testApp();
        testQuickActions();
        testSendToMuse();
        testClimate();
        testMuse();
        testMuseScreen();
        testNotes();
        if (argc > 1) pictures(argv[1]);
    }
    printf("All %d checks passed\n", checks);
}
