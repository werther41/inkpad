#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include "core/form.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_random.h"
#include "services.h"

namespace {
constexpr const char* TAG = "portal";
std::recursive_mutex s_mutex;  // open and close can come from two tasks
std::atomic<httpd_handle_t> s_server{nullptr};
std::vector<std::string> s_networks;  // written only while the server is stopped
std::string s_password;
std::atomic<bool> s_saved{false};

constexpr const char* kHead =
    "<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<title>inkpad setup</title><style>body{font:18px system-ui;max-width:26em;margin:2em auto;padding:0 1em}"
    "label{display:block;margin:1em 0 .3em}input,select,button{font:inherit;width:100%;padding:.6em;box-sizing:border-box}"
    "button{margin-top:1.5em;background:#000;color:#fff;border:0}</style><h1>inkpad setup</h1>";

esp_err_t page(httpd_req_t* r) {
    std::string h = kHead;
    h += "<form method=post action=/save><label for=n>Wi-Fi network (2.4 GHz)</label><input id=n name=name list=l maxlength=32 required value=\"" +
         htmlEscape(settings::wifiName()) + "\"><datalist id=l>";
    for (const auto& n : s_networks) h += "<option value=\"" + htmlEscape(n) + "\">";
    h += "</datalist><label for=p>Wi-Fi password</label><input id=p name=pass type=password maxlength=63 autocomplete=off";
    if (!settings::wifiPassword().empty()) h += " placeholder='Leave empty to keep the saved one'";
    h += "><label for=m>Muse gadget token (optional)</label><input id=m name=muse type=password maxlength=96 autocomplete=off placeholder='";
    h += settings::museToken().empty() ? "Starts with mgst_" : "Leave empty to keep the saved one";
    const NotesSettings n = settings::notes();
    const auto field = [&](const char* id, const char* label, const std::string& value, const char* hint, int max) {
        h += std::string("<label for=") + id + ">" + label + "</label><input id=" + id + " name=" + id + " maxlength=" + std::to_string(max) +
             " autocapitalize=off autocorrect=off placeholder='" + hint + "' value=\"" + htmlEscape(value) + "\">";
    };
    h += "'><h2>Notes</h2>";
    field("url", "Fast Note Sync address", n.url, "https://notes.example.com", 200);
    field("vault", "Vault name", n.vault, "Exactly as in Obsidian", 100);
    h += "<label for=token>Notes token</label><input id=token name=token type=password maxlength=1500 autocomplete=off placeholder='";
    h += n.token.empty() ? "From the server&#39;s web page" : "Leave empty to keep the saved one";
    h += "'>";
    field("folders", "Folders to show, with commas between", n.folders, "Empty shows all folders", 500);
    field("todo", "Todo file", n.todoPath, "Lists/Todo.md", 300);
    h += "<h2>Voice notes</h2><label for=key>Gemini API key</label><input id=key name=key type=password maxlength=200 autocomplete=off placeholder='";
    h += settings::geminiKey().empty() ? "From aistudio.google.com" : "Leave empty to keep the saved one";
    h += "'>";
    field("model", "Gemini model", settings::geminiModel(), "gemini-3.5-flash-lite", 80);
    h += "<h2>Other</h2>"
         "<label for=t>Time zone</label><select id=t name=tz>";
    for (int i = 0; i < kTimeZoneCount; i++)
        h += "<option value=" + std::to_string(i) + (i == settings::timeZone() ? " selected>" : ">") + kTimeZones[i].name;
    h += "</select><button>Save</button></form>";
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, h.data(), h.size());
}

esp_err_t message(httpd_req_t* r, const char* status, const char* text) {
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    const std::string h = std::string(kHead) + "<p>" + text;
    return httpd_resp_send(r, h.data(), h.size());
}

