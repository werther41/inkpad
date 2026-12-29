#pragma once
#include <ctime>
#include <memory>
#include <string>
#include <vector>
#include "books/book.h"
#include "books/shelf.h"
#include "core/book_web.h"
#include "core/buttons.h"
#include "core/climate.h"
#include "core/canvas.h"
#include "core/document.h"
#include "core/soak.h"
#include "notes/library.h"
#include "notes/todo.h"
#include "voice/recordings.h"

enum class Wifi { NotSetUp, Off, Connecting, Connected, Failed };
enum class Portal { Off, Opening, Open, Failed };
enum class Sync { NotSetUp, Idle, Running, Done, Failed };
enum class MusePhase { NoToken, NotPaired, Off, Connecting, Waking, Online, Sending, Thinking, Pairing, Confirm, Saving, Stopping };  // Off: paired, but not connected

struct MuseState {
    MusePhase phase = MusePhase::NoToken;
    std::string note;   // what it is doing, or what went wrong
    bool waiting = false;  // a question is on its way, or being answered
    bool failed = false;   // trying again may help
    bool unseen = false;   // an answer came while another screen was showing
    std::vector<std::shared_ptr<const Document>> talk;  // questions and answers, oldest first
    bool pairing() const { return phase >= MusePhase::Pairing; }
    bool paired() const { return phase >= MusePhase::Off; }
};

struct SyncInfo {
    Sync state = Sync::NotSetUp;
    std::string error, notice;
    int waiting = 0;          // ticks not sent yet
    int done = 0, total = 0;  // notes to fetch in this sync
    std::string last;         // "2:10 PM", empty if not since it was switched on
};

// The microphone.
struct RecorderState {
    enum Phase { Off, Starting, Running, Saving, Done, Failed } phase = Off;
    int seconds = 0;
    int64_t id = 0;      // the finished recording
    std::string error;
    bool busy() const { return phase == Starting || phase == Running || phase == Saving; }
};

// The answer to App's last request to open a book, a chapter or the next part.
struct Reading {
    int request = 0;                         // which request this answers
    std::shared_ptr<const books::Book> book;
    std::shared_ptr<const BookPart> part;
    uint32_t offset = 0;                     // the place in the part to show
    std::string error;                       // it couldn't be opened
};

// Presses buttons by itself, thousands of times, to find screens that stop responding.
struct NavTest {
    bool running = false;
    int presses = 0, target = 0, slowestMs = 0, stuck = 0, syncs = 0;
    std::string stuckOn;
};

// The page for adding books.
struct Adding {
    enum Phase : uint8_t { Off, Opening, Open, Failed } phase = Off;
    std::string code;
    BookWeb::State web;
};

// Everything the screens show that comes from the outside.
struct Model {
    std::string version;
    std::string time, day, date;  // "2:14 PM", "Saturday", "December 26"; time empty if unknown
    std::string shortDate;        // "Sat, Dec 26"
    Wifi wifi = Wifi::Off;
    bool wifiOn = true;           // the switch in Setup
    std::string wifiName, address;
    int battery = -1;  // percent, -1 = unknown
    int batteryMv = 0;
    bool charging = false, usb = false;
    bool sdOk = false, clockOk = false, powerChipOk = false;
    int sdTotalMb = 0, sdFreeMb = 0;
    int crashReports = 0;
    Climate climate;
    Portal portal = Portal::Off;
    std::string portalName, portalPassword;
    SoakRecord soak;
    MuseState muse;
    SyncInfo sync;
    NavTest nav;
    time_t now = 0;  // 0 if the clock isn't set
    int textSize = 1;
    std::shared_ptr<const notes::Library> library;          // null until read from the card
    std::shared_ptr<const std::vector<notes::Todo>> todos;  // null until read from the card
    std::shared_ptr<const Document> doc;                    // the note opened last
    int64_t docFailed = 0;                                  // a note that couldn't be opened
    std::shared_ptr<const books::Shelf> shelf;              // null until read from the card
    bool lookingForBooks = false;
    Adding adding;
    Reading reading;
    int64_t up = 0;  // milliseconds since it was switched on
    RecorderState rec;
    std::shared_ptr<const voice::Recordings> recordings;    // null until read from the card
    int64_t playing = 0, transcribing = 0;                  // which recording
    bool gemini = false, beeps = true;
};

enum class Screen : uint8_t {
    Home, Todos, Notes, Folder, Note, Recordings, OneRecording, Books, Reading, BookMenu, Contents, Muse, MuseMenu, Setup, Tools, Soak, NavTest, Check, TextSizes,  // those up to here can be returned to
    AddBooks, Recording, Recorded, PowerMenu /* Quick actions */, Standby, PoweredOff, BatteryEmpty
};
const char* screenName(Screen s);
int shownSeconds(int recorded);  // what the recording screen counts: every second at first, later every 5
std::string changedText(int64_t ms, time_t now);  // "Changed today, 2:05 PM"
enum class Action {
    None, Sleep, PowerOff, StartPortal, StopPortal, StartSoak, StopSoak, StartNavTest, StopNavTest, RefreshCheck,
    MusePair, MuseConfirm, MuseCancel, MuseRetry, MuseClear, StartTalking, AskMuse, OpenNote, TickTodo, SyncNow, SaveTextSize, SwitchBeeps, SwitchWifi,
    StartRecording, KeepRecording, DeleteRecording, SetKind, RetryRecording, Play, StopPlaying,
    ListBooks, OpenBook, BookMoved, StartAdding, StopAdding
};

