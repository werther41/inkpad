// Talks to Muse over Wi-Fi: account lookup, then an encrypted session inside a WebSocket (Muse's own noise_core does
// the encryption), which stays open while the Muse screen is used. An open session is also what makes Muse list inkpad as a device.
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
#include "voice/wav.h"
#include <xplat/noise/core/ClientSession.h>
#include <xplat/noise/core/PsaCryptoBackend.h>

namespace {
using namespace musegadgets::noise::core;
using namespace musechat;
constexpr const char* TAG = "muse_link";
constexpr const char* kApi = "https://api.muse.ai";
constexpr const char* kHost = "hatch.metaaivm.com";
constexpr size_t kFrame = ClientSession::kMaxOutboundWebSocketPayloadSize;  // the largest in either direction
constexpr size_t kHeadroom = 14, kScratch = 64 * 1024, kJoined = 512 * 1024, kOut = 12 * 1024, kMaxReply = 64 * 1024;
constexpr int64_t kControl = 1, kEvents = 2, kFirstChat = 3;
constexpr int64_t kWakeMs = 4 * 60 * 1000, kPingMs = 30 * 1000, kQuietMs = 5000, kSilentMs = 120 * 1000, kLongestMs = 10 * 60 * 1000;
constexpr const char* kOffline = "Couldn't reach Muse. Check the internet connection and try again.";
constexpr const char* kPairAgain = "Muse no longer accepts this connection. Connect again.";
constexpr const char* kLook = " Look in the Muse app on your phone.";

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
    int64_t heardAt() const { return heardAt_; }  // when anything last arrived

    explicit Link(const std::atomic<bool>& cancel) : cancel_(cancel) {}
    ~Link() {
        session_.reset();
        if (tls_) esp_tls_conn_destroy(tls_);
    }

