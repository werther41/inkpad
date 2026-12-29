// The Add books page: a small web server on the home Wi-Fi, only while that screen is open.
#include <atomic>
#include <cstdio>
#include "board/board.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "services.h"

extern const char kPage[] asm("_binary_books_html_start");
extern const char kPageEnd[] asm("_binary_books_html_end");

namespace {
constexpr const char* TAG = "books";
constexpr const char *kFolder = "/sd/books", *kUpload = "/sd/books/.upload";
std::recursive_mutex s_mutex;  // open and close can come from two tasks
httpd_handle_t s_server;
std::unique_ptr<BookWeb> s_web;
std::string s_code;
std::atomic<Adding::Phase> s_phase{Adding::Off};
std::atomic<bool> s_closing{false}, s_used{false};

class Card : public BookWeb::Card {
public:
    std::shared_ptr<const books::Shelf> shelf() override { return work::view().shelf; }
    int64_t freeBytes() override {
        int total, free;
        return sd::mount() && sd::space(&total, &free) ? static_cast<int64_t>(free) * 1024 * 1024 : -1;
    }
    bool names(std::vector<std::string>& out) override {
        std::vector<std::pair<std::string, int64_t>> files;
        if (!sd::list(kFolder, files)) return false;
        for (auto& [name, bytes] : files) out.push_back(std::move(name));
        return true;
    }
    bool begin() override { return sd::remove(kUpload); }
    bool append(const void* data, size_t size) override { return sd::appendData(kUpload, data, size); }
    bool finish(const std::string& name) override { return sd::rename(kUpload, std::string(kFolder) + "/" + name); }
    void discard() override { sd::remove(kUpload); }
    bool remove(const std::string& path) override { return sd::remove(std::string(kFolder) + "/" + path); }
    void changed(int64_t id) override {
        const int before = work::bookChanged(id);
        for (int i = 0; i < 160 && work::view().bookChanges == before && !s_closing; i++) vTaskDelay(pdMS_TO_TICKS(50));
    }
} s_card;

esp_err_t page(httpd_req_t* r) {
    s_used = true;
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'");
    return httpd_resp_send(r, kPage, kPageEnd - kPage - 1);  // without the zero at the end
}

esp_err_t api(httpd_req_t* r) {
    s_used = true;
    BookWeb::Request q;
    q.method = r->method == HTTP_PUT ? "PUT" : r->method == HTTP_DELETE ? "DELETE" : "GET";
    const std::string uri = r->uri;
    q.path = uri.substr(0, uri.find('?'));
    if (const size_t at = uri.find('?'); at != std::string::npos) q.query = uri.substr(at + 1);
    char code[16] = {};
    if (httpd_req_get_hdr_value_str(r, "X-Code", code, sizeof code) == ESP_OK) q.code = code;
    q.length = static_cast<int64_t>(r->content_len);
    int64_t left = q.length;
    q.read = [&](char* to, size_t n) {
        for (int tries = 0; tries < 10 && !s_closing; tries++) {  // 2 seconds each
            const int got = httpd_req_recv(r, to, n);
            if (got == HTTPD_SOCK_ERR_TIMEOUT) continue;
            if (got > 0) left -= got, s_used = true;
            return got;
        }
        return 0;
    };
    const int64_t start = esp_timer_get_time();
    const BookWeb::Answer a = s_web->handle(q);
    if (q.method == "PUT")
        ESP_LOGI(TAG, "upload: %d, %lld KB in %lld ms", a.status, (q.length - left) / 1024, (esp_timer_get_time() - start) / 1000);
    char status[16];
    snprintf(status, sizeof status, "%d inkpad", a.status);
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_send(r, a.json.data(), a.json.size());
    return left > 0 ? ESP_FAIL : err;  // closes the connection rather than reading a rejected book to its end
}
}  // namespace

void bookpage::opening() { s_phase = Adding::Opening; }

bool bookpage::open() {
    std::lock_guard lock(s_mutex);
    close();
    s_closing = false;
    sd::remove(kUpload);  // from an upload that the power cut short
    char code[8];
    snprintf(code, sizeof code, "%06lu", static_cast<unsigned long>(esp_random() % 1000000));
    s_code = code;
    s_web = std::make_unique<BookWeb>(s_card, s_code, [] { post(Msg::Changed); });
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.max_open_sockets = 3;  // syncing goes on meanwhile and needs some too
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 2;  // closing waits for this
    bool ok = httpd_start(&s_server, &cfg) == ESP_OK;
    if (!ok) s_server = nullptr;
    const auto on = [&](const char* uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t*)) {
        httpd_uri_t u = {};
        u.uri = uri, u.method = method, u.handler = handler;
        ok = ok && httpd_register_uri_handler(s_server, &u) == ESP_OK;
    };
    on("/", HTTP_GET, page);
    on("/books", HTTP_GET, api);
    on("/books", HTTP_PUT, api);
    on("/books", HTTP_DELETE, api);
    on("/check", HTTP_GET, api);
    if (!ok) close();
    else net::fast(true);
    s_phase = ok ? Adding::Open : Adding::Failed;
    ESP_LOGI(TAG, "page %s", ok ? "open" : "couldn't start");
    post(Msg::Changed);
    return ok;
}

void bookpage::close() {
    s_closing = true;  // ends an upload within 2 seconds
    std::lock_guard lock(s_mutex);
    if (s_server) {
        httpd_stop(s_server);
        net::fast(false);
        ESP_LOGI(TAG, "page closed");
    }
    s_server = nullptr;
    s_web.reset();
    s_phase = Adding::Off;
}

bool bookpage::used() { return s_used.exchange(false); }

Adding bookpage::snapshot() {
    Adding a;
    a.phase = s_phase;
    if (a.phase != Adding::Open) return a;
    const std::unique_lock lock(s_mutex, std::try_to_lock);  // closing can take seconds, and the screen must not wait
    if (!lock || !s_web) return a.phase = Adding::Opening, a;
    a.code = s_code;
    a.web = s_web->state();
    return a;
}