// Where the person is. Plain data, because it is kept through sleep.
struct Place {
    uint8_t screen = 0, from = 0;
    int16_t home = 0, setup = 0, tools = 0, list = 0, folderSel = 0, page = 0;
    int64_t note = 0, recording = 0, book = 0;
    int32_t section = 0;
    uint32_t offset = 0;
    char folder[120] = {};
};

class App {
public:
    Action onButton(const ButtonEvent& e, const Model& m);
    Action tick(const Model& m);  // call before drawing: follows the recorder and the opened book
    void render(Canvas& c, const Model& m) const;
    Screen screen() const { return screen_; }
    int selected() const { return sel_; }
    int64_t noteId() const { return note_; }               // for OpenNote
    const std::string& todoLine() const { return tick_; }  // for TickTodo
    int64_t recordingId() const { return recording_; }     // for the recording actions
    voice::Kind kind() const { return kind_; }             // for KeepRecording and SetKind
    struct BookRequest {
        int64_t id;
        int number, section;
        uint32_t offset;
        int chapter;  // -1, or go to where this one begins
    };
    const BookRequest& bookRequest() const { return want_; }  // for OpenBook
    struct BookPlace {
        int64_t id;
        int section;
        uint32_t offset;
        int percent;
    };
    BookPlace bookPlace() const { return {book_, section_, offset_, percent_}; }  // for BookMoved
    bool withMuse() const;                                 // the Muse screen, or on the way back to it
    int textSize() const { return size_; }                 // for SaveTextSize
    void say(const std::string& s) { message_ = s; }       // shown until the next press
    void show(Screen s);
    Place place() const;
    void restore(const Place& p);                // after waking; ignores nonsense
    uint32_t idleLimitMs(const Model& m) const;  // 0 = stay awake
    uint32_t bootHoldMs() const { return screen_ == Screen::Reading ? 600 : 300; }  // longer where a press turns the page

private:
    Screen screen_ = Screen::Home, before_ = Screen::Home, from_ = Screen::Notes, recFrom_ = Screen::Home, sizeFrom_ = Screen::Setup;
    int sel_ = 0, homeSel_ = 0, setupSel_ = 0, toolsSel_ = 0, listSel_ = 0, folderSel_ = 0, beforeSel_ = 0, recSel_ = 0, recFromSel_ = 0;
    int size_ = 1, page_ = 0;
    int64_t note_ = 0, recording_ = 0, askedAt_ = 0;
    int64_t book_ = 0, shelfKey_ = 0;  // the open book; the one selected in the list
    int section_ = 0, percent_ = 0, shelfSel_ = 0, jump_ = -1;
    uint32_t offset_ = 0;
    BookRequest want_ = {};
    bool asking_ = false, moved_ = false;
    bool addRow_ = false;  // "Add books", below the list, is selected
    voice::Kind kind_ = voice::Kind::Note;
    bool sure_ = false;  // pressed Delete or Power off once
    std::string folder_, tick_, message_;
    std::string todoKey_;             // the selected todo, which can move when the file changes
    std::vector<std::string> kept_;   // ticked during this visit, so still shown
    bool bootHeld_ = false;
    int presses_[static_cast<int>(Button::Count)] = {};
    Action select(const Model& m);
    Action back(const Model& m);
    Action open(int64_t id, Screen from);
    Action record(const Model& m);
    Action keep(voice::Kind k);
    void leaveRecorder();
    std::vector<int> recordingRows(const Model& m, const voice::Recording& r) const;
    void drawRecording(Canvas& c, const Model& m) const;
    void drawRecorded(Canvas& c, const Model& m) const;
    void drawRecordings(Canvas& c, const Model& m) const;
    void drawOneRecording(Canvas& c, const Model& m) const;
    void move(int step, bool round, const Model& m);
    Action page(int step, bool round, const Model& m);  // Up and Down
    Action jumpTo(Screen to, const Model& m);
    void closeQuick();
    struct Here {
        const BookPart* part;  // null if not opened yet
        uint32_t offset;
    };
    Here here(const Model& m) const;
    bool failed(const Model& m) const { return m.reading.request == want_.number && !m.reading.error.empty(); }
    Action ask(int section, uint32_t offset, int chapter = -1);
    void adopt(const Model& m);
    void turn(int step, const Model& m);
    int shelfIndex(const Model& m) const;
    void drawBooks(Canvas& c, const Model& m) const;
    void drawAddBooks(Canvas& c, const Model& m) const;
    void drawReading(Canvas& c, const Model& m) const;
    void drawBookMenu(Canvas& c, const Model& m) const;
    void drawContents(Canvas& c, const Model& m) const;
    std::vector<int> visibleTodos(const Model& m) const;
    int todoIndex(const Model& m, const std::vector<int>& visible) const;
    void drawTodos(Canvas& c, const Model& m) const;
    void drawNote(Canvas& c, const Model& m) const;
    int64_t talk_ = 0;  // the question shown; 0 = the newest
    int talkPage_ = 0;
    int talkIndex(const Model& m) const;
    void drawMuse(Canvas& c, const Model& m) const;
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
    // The clock on the recording screen changes very often, but only a few digits. One in 5 counts.
    void ticked() {
        if (++ticks_ % 5 == 0) quick_++;
    }
    int quick() const { return quick_; }

private:
    static constexpr int kSoft = 8, kHard = 20;
    bool first_ = true;
    int quick_ = 0, ticks_ = 0;
};