    // Empty on success. `refused` is set when Muse rejected the credentials rather than the network failing.
    std::string connect(const muse::Vm& vm, int& status) {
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
        if (status = upgrade(vm); status != 101) {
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
        if (service == ServiceType::Daemon) r.headers = Span<const HeaderView>(headers, stream == kEvents ? 4 : 3);  // only the events come as a stream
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

    bool more(int64_t stream, const std::string& data, bool end) {  // the next part of a request's body
        return session_->StartOutboundBodyChunk(ServiceType::Daemon, stream, BodyChunkView{bytes(data), end},
                                                ByteSpan(service_.get(), kOut), ByteSpan(envelope_.get(), kOut)).ok() &&
               flush();
    }

    bool reset(int64_t stream) {
        return session_->StartOutboundReset(ServiceType::Daemon, stream, ResetView{}, ByteSpan(service_.get(), kOut), ByteSpan(envelope_.get(), kOut)).ok() &&
               flush();
    }

    bool ping() { return send(9, nullptr, 0); }

    // Handles what arrives until done() or the time is up. False: the connection is lost.
    bool run(int64_t ms, const std::function<bool()>& done, const Handler& handler) {
        const int64_t end = nowMs() + ms;
        const bool look = ms <= 0;  // only what is here already
        while (!cancel_ && !done() && (look || nowMs() < end)) {
            muse::WsFrame f;
            const muse::WsParse p = muse::wsParse(rx_.get(), have_, kFrame, f);
            if (p == muse::WsParse::Bad) return fail("bad frame");
            if (p == muse::WsParse::NeedMore) {
                const size_t before = have_;
                if (!fill(look ? 0 : 100)) return false;
                if (look && have_ == before) return true;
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

    bool fill(int waitMs = 100) {
        const size_t room = kFrame + kHeadroom - have_;
        if (!room) return fail("frame too large");
        const int n = esp_tls_conn_read(tls_, rx_.get() + have_, room);
        if (n > 0) {
            have_ += n;
            heardAt_ = nowMs();
            return true;
        }
        if (n != ESP_TLS_ERR_SSL_WANT_READ && n != ESP_TLS_ERR_SSL_WANT_WRITE) return fail("read");
        if (!waitMs) return true;
        fd_set set;
        FD_ZERO(&set);
        FD_SET(socket_, &set);
        timeval tv = {0, waitMs * 1000};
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
    int64_t heardAt_ = 0;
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
        case muse::VmList::Ok: ESP_LOGI(TAG, "account: %.300s", vm.about.c_str()); return "";
        case muse::VmList::Empty: return "Your account has no active Muse. Open the Muse app, then try again.";
        case muse::VmList::Bad: break;
    }
    return "Muse sent an answer inkpad doesn't understand.";
}

// Asks for a sleeping Muse to be woken, as the SDK's gadgets do. Until Meta allows it for gadgets the answer is 401 or 403, which says
// nothing about the sign-in. At most every 30 s, and every 10 minutes after a refusal or a limit. Returns whether it was accepted.
bool wake(const muse::Tokens& tokens, const muse::Vm& vm) {
    static int64_t next = 0;
    if (nowMs() < next) return false;
    const std::string body = muse::wakeBody(vm.id);
    std::string reply;
    const int status = http("/vm/wake", "Bearer " + tokens.access, &body, reply);
    next = nowMs() + (status >= 400 && status < 500 ? 10 * 60 : 30) * 1000;
    return status >= 200 && status < 300;
}

// One connection, from looking up the account to hanging up.
class Talk {
public:
    Talk(Host& h, const std::atomic<bool>& cancel, std::atomic<bool>& saving, Memory& memory) : host_(h), cancel_(cancel), saving_(saving), memory_(memory) {}

    End run() {
        if (!settings::loadMuse(tokens_)) return {kPairAgain, true, false, 0};
        host_.phase(MusePhase::Connecting);
        End e;
        e.error = open(e.pairAgain);
        if (e.error.empty() && !cancel_) e.error = enter();
        memory_.stage(nullptr);
        if (e.error.empty() && !cancel_) {
            ESP_LOGI(TAG, "connected");
            if (!link_) return e;
            host_.phase(MusePhase::Online);
            while (host_.stay() && !cancel_ && !broken()) idle();
            e.dropped = lost_;
            if (broken() && !unpaired_) e.error = "The connection to Muse was lost.";
        }
        if (unpaired_) e.error = kPairAgain, e.pairAgain = true;
        if (cancel_) e.error.clear();
        return e;
    }

private:
    bool broken() const { return lost_ || rejected_ || unpaired_; }

    // Muse runs on a computer of its own, which seems to sleep when it isn't used: it answers 502 at first.
    std::string open(bool& pairAgain) {
        const int64_t start = nowMs();
        int64_t awakeAt = start;  // since when it should have answered
        int64_t wokenAt = 0;      // when a request to wake it was accepted
        while (true) {
            muse::Vm vm;
            memory_.stage("account");
            std::string error = findVm(tokens_, vm, pairAgain, cancel_, saving_);
            if (!error.empty() || cancel_) return error;
            memory_.stage("connect");
            int status = 0;
            link_ = std::make_unique<Link>(cancel_);
            error = link_->connect(vm, status);
            if (error.empty() || cancel_) return error;
            link_.reset();
            if (status < 502 || status > 504) return error;
            ESP_LOGI(TAG, "not awake yet: HTTP %d after %d s", status, static_cast<int>((nowMs() - start) / 1000));
            if (wake(tokens_, vm)) wokenAt = nowMs();
            if (cancel_) return "";
            // Asleep, and gadgets may not be allowed to wake it: then only the Muse app does. Keep looking as long as someone waits here.
            if (vm.asleep) awakeAt = nowMs();
            if (nowMs() - awakeAt > kWakeMs) return "Muse isn't answering. Try again later.";
            const bool waking = wokenAt && nowMs() - wokenAt < 60 * 1000;
            host_.phase(MusePhase::Waking, vm.asleep && !waking ? "Muse is asleep. Open the Muse app on your phone to wake it." : "");
            for (const int64_t until = nowMs() + (nowMs() - start < 60 * 1000 ? 5000 : 10000); nowMs() < until; vTaskDelay(pdMS_TO_TICKS(100)))
                if (cancel_ || !host_.stay()) return "";
        }
    }

    // Registers inkpad, then listens to the chat before anything is asked, so that no part of an answer is missed.
    std::string enter() {
        if (!link_) return "";  // nobody is looking any more
        const std::string id = randomId();
        control_ = std::make_unique<muse::Control>(id);
        memory_.stage("register");
        if (!link_->request(ServiceType::Gadget, kControl, "/api/gadget/control", "", false) ||
            !link_->control(muse::registerMessage(id, tokens_.node, esp_app_get_description()->version)) || !wait(20000, [&] { return registered_; }))
            return rejected_ ? "Muse didn't accept inkpad as a device." : "Muse didn't answer while connecting. Try again.";
        if (!link_->control(muse::kHeartbeat)) lost_ = true;
        memory_.stage("open chat");
        if (!link_->request(ServiceType::Daemon, kEvents, "/chat/subscribe", "{}", true) || !wait(20000, [&] { return eventsStatus_ != 0; }) ||
            eventsStatus_ < 200 || eventsStatus_ > 299)
            return "Muse didn't open the chat. Try again.";
        return "";
    }

    void idle() {
        if (!link_) {
            lost_ = true;
            return;
        }
        Question q;
        if (host_.next(q)) {
            // After a pause the connection may be dead without anyone having noticed. Find out before sending anything.
            if (nowMs() - link_->heardAt() > kQuietMs && !alive(5000)) return;
            host_.sending();
            ask(q);
            if (!broken() && !cancel_) host_.phase(MusePhase::Online);
            return;
        }
        if (nowMs() - std::max(link_->heardAt(), pingedAt_) > kPingMs) {
            if (pingedAt_ > link_->heardAt()) lost_ = true;  // the last one wasn't answered either
            else if (pingedAt_ = nowMs(); !link_->ping()) lost_ = true;
        }
        wait(200, [] { return false; });
    }

    bool alive(int64_t ms) {
        const int64_t before = link_->heardAt();
        pingedAt_ = nowMs();
        if (!link_->ping() || !wait(ms, [&] { return link_->heardAt() > before; })) lost_ = true;
        return !broken();
    }

    void ask(const Question& q) {
        host_.phase(MusePhase::Sending);
        turn_.begin();
        acked_ = refused_ = false;
        chatStatus_ = 0;
        chatReply_.clear();
        chat_++;
        const int64_t start = nowMs();
        std::string error, part;
        if (!send(q)) error = cancel_ ? "" : lost_ ? "The connection dropped while sending." : "The recording couldn't be read from the SD card.";
        if (error.empty() && !wait(60000, [&] { return acked_ || refused_; }) && !cancel_)
            error = lost_ ? std::string("The connection dropped. Your message may still have arrived.") + kLook : std::string("Muse didn't confirm your message.") + kLook;
        if (error.empty() && refused_)
            error = chatStatus_ == 413 ? "That was too long for Muse. Try a shorter message." : "Muse didn't take the message (code " + std::to_string(chatStatus_) + ").";
        if (error.empty() && acked_) {
            host_.phase(MusePhase::Thinking);
            const auto now = [] { return static_cast<uint32_t>(nowMs()); };
            std::string heard;
            const auto step = [&] {
                if (turn_.heard() != heard) host_.heard(heard = turn_.heard());
                return turn_.complete(now()) || turn_.unanswered(now()) || (!turn_.busy() && now() - turn_.last() > kSilentMs);
            };
            // It can work for minutes, and says so.
            while (nowMs() - start < kLongestMs && !cancel_ && !broken() && !step()) {
                if (nowMs() - std::max(link_->heardAt(), pingedAt_) > kPingMs && !alive(10000)) break;
                wait(1000, step);
            }
            step();
            const std::string text = turn_.text();
            ESP_LOGI(TAG, "answer: %u bytes after %d s", static_cast<unsigned>(text.size()), static_cast<int>((nowMs() - start) / 1000));
            if (!text.empty() && turn_.complete(now())) {
                turn_.end();
                return host_.answered(text);
            }
            part = text;
            error = lost_ ? std::string("The connection dropped while Muse was answering.") + kLook
                  : turn_.unanswered(now()) ? "Muse finished without an answer." : std::string("Muse didn't answer in time.") + kLook;
        }
        turn_.end();
        if (cancel_) error = std::string("inkpad stopped before the answer came.") + kLook;
        if (unpaired_) error = kPairAgain;
        host_.failed(error, part);
    }

    bool send(const Question& q) {
        if (!q.audio) {
            constexpr size_t kPart = 6000;
            const std::string body = muse::chatBody(tokens_.node, q.text);
            bool ok = link_->request(ServiceType::Daemon, chat_, "/chat/stream", body.substr(0, kPart), body.size() <= kPart);
            for (size_t at = kPart; ok && at < body.size() && !cancel_ && !refused_; at += kPart)
                ok = link_->more(chat_, body.substr(at, kPart), at + kPart >= body.size()) && link_->run(0, [] { return false; }, handler_);
            return ok || (lost_ = true, false);
        }
        std::string before, after;
        muse::voiceBody(tokens_.node, before, after);
        if (!link_->request(ServiceType::Daemon, chat_, "/chat/stream", before, false)) return lost_ = true, false;
        voice::Base64 b;
        const Buffer piece = buffer(6000);
        std::string out;
        for (size_t at = 0; piece && at < q.audio && !cancel_ && !refused_;) {
            const size_t n = q.read(at, piece.get(), std::min<size_t>(6000, q.audio - at));
            if (!n) {
                if (!link_->reset(chat_)) lost_ = true;  // so that Muse doesn't wait for the rest
                return false;
            }
            b.add(piece.get(), n, out);
            at += n;
            if (!link_->more(chat_, out, false)) return lost_ = true, false;
            out.clear();
            if (!link_->run(0, [] { return false; }, handler_)) return lost_ = true, false;
        }
        if (cancel_ || !piece) return false;
        if (refused_) return true;
        b.finish(out);
        return link_->more(chat_, out + after, true) || (lost_ = true, false);
    }

    void receive(const ServiceFrameView& f) {
        if (f.kind == ServiceFrameKind::Reset) {
            ESP_LOGW(TAG, "stream %lld was reset", static_cast<long long>(f.stream_id));
            if (f.stream_id == chat_ && !acked_) refused_ = true;
            else if (f.stream_id <= kEvents) lost_ = true;
            return;
        }
        const bool head = f.kind == ServiceFrameKind::Response;
        if (!head && f.kind != ServiceFrameKind::BodyChunk) return;
        const ConstByteSpan data = head ? f.response.body : f.body_chunk.data;
        memory_.event(data.size());
        const bool end = head ? f.response.end_body : f.body_chunk.end_body;
        const int status = head ? static_cast<int>(f.response.status) : 0;
        const auto now = static_cast<uint32_t>(nowMs());
        if (f.stream_id == kControl) {
            if (head && (status < 200 || status > 299)) {
                ESP_LOGW(TAG, "control: HTTP %d", status);
                rejected_ = true;
                return;
            }
            std::vector<muse::Control::Item> items;
            if (!control_->feed(data.data(), data.size(), items) || end) lost_ = true;
            for (const auto& i : items) {
                if (i.event == muse::Control::Event::Registered) {
                    registered_ = true;
                    ESP_LOGI(TAG, "registered as %s, status '%.20s'", tokens_.node.c_str(), i.what.c_str());
                }
                if (i.event == muse::Control::Event::Rejected) rejected_ = true;
                if (i.event == muse::Control::Event::Unpaired) unpaired_ = true;
                if (i.event == muse::Control::Event::Invoke) asked_.push_back(i);
            }
        } else if (f.stream_id == kEvents) {
            if (head) eventsStatus_ = status;
            if (eventsStatus_ >= 200 && eventsStatus_ < 300 && (!turn_.feed(data.data(), data.size(), now) || end)) lost_ = true;
        } else if (f.stream_id == chat_ && !acked_) {
            if (head) chatStatus_ = status;
            if (chatReply_.size() + data.size() > kMaxReply) lost_ = true;
            else chatReply_.append(reinterpret_cast<const char*>(data.data()), data.size());
            if (end && !lost_) {
                ESP_LOGI(TAG, "message sent: HTTP %d", chatStatus_);
                if (chatStatus_ < 200 || chatStatus_ > 299 || !turn_.acknowledge(chatReply_, now)) refused_ = true;
                else acked_ = true;
            }
        }
    }

    // Handles what arrives until ready() or the time is up.
    bool wait(int64_t ms, const std::function<bool()>& ready) {
        const int64_t end = nowMs() + ms;
        do {
            if (!link_->run(end - nowMs(), [&] { return ready() || broken() || !asked_.empty(); }, handler_)) lost_ = true;
            while (!asked_.empty() && !lost_) {  // not from inside receive(): a frame may be half written there
                ESP_LOGI(TAG, "Muse asked for %.40s", asked_.back().what.c_str());
                if (!link_->control(muse::invokeAnswer(asked_.back().id, asked_.back().what, host_.health()))) lost_ = true;
                asked_.pop_back();
            }
        } while (!cancel_ && !broken() && !ready() && nowMs() < end);
        return ready() && !broken();
    }

    Host& host_;
    const std::atomic<bool>& cancel_;
    std::atomic<bool>& saving_;
    Memory& memory_;
    muse::Tokens tokens_;
    std::unique_ptr<Link> link_;
    std::unique_ptr<muse::Control> control_;
    muse::Turn turn_;
    const Link::Handler handler_ = [this](const ServiceFrameView& f) { receive(f); };
    std::vector<muse::Control::Item> asked_;
    bool registered_ = false, rejected_ = false, unpaired_ = false, lost_ = false, acked_ = false, refused_ = false;
    int eventsStatus_ = 0, chatStatus_ = 0;
    int64_t chat_ = kFirstChat - 1, pingedAt_ = 0;
    std::string chatReply_;
};
}  // namespace

End musechat::serve(Host& host, const std::atomic<bool>& cancel, std::atomic<bool>& saving) {
    int low = 0;
    End e;
    {
        Memory memory(low);
        e = Talk(host, cancel, saving, memory).run();
    }
    e.freeLowKb = low;
    return e;
}
