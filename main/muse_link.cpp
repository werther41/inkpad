// Sends one message to Muse over Wi-Fi and waits for the answer:
// account lookup, then an encrypted session inside a WebSocket (Muse's own noise_core does the encryption).
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <netinet/tcp.h>
#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "services.h"
#include "muse_parts.h"
#include <xplat/noise/core/ClientSession.h>
#include <xplat/noise/core/PsaCryptoBackend.h>

namespace {
using namespace musegadgets::noise::core;
constexpr const char* TAG = "muse_link";
constexpr const char* kApi = "https://api.muse.ai";
constexpr const char* kHost = "hatch.metaaivm.com";
constexpr size_t kFrame = ClientSession::kMaxOutboundWebSocketPayloadSize;  // the largest in either direction
constexpr size_t kHeadroom = 14, kScratch = 64 * 1024, kJoined = 512 * 1024, kOut = 12 * 1024, kMaxReply = 64 * 1024;
constexpr int64_t kControl = 1, kEvents = 2, kChat = 3;
constexpr const char* kOffline = "Couldn't reach Muse. Check the internet connection and try again.";
constexpr const char* kPairAgain = "Muse no longer accepts this connection. Connect again.";

int64_t nowMs() { return esp_timer_get_time() / 1000; }

struct Release {
    void operator()(uint8_t* p) const { heap_caps_free(p); }
};
using Buffer = std::unique_ptr<uint8_t, Release>;
Buffer buffer(size_t n) { return Buffer(static_cast<uint8_t*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM))); }

std::string randomId() {
    char b[40];
    snprintf(b, sizeof b, "inkpad-%08lx-%08lx", static_cast<unsigned long>(esp_random()), static_cast<unsigned long>(esp_random()));
    return b;
}

// Returns the HTTP status, 0 if there was none. Redirects are not followed, so a token never goes elsewhere.
int http(const char* path, const std::string& authorization, const std::string* body, std::string& reply) {
    const std::string url = std::string(kApi) + path;
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = body ? HTTP_METHOD_POST : HTTP_METHOD_GET;
    cfg.timeout_ms = 15000;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 4096;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.disable_auto_redirect = true;
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return 0;
    int status = 0;
    reply.clear();
    bool ok = esp_http_client_set_header(c, "Authorization", authorization.c_str()) == ESP_OK &&
              esp_http_client_set_header(c, "X-API-Version", "1.0.0") == ESP_OK &&
              (!body || esp_http_client_set_header(c, "Content-Type", "application/json") == ESP_OK);
    ok = ok && esp_http_client_open(c, body ? body->size() : 0) == ESP_OK;
    if (ok && body) ok = esp_http_client_write(c, body->data(), body->size()) == static_cast<int>(body->size());
    if (ok && esp_http_client_fetch_headers(c) >= 0) {
        status = esp_http_client_get_status_code(c);
        const Buffer part = buffer(2048);
        int n = 0;
        while (part && (n = esp_http_client_read(c, reinterpret_cast<char*>(part.get()), 2048)) > 0 && reply.size() < kMaxReply)
            reply.append(reinterpret_cast<char*>(part.get()), n);
        if (n || !part || !esp_http_client_is_complete_data_received(c)) status = status == 401 ? 401 : 0;  // cut short
    }
    esp_http_client_cleanup(c);
    ESP_LOGI(TAG, "%s: HTTP %d, %u bytes", path, status, static_cast<unsigned>(reply.size()));
    return status;
}

// Logs the least free internal memory during each stage. Sizes only, never contents.
class Memory {
public:
    explicit Memory(int& low) : low_(low) { low_ = kb(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)); }
    ~Memory() { stage(nullptr); }
    void stage(const char* name) {
        if (name_) {
            const int low = kb(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL));
            heap_caps_monitor_local_minimum_free_size_stop();
            low_ = std::min(low_, low);
            ESP_LOGI(TAG, "memory, %s: %d KB lowest, %d KB now, largest event %u bytes", name_, low,
                     kb(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), static_cast<unsigned>(largest_));
        }
        name_ = name;
        largest_ = 0;
        if (name_) heap_caps_monitor_local_minimum_free_size_start();
    }
    void event(size_t n) { largest_ = std::max(largest_, n); }