esp_err_t save(httpd_req_t* r) {
    constexpr size_t kMax = 8192;  // percent-encoding can triple the length
    if (r->content_len == 0 || r->content_len > kMax) return message(r, "400 Bad Request", "That didn't look right. Go back and try again.");
    std::string body(r->content_len, '\0');
    for (size_t got = 0; got < body.size();) {
        const int n = httpd_req_recv(r, body.data() + got, body.size() - got);
        if (n <= 0) return ESP_FAIL;
        got += n;
    }
    std::string name, pass, tz, gadget;
    if (!formField(body, "name", name) || !formField(body, "pass", pass) || !formField(body, "tz", tz) || name.empty() || name.size() > 32)
        return message(r, "400 Bad Request", "Enter the Wi-Fi network name. Go back and try again.");
    if (!pass.empty() && (pass.size() < 8 || pass.size() > 63))
        return message(r, "400 Bad Request", "Wi-Fi passwords have 8 to 63 characters. Go back and try again.");
    const auto trimmed = [&](const char* field) {
        std::string v;
        formField(body, field, v);
        while (!v.empty() && isspace(static_cast<unsigned char>(v.back()))) v.pop_back();
        while (!v.empty() && isspace(static_cast<unsigned char>(v.front()))) v.erase(0, 1);
        return v;
    };
    gadget = trimmed("muse");
    const NotesSettings old = settings::notes();
    NotesSettings n = {trimmed("url"), trimmed("vault"), trimmed("token"), trimmed("folders"), trimmed("todo")};
    while (!n.url.empty() && n.url.back() == '/') n.url.pop_back();
    if (!n.url.empty() && n.url.find("://") == std::string::npos) n.url = "https://" + n.url;
    if (!n.url.empty() && (n.url.compare(0, 8, "https://") != 0 || n.url.size() < 11 || n.url.find_first_of(" ?#\"'<>@") != std::string::npos))
        return message(r, "400 Bad Request", "The notes address must start with https://. Go back and try again.");
    // Never send a saved token to an address it wasn't meant for.
    if (n.token.empty() && n.url == old.url) n.token = old.token;
    if (!n.url.empty() && (n.vault.empty() || n.token.empty()))
        return message(r, "400 Bad Request", "Notes need an address, a vault name and a token. A new address needs its token again. Go back and try again.");
    for (unsigned char c : n.token)
        if (c <= ' ' || c > 126) return message(r, "400 Bad Request", "That notes token doesn't look right. Go back and paste it again.");
    if (!n.todoPath.empty() && !notes::isMarkdown(n.todoPath)) n.todoPath += ".md";
    while (!n.todoPath.empty() && n.todoPath.front() == '/') n.todoPath.erase(0, 1);
    std::string key = trimmed("key"), model = trimmed("model");
    if (key.empty()) key = settings::geminiKey();
    for (unsigned char c : key + model)
        if (c <= ' ' || c > 126) return message(r, "400 Bad Request", "The Gemini key or model has a space or odd character in it. Go back and try again.");
    if (!gadget.empty() && !muse::validGadgetToken(gadget))
        return message(r, "400 Bad Request", "That Muse gadget token doesn't look right. It starts with mgst_. Go back and try again.");
    if (pass.empty() && name == settings::wifiName()) pass = settings::wifiPassword();
    if (!gadget.empty() && !settings::saveMuseToken(gadget))
        return message(r, "500 Internal Server Error", "inkpad couldn't save that. Go back and try again.");
    if (!settings::saveGemini(key, model)) return message(r, "500 Internal Server Error", "inkpad couldn't save that. Go back and try again.");
    if (!settings::saveNotes(n)) return message(r, "500 Internal Server Error", "inkpad couldn't save that. Go back and try again.");
    if (!settings::saveWifi(name, pass)) return message(r, "500 Internal Server Error", "inkpad couldn't save that. Go back and try again.");
    settings::saveTimeZone(atoi(tz.c_str()));
    const esp_err_t err = message(r, "200 OK", "Saved. inkpad is connecting now. Check its screen for the result.");
    s_saved = true;
    post(Msg::Changed);
    return err;
}
}  // namespace

bool portal::open() {
    std::lock_guard lock(s_mutex);
    close();
    s_saved = false;
    s_networks = net::scan();
    char pass[9];
    snprintf(pass, sizeof pass, "%08lu", static_cast<unsigned long>(esp_random() % 100000000));
    s_password = pass;
    if (!net::startAccessPoint(kName, s_password)) return false;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    httpd_handle_t server = nullptr;
    if (httpd_start(&server, &cfg) != ESP_OK) {
        net::stop();
        return false;
    }
    s_server = server;
    httpd_uri_t get = {}, post = {};
    get.uri = "/", get.method = HTTP_GET, get.handler = page;
    post.uri = "/save", post.method = HTTP_POST, post.handler = save;
    if (httpd_register_uri_handler(s_server, &get) != ESP_OK || httpd_register_uri_handler(s_server, &post) != ESP_OK) {
        close();
        return false;
    }
    ESP_LOGI(TAG, "open");
    return true;
}

void portal::close() {
    std::lock_guard lock(s_mutex);
    if (!s_server) return;
    httpd_stop(s_server);
    s_server = nullptr;
    net::stop();
}

bool portal::isOpen() { return s_server; }
bool portal::saved() { return s_saved.exchange(false); }
std::string portal::password() { return s_password; }
