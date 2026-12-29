#pragma once
#include <functional>
#include <cstdint>
#include <string>
#include <vector>
#include "core/app.h"
#include "core/soak.h"
#include "muse/protocol.h"

// Messages to the main (screen) task.
enum class Msg : uint8_t { Button, TestButton, Changed, SoakFrame, SoakSleep };
bool post(Msg m, ButtonEvent e = {});  // safe from any task; drops the message if the queue is full

struct NotesSettings {
    std::string url, vault, token, folders, todoPath;
    bool complete() const { return !url.empty() && !vault.empty() && !token.empty(); }
};

// Values kept in internal flash.
namespace settings {
void init();
std::string wifiName();
std::string wifiPassword();
bool saveWifi(const std::string& name, const std::string& password);
int timeZone();
void saveTimeZone(int index);  // also applies it
void applyTimeZone();
SoakRecord loadSoak();
bool saveSoak(const SoakRecord& r);
int crashCount();
void addCrash();
std::string museToken();  // the gadget token from gadgets.muse.ai
bool saveMuseToken(const std::string& token);
bool loadMuse(muse::Tokens& out);  // the sign-in made by pairing; false if not paired
bool saveMuse(const muse::Tokens& t);
bool forgetMuse();
NotesSettings notes();
bool saveNotes(const NotesSettings& s);
int textSize();
void saveTextSize(int size);
std::string geminiKey();
std::string geminiModel();
bool saveGemini(const std::string& key, const std::string& model);
bool beeps();
void saveBeeps(bool on);
bool wifiOn();
void saveWifiOn(bool on);
}  // namespace settings

namespace net {
void init();
void start();  // connects in the background; does nothing if not set up or switched off
void allow(bool on);  // the switch in Setup. start() or stop() must follow.
bool allowed();
void stop();
Wifi state();
bool wait(uint32_t ms, const volatile bool* cancel);  // true once connected
std::string address();
void fast(bool on);  // without power saving, which slows uploads down
bool resolves(const char* host);
std::vector<std::string> scan();
bool startAccessPoint(const char* name, const std::string& password);
}  // namespace net

namespace portal {
constexpr const char* kName = "inkpad-setup";
bool open();
void close();
bool isOpen();
bool saved();  // true once after new settings were saved
std::string password();
}  // namespace portal

// The page for adding and deleting books, on the home Wi-Fi.
namespace bookpage {
void opening();     // for the screen, until open() is done
bool open();        // with a new code
void close();       // an upload that is still going on is thrown away
bool used();        // true once after a browser asked for something
Adding snapshot();
}  // namespace bookpage

namespace diag {
BootKind bootKind();
const char* bootReason();
void saveCrashReport();              // moves a crash report from flash to the SD card
void log(const std::string& text);   // to serial and /sd/inkpad/logs/events.log
std::string stamp();                 // "2026-12-26 14:14:05"
void watchTask();                    // include the calling task in lowestStack()
void unwatchTask();
uint32_t lowestStack();
}  // namespace diag

// Recording, playback and the list of recordings.
namespace voicebox {
struct View {
    std::shared_ptr<const voice::Recordings> recordings;
    RecorderState rec;
    int64_t playing = 0, transcribing = 0;
};
void init(bool beeps);
View view();
void startRecording();  // ends by itself when BOOT is let go
void startTalking();    // the same, for Muse: kept in kTalkFile only, and not in the list
constexpr const char* kTalkFile = "/sd/inkpad/muse.wav";
void play(int64_t id);
void stopPlaying();
void setBeeps(bool on);
void stop();  // before sleep or power off; waits until a recording is saved
// These change what is shown at once. saveList() or forget() must follow, on a task that may wait for the card.
void keep(int64_t id, voice::Kind k);
void setKind(int64_t id, voice::Kind k);
void retry(int64_t id);
void remove(int64_t id);
// These wait for the card or the network.
void load();
void saveList();
void forget(int64_t id);  // deletes the audio
bool anyWaiting();
std::string audioFile(int64_t id);
voice::Recording forMuse();     // the oldest that can go to Muse now; id 0: none
void sentToMuse(int64_t id);    // saveList() must follow
int64_t audioBytes(int64_t id);
size_t readAudio(int64_t id, size_t offset, void* data, size_t size);
int send(const voice::Config& c, voice::Cloud& cloud, notes::Api& api, const std::function<bool()>& cancelled,
         const std::function<bool(const std::string&)>& todoContent);
}  // namespace voicebox

// Everything slow happens here, on two tasks of its own, so the screen and buttons never wait for the card or the network.
namespace work {
struct View {  // what the screens show; copied quickly
    std::shared_ptr<const notes::Library> library;
    std::shared_ptr<const std::vector<notes::Todo>> todos;
    std::shared_ptr<const Document> doc;
    int64_t docFailed = 0;
    SyncInfo sync;
    Portal portal = Portal::Off;
    int sdTotalMb = 0, sdFreeMb = 0;
    bool gemini = false;
    int syncs = 0;  // finished since it was switched on
    std::shared_ptr<const books::Shelf> shelf;
    bool lookingForBooks = false;
    Reading reading;
    int bookChanges = 0;  // how many bookChanged() are done
};
void init();
View view();
void openNote(int64_t id, int textSize);
bool toggleTodo(const std::string& line);  // shown at once, saved and sent in the background
void syncNow();
void openPortal();
void closePortal();       // and goes back to Wi-Fi
void settingsChanged();   // after the setup page was used
void connect();
void checkCard();
void saveTextSize(int size);
void saveBeeps(bool on);
void switchWifi(bool on);  // remembered through sleep and power off
void recordingsChanged(bool send);       // saves the list, and perhaps sends what is waiting
void recordingRemoved(int64_t id);
void clearMuse();
void listBooks();                            // looks at what is on the card now
void addBooks(bool open);                     // opens or closes the page for it
int bookChanged(int64_t id);                 // a file was added, replaced or deleted. Returns view().bookChanges from before.
void openBook(const App::BookRequest& r, int textSize);  // the answer is in view().reading
void bookMoved(const App::BookPlace& p);     // remembered at once, saved a little later
void saveBooks();                            // waits for the card; before sleep or power off
}  // namespace work

// Presses buttons by itself; see NavTest.
namespace navtest {
void start();
void stop();
NavTest snapshot();
void answered(Screen s);  // the main task calls this after drawing the result of a press
}  // namespace navtest

// Muse: pairing, and the chat. Runs in the background; the screen follows snapshot().
namespace musechat {
void refresh();  // looks again at what is set up
MuseState snapshot();
void screenOpen(bool open);  // often, from the main task: connects while the Muse screen is showing
void ask();                  // sends what voicebox::startTalking() recorded
bool ask(const voice::Recording& r);  // its audio, or its text if it is long. False: not now. Waits for the card.
void retry();                // connects again, and sends the last one again if there was no answer
void pair();
void confirm();
void cancel();
void setPower(int battery, int millivolts, bool charging, bool usb);  // Muse may ask for it
bool active();               // it has the network or Bluetooth
void stop(bool forSleep);    // main task only. Before sleep it only waits for what must not be cut off.
// These wait for the card.
void load();
void clear();
void setTextSize(int size);
}  // namespace musechat

namespace soak {
void init(BootKind kind);   // carries on if a test was running
SoakRecord snapshot();
void start();
void stop(bool wait);
void frameShown(bool ok);   // the main task answers Msg::SoakFrame with this
}  // namespace soak