private:
    static int kb(size_t n) { return static_cast<int>(n / 1024); }
    int& low_;
    const char* name_ = nullptr;
    size_t largest_ = 0;
};

class Link {
public:
    using Handler = std::function<void(const ServiceFrameView&)>;

    explicit Link(const std::atomic<bool>& cancel) : cancel_(cancel) {}
    ~Link() {
        session_.reset();
        if (tls_) esp_tls_conn_destroy(tls_);
    }

    // Empty on success. `refused` is set when Muse rejected the credentials rather than the network failing.
    std::string connect(const muse::Vm& vm, bool& refused) {
        rx_ = buffer(kFrame + kHeadroom);
        tx_ = buffer(kFrame + kHeadroom);
        plain_ = buffer(kScratch);
        joined_ = buffer(kJoined);  // one whole event, which may arrive in several pieces
        service_ = buffer(kOut);
        envelope_ = buffer(kOut);
        session_.reset(new (std::nothrow) ClientSession(crypto_));
        tls_ = esp_tls_init();
        if (!rx_ || !tx_ || !plain_ || !joined_ || !service_ || !envelope_ || !session_ || !tls_) return "Not enough memory.";
        esp_tls_cfg_t cfg = {};
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.timeout_ms = 15000;
        if (esp_tls_conn_new_sync(kHost, strlen(kHost), 443, &cfg, tls_) != 1) return kOffline;
        int one = 1;
        if (esp_tls_get_conn_sockfd(tls_, &socket_) != ESP_OK || socket_ < 0) return kOffline;
        setsockopt(socket_, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        fcntl(socket_, F_SETFL, fcntl(socket_, F_GETFL, 0) | O_NONBLOCK);
        if (const int status = upgrade(vm); status != 101) {
            refused = status == 401 || status == 403;
            return status ? "Muse refused the connection (code " + std::to_string(status) + ")." : kOffline;
        }
        return handshake() ? "" : "The secure connection to Muse failed. Try again.";
    }

    bool request(ServiceType service, int64_t stream, const char* path, const std::string& body, bool end) {
        const std::string id = randomId();
        const HeaderView headers[] = {{StringView("x-request-id"), StringView(id.c_str())},
                                      {StringView("x-app-id"), StringView("musegadget")},
                                      {StringView("Content-Type"), StringView("application/json")},
                                      {StringView("Accept"), StringView("application/x-ndjson")}};
        ApplicationRequestView r;
        r.verb = StringView("POST");
        r.path = StringView(path);
        if (service == ServiceType::Daemon) r.headers = Span<const HeaderView>(headers, stream == kEvents ? 4 : 3);
        r.body = bytes(body);
        r.end_body = end;
        return session_->StartOutboundApplicationRequest(service, stream, r, ByteSpan(service_.get(), kOut), ByteSpan(envelope_.get(), kOut)).ok() &&
               flush();
    }

    bool control(const std::string& json) {
        const std::string framed = muse::withLength(json);
        return session_->StartOutboundBodyChunk(ServiceType::Gadget, kControl, BodyChunkView{bytes(framed), false},
                                                ByteSpan(service_.get(), kOut), ByteSpan(envelope_.get(), kOut)).ok() &&
               flush();
    }

    // Handles what arrives until done() or the time is up. False: the connection is lost.
    bool run(int64_t ms, const std::function<bool()>& done, const Handler& handler) {
        const int64_t end = nowMs() + ms;
        while (!cancel_ && !done() && nowMs() < end) {
            muse::WsFrame f;
            const muse::WsParse p = muse::wsParse(rx_.get(), have_, kFrame, f);
            if (p == muse::WsParse::Bad) return fail("bad frame");
            if (p == muse::WsParse::NeedMore) {
                if (!fill()) return false;
                continue;
            }
            uint8_t* payload = rx_.get() + f.header;
            if (f.opcode == 8) return fail("closed by Muse");
            if (f.opcode == 9 && !send(10, payload, f.size)) return false;
            if (f.opcode < 3 && (f.opcode != 2 || !f.final)) return fail("unexpected frame type");
            if (f.opcode == 2) {
                HeaderView headers[24];
                const auto in = session_->ProcessInboundWebSocketPayload(ConstByteSpan(payload, f.size), ByteSpan(plain_.get(), kScratch),
                                                                         ByteSpan(joined_.get(), kJoined), Span<HeaderView>(headers, 24));
                if (!in.ok()) return fail(in.status.str());
                if (in.frame_status == InboundFrameStatus::Complete) handler(in.frame);
            }
            drop(f.header + f.size);
        }
        return true;
    }

private:
    static ConstByteSpan bytes(const std::string& s) { return ConstByteSpan(reinterpret_cast<const uint8_t*>(s.data()), s.size()); }
    static bool fail(const char* why) {
        ESP_LOGW(TAG, "connection lost: %s", why);
        return false;
    }
    void drop(size_t n) {
        have_ -= n;
        memmove(rx_.get(), rx_.get() + n, have_);
    }

    // Waits up to 100 ms for more data.
    bool fill() {
        const size_t room = kFrame + kHeadroom - have_;
        if (!room) return fail("frame too large");
        const int n = esp_tls_conn_read(tls_, rx_.get() + have_, room);
        if (n > 0) {
            have_ += n;
            return true;
        }
        if (n != ESP_TLS_ERR_SSL_WANT_READ && n != ESP_TLS_ERR_SSL_WANT_WRITE) return fail("read");
        fd_set set;
        FD_ZERO(&set);
        FD_SET(socket_, &set);
        timeval tv = {0, 100 * 1000};
        select(socket_ + 1, &set, nullptr, nullptr, &tv);
        return true;
    }

    bool write(const uint8_t* data, size_t len) {
        const int64_t end = nowMs() + 15000;
        while (len) {
            const int n = esp_tls_conn_write(tls_, data, len);
            if (n > 0) {
                data += n;
                len -= n;
            } else if ((n != ESP_TLS_ERR_SSL_WANT_READ && n != ESP_TLS_ERR_SSL_WANT_WRITE) || nowMs() >= end || cancel_) {
                return fail("write");
            } else {
                vTaskDelay(pdMS_TO_TICKS(10));
            }
        }
        return true;
    }

    // One WebSocket message. The payload is scrambled in place, as the standard requires.
    bool send(uint8_t opcode, uint8_t* payload, size_t len) {
        uint8_t mask[4];
        esp_fill_random(mask, sizeof mask);
        for (size_t i = 0; i < len; i++) payload[i] ^= mask[i & 3];
        const std::string h = muse::wsHeader(opcode, len, mask);
        return write(reinterpret_cast<const uint8_t*>(h.data()), h.size()) && write(payload, len);
    }

    bool flush() {
        while (session_->HasOutboundWebSocketPayload()) {
            const auto r = session_->WriteNextOutboundWebSocketPayload(ByteSpan(tx_.get(), kFrame));
            if (!r.ok()) return fail(r.status().str());
            if (!send(2, tx_.get(), r.size())) return false;
        }
        return true;
    }

    int upgrade(const muse::Vm& vm) {
        const std::string r = "GET /v1/noise?vm_id=" + muse::urlEscape(vm.id) + " HTTP/1.1\r\nHost: " + kHost + "\r\nAuthorization: Bearer " + vm.token +
                              "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
                              "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n\r\n";
        if (!write(reinterpret_cast<const uint8_t*>(r.data()), r.size())) return 0;
        const int64_t end = nowMs() + 15000;
        while (!cancel_ && nowMs() < end) {
            const std::string head(reinterpret_cast<char*>(rx_.get()), std::min<size_t>(have_, 16 * 1024));
            if (const size_t stop = head.find("\r\n\r\n"); stop != std::string::npos) {
                drop(stop + 4);
                return muse::httpStatus(head);
            }
            if (head.size() >= 16 * 1024) return muse::httpStatus(head) == 101 ? 0 : muse::httpStatus(head);
            if (!fill()) return muse::httpStatus(head) == 101 ? 0 : muse::httpStatus(head);
        }
        return 0;
    }

    bool handshake() {
        const auto one = session_->WriteHandshakeMessage1(ByteSpan(tx_.get(), kFrame));
        if (!one.ok() || !send(2, tx_.get(), one.size())) return fail("handshake 1");
        const int64_t end = nowMs() + 20000;
        while (!cancel_ && nowMs() < end) {
            muse::WsFrame f;
            const muse::WsParse p = muse::wsParse(rx_.get(), have_, kFrame, f);
            if (p == muse::WsParse::NeedMore) {
                if (!fill()) return false;
                continue;
            }
            if (p == muse::WsParse::Bad || f.opcode == 8 || (f.opcode < 8 && (f.opcode != 2 || !f.final))) return fail("handshake reply");
            uint8_t* payload = rx_.get() + f.header;
            if (f.opcode == 9 && !send(10, payload, f.size)) return false;
            if (f.opcode == 2) {
                size_t extra = 0;
                const auto two = session_->ReadHandshakeMessage2(ConstByteSpan(payload, f.size), ByteSpan(plain_.get(), kScratch), extra);
                if (!two.ok()) return fail(two.str());
                drop(f.header + f.size);
                const auto three = session_->WriteHandshakeMessage3(ConstByteSpan(), ByteSpan(tx_.get(), kFrame));
                return three.ok() && send(2, tx_.get(), three.size()) && session_->isEstablished();
            }
            drop(f.header + f.size);
        }
        return fail("handshake timed out");
    }

    const std::atomic<bool>& cancel_;
    PsaCryptoBackend crypto_;
    std::unique_ptr<ClientSession> session_;
    esp_tls_t* tls_ = nullptr;
    int socket_ = -1;
    size_t have_ = 0;
    Buffer rx_, tx_, plain_, joined_, service_, envelope_;
};

// Finds the account's Muse, renewing the sign-in if it has expired.
std::string findVm(muse::Tokens& tokens, muse::Vm& vm, bool& pairAgain, const std::atomic<bool>& cancel, std::atomic<bool>& saving) {
    std::string reply;
    int status = http("/fetch_vms", "Bearer " + tokens.access, nullptr, reply);
    if (status == 401) {
        // The old sign-in stops working once a new one is issued, so this must not be cut off halfway.
        saving = true;
        if (cancel) {
            saving = false;
            return "Cancelled.";
        }
        const std::string body = muse::refreshBody(tokens.node, settings::museToken());
        status = http("/device_token/refresh", muse::refreshHeader(tokens.refresh), &body, reply);
        const bool fresh = status == 200 && muse::parseTokens(reply, tokens);
        const bool saved = fresh && settings::saveMuse(tokens);
        saving = false;
        pairAgain = status == 401;
        if (pairAgain) return kPairAgain;
        if (!fresh) return kOffline;
        if (!saved) return "inkpad couldn't save its new sign-in. You may need to connect again.";
        status = http("/fetch_vms", "Bearer " + tokens.access, nullptr, reply);
        pairAgain = status == 401;
        if (pairAgain) return kPairAgain;
    }
    if (status != 200) return status ? "Muse couldn't look up your account (code " + std::to_string(status) + ")." : kOffline;
    switch (muse::parseVmList(reply, vm)) {
        case muse::VmList::Ok: return "";
        case muse::VmList::Empty: return "Your account has no active Muse. Open the Muse app, then try again.";
        case muse::VmList::Bad: break;
    }
    return "Muse sent an answer inkpad doesn't understand.";
}

musetest::Answer converse(const std::string& message, const std::atomic<bool>& cancel, std::atomic<bool>& saving, musetest::Note note, Memory& memory) {
    musetest::Answer a;
    muse::Tokens tokens;
    if (!settings::loadMuse(tokens)) {
        a.error = kPairAgain;
        a.pairAgain = true;
        return a;
    }
    muse::Vm vm;
    note(MusePhase::Saving, "Finding your Muse…");
    memory.stage("account");
    a.error = findVm(tokens, vm, a.pairAgain, cancel, saving);
    if (!a.error.empty() || cancel) return a;

    note(MusePhase::Saving, "Opening a secure connection…");
    memory.stage("connect");
    auto link = std::make_unique<Link>(cancel);
    bool refused = false;
    a.error = link->connect(vm, refused);
    if (!a.error.empty() || cancel) return a;

    const std::string registerId = randomId();
    muse::Control control(registerId);
    muse::Turn turn;
    bool registered = false, rejected = false, unpaired = false, lost = false, acked = false;
    int eventsStatus = 0, chatStatus = 0;
    std::string chatReply;
    const auto now = [] { return static_cast<uint32_t>(nowMs()); };

    const Link::Handler handler = [&](const ServiceFrameView& f) {
        if (f.kind == ServiceFrameKind::Reset) {
            ESP_LOGW(TAG, "stream %lld was reset", static_cast<long long>(f.stream_id));
            lost = true;
            return;
        }
        const bool head = f.kind == ServiceFrameKind::Response;
        if (!head && f.kind != ServiceFrameKind::BodyChunk) return;
        const ConstByteSpan data = head ? f.response.body : f.body_chunk.data;
        memory.event(data.size());
        const bool end = head ? f.response.end_body : f.body_chunk.end_body;
        const int status = head ? static_cast<int>(f.response.status) : 0;
        if (f.stream_id == kControl) {
            if (head && (status < 200 || status > 299)) {
                ESP_LOGW(TAG, "control: HTTP %d", status);
                rejected = true;
                return;
            }
            std::vector<muse::Control::Item> items;
            if (!control.feed(data.data(), data.size(), items) || end) lost = true;
            for (const auto& i : items) {
                if (i.event == muse::Control::Event::Registered) registered = true;
                if (i.event == muse::Control::Event::Rejected) rejected = true;
                if (i.event == muse::Control::Event::Unpaired) unpaired = true;
                if (i.event == muse::Control::Event::Invoke && !link->control(muse::refuseMessage(i.id))) lost = true;
            }
        } else if (f.stream_id == kEvents) {
            if (head) eventsStatus = status;
            if (eventsStatus >= 200 && eventsStatus < 300 && (!turn.feed(data.data(), data.size(), now()) || end)) lost = true;
        } else if (f.stream_id == kChat) {
            if (head) chatStatus = status;
            if (chatReply.size() + data.size() > kMaxReply) lost = true;
            else chatReply.append(reinterpret_cast<const char*>(data.data()), data.size());
            if (end && !lost) {
                ESP_LOGI(TAG, "message sent: HTTP %d", chatStatus);
                if (chatStatus < 200 || chatStatus > 299 || !turn.acknowledge(chatReply, now())) rejected = true;
                else acked = true;
            }
        }
    };
    const auto broken = [&] { return lost || rejected || unpaired; };
    const auto wait = [&](int64_t ms, const std::function<bool()>& ready) {
        if (!link->run(ms, [&] { return ready() || broken(); }, handler)) lost = true;
        return ready() && !broken();
    };
    const auto why = [&](const char* otherwise) -> std::string {
        a.pairAgain = unpaired;
        return unpaired ? kPairAgain : otherwise;
    };

    memory.stage("register");
    if (!link->request(ServiceType::Gadget, kControl, "/api/gadget/control", "", false) ||
        !link->control(muse::registerMessage(registerId, tokens.node, esp_app_get_description()->version)) ||
        !wait(20000, [&] { return registered; })) {
        a.error = why(rejected ? "Muse didn't accept inkpad as a device." : "Muse didn't answer while connecting. Try again.");
        return a;
    }
    memory.stage("open chat");
    // Listen first, so that no part of the answer is missed.
    if (!link->request(ServiceType::Daemon, kEvents, "/chat/subscribe", "{}", true) ||
        !wait(20000, [&] { return eventsStatus != 0; }) || eventsStatus < 200 || eventsStatus > 299) {
        a.error = why("Muse didn't open the chat. Try again.");
        return a;
    }
    memory.stage("answer");
    note(MusePhase::Testing, "Message sent. Waiting for the answer…");
    if (!link->request(ServiceType::Daemon, kChat, "/chat/stream", muse::chatBody(tokens.node, message), true) ||
        !wait(60000, [&] { return acked; })) {
        a.error = why("Muse didn't confirm the message. It may still show in your Muse chat.");
        return a;
    }
    const bool answered = wait(120000, [&] { return turn.complete(now()) || turn.unanswered(now()); });
    a.text = turn.text();
    if (!answered || a.text.empty()) {
        a.error = why(lost ? "The connection dropped while Muse was answering. The answer should be in your Muse chat."
                           : "Muse didn't answer in time. Check your Muse chat on your phone, then try again.");
    }
    return a;
}
}  // namespace

musetest::Answer musetest::ask(const std::string& message, const std::atomic<bool>& cancel, std::atomic<bool>& saving, Note note) {
    int low = 0;
    Answer a;
    {
        Memory memory(low);
        a = converse(message, cancel, saving, note, memory);
    }
    a.freeLowKb = low;
    return a;
}
