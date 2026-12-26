#pragma once
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

// What is said to Muse and what comes back. No hardware or network in here, so it is tested on the Mac.
namespace muse {

struct Vm {  // the computer Muse runs on for this account
    std::string id, token;
};
enum class VmList { Ok, Empty, Bad };
VmList parseVmList(const std::string& json, Vm& out);  // the account's default one, or else the first

struct Tokens {
    std::string node, access, refresh;
};
bool parseTokens(const std::string& json, Tokens& io);  // replaces access and refresh, only if both are there
std::string refreshHeader(const std::string& refreshToken);
std::string refreshBody(const std::string& node, const std::string& gadgetToken);
std::string packTokens(const Tokens& t);  // one block, so that saving it is all or nothing
bool unpackTokens(const std::string& s, Tokens& out);
bool validGadgetToken(const std::string& s);

std::string registerMessage(const std::string& requestId, const std::string& node, const std::string& version);
std::string refuseMessage(const std::string& invokeId);
std::string chatBody(const std::string& node, const std::string& text);
std::string withLength(const std::string& json);  // control messages start with their length

// Reads the control stream.
class Control {
public:
    enum class Event { Registered, Rejected, Unpaired, Invoke };
    struct Item {
        Event event;
        std::string id;
    };
    explicit Control(std::string registerId) : id_(std::move(registerId)) {}
    bool feed(const uint8_t* data, size_t len, std::vector<Item>& out);  // false: unreadable, give up

private:
    std::string id_, buf_;
};

// Follows the answer to one message among everything happening in the chat.
class Turn {
public:
    bool feed(const uint8_t* data, size_t len, uint32_t nowMs);  // chat events; false: unreadable, give up
    bool acknowledge(const std::string& json, uint32_t nowMs);   // the answer to sending the message
    bool complete(uint32_t nowMs) const;
    bool unanswered(uint32_t nowMs) const;  // Muse finished without saying anything
    std::string text() const;

private:
    struct Reply {
        std::string id, text;
        bool done = false;
    };
    void line(const std::string& json, uint32_t nowMs);
    Reply* find(const std::string& id);
    std::string buf_, session_;
    std::string held_;  // lines that arrived before the acknowledgement; one block, so it lands in external memory
    int heldLines_ = 0;
    std::set<std::string> mine_, ignored_;
    std::vector<Reply> replies_;
    bool acked_ = false, busy_ = false, finished_ = false, overflow_ = false;
    uint32_t last_ = 0;
};

// WebSocket framing.
std::string wsHeader(uint8_t opcode, size_t len, const uint8_t mask[4]);
struct WsFrame {
    bool final = false;
    uint8_t opcode = 0;
    size_t header = 0, size = 0;  // the payload follows the header
};
enum class WsParse { NeedMore, Ok, Bad };
WsParse wsParse(const uint8_t* data, size_t len, size_t maxPayload, WsFrame& out);
int httpStatus(const std::string& head);  // 0 if unreadable
std::string urlEscape(const std::string& s);
}  // namespace muse
