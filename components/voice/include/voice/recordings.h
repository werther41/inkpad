#pragma once
#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>
#include "notes/sync.h"
#include "voice/wav.h"

// Voice recordings and their way to the notes server. No hardware in here.
namespace voice {
enum class Kind : uint8_t { Note, Todo, Muse };  // Muse: a question. Up to 20 s it gets the audio, longer ones as text.
enum class Stage : uint8_t {
    Waiting,  // to be transcribed
    Ready,    // transcribed; to be sent to the notes server
    Saved     // there, or with Muse. The audio stays for 30 days.
};

struct Recording {
    int64_t id = 0;    // the audio is <id>.wav
    int64_t when = 0;  // seconds; 0 if the clock wasn't set
    int seconds = 0;
    Kind kind = Kind::Note;
    Stage stage = Stage::Waiting;
    bool failed = false;  // needs the person; not tried again by itself
    int tries = 0;        // begun but never finished: something crashed
    std::string error;
    std::string title, text;         // a note
    std::vector<std::string> items;  // todos
    std::string path;  // where the note goes; decided before sending, so a lost answer can't make a second one
    int before = -1;   // how often the first todo was in the file before sending; -1: never sent
    bool audioForMuse() const { return kind == Kind::Muse && seconds < kMaxTalkSeconds; }
    bool forMuse() const { return kind == Kind::Muse && !failed && (stage == Stage::Ready || (stage == Stage::Waiting && audioForMuse())); }  // can go now
    std::string name() const;  // the title or the todos; empty until transcribed
};

struct Recordings {
    std::vector<Recording> list;  // newest first
    Recording* find(int64_t id);
    const Recording* find(int64_t id) const;
    std::string pack() const;
    static bool unpack(const std::string& s, Recordings& out);
    // After switching on: matches the list to the audio files (name and size). `readable`: the list could be read.
    // Returns true if it changed.
    bool adopt(const std::vector<std::pair<int64_t, int64_t>>& audio, bool readable);
    int waiting() const;
    std::vector<int64_t> expired(time_t now) const;  // saved, and older than 30 days
};

struct Config {
    std::string model;
    notes::Config notes;
    bool gemini = false, server = false;  // set up?
};

class Cloud {
public:
    virtual ~Cloud() = default;
    // Posts `before` + the audio of recording `id` in base64 + `after` to Gemini. Returns the HTTP status, 0 without a complete answer.
    virtual int transcribe(int64_t id, const std::string& before, const std::string& after, std::string& reply) = 0;
};

class Host {
public:
    virtual ~Host() = default;
    virtual bool cancelled() = 0;
    virtual std::vector<Recording> waiting() = 0;  // oldest first
    virtual void working(int64_t id) = 0;          // shown as "transcribing now"; 0 = none
    // Saves progress. False if it was deleted or changed meanwhile, or the card failed: leave it for later.
    virtual bool update(const Recording& r) = 0;
    virtual bool todoContent(const std::string& content) = 0;  // the todo file after adding
};

// Moves every waiting recording as far as it will go. Returns how many reached the notes server.
int process(const Config& c, Cloud& cloud, notes::Api& api, Host& host);

struct Transcript {
    enum Result { Ok, NoSpeech, Later, Refused, Key } result = Later;  // Refused: trying again by itself won't help
    std::string error, title, text;
    std::vector<std::string> items;
};
void request(const std::string& model, Kind kind, std::string& before, std::string& after);
Transcript readReply(int http, const std::string& reply, Kind kind);

std::string fileName(const std::string& title, const Recording& r);  // safe as a note name
std::string noteText(const Recording& r);
}  // namespace voice
