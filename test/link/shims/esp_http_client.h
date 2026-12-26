#pragma once
#include <string>
#include "esp_tls.h"
enum { HTTP_METHOD_GET, HTTP_METHOD_POST };
struct esp_http_client_config_t {
    const char* url; int method; int timeout_ms; int buffer_size, buffer_size_tx;
    esp_err_t (*crt_bundle_attach)(void*); bool disable_auto_redirect;
};
struct ShimHttp { std::string path, headers, in; int method = 0, fd = -1, status = 0; size_t want = 0; };
using esp_http_client_handle_t = ShimHttp*;
inline ShimHttp* esp_http_client_init(const esp_http_client_config_t* c) {
    auto* h = new ShimHttp;
    const std::string u = c->url;
    h->path = u.substr(u.find('/', 8));
    h->method = c->method;
    return h;
}
inline esp_err_t esp_http_client_set_header(ShimHttp* h, const char* k, const char* v) { h->headers += std::string(k) + ": " + v + "\r\n"; return ESP_OK; }
inline int esp_http_client_write(ShimHttp* h, const char* p, int n) { return write(h->fd, p, n); }
inline esp_err_t esp_http_client_open(ShimHttp* h, int n) {
    if ((h->fd = shimConnect("API_PORT")) < 0) return ESP_FAIL;
    const std::string r = std::string(h->method ? "POST " : "GET ") + h->path + " HTTP/1.1\r\n" + h->headers + "Content-Length: " + std::to_string(n) + "\r\n\r\n";
    return write(h->fd, r.data(), r.size()) == static_cast<ssize_t>(r.size()) ? ESP_OK : ESP_FAIL;
}
inline int esp_http_client_fetch_headers(ShimHttp* h) {
    char c;
    while (h->in.find("\r\n\r\n") == std::string::npos) {
        if (read(h->fd, &c, 1) != 1) return -1;
        h->in += c;
    }
    h->status = atoi(h->in.c_str() + 9);
    return h->want = atoi(h->in.c_str() + h->in.find("Content-Length: ") + 16);
}
inline int esp_http_client_get_status_code(ShimHttp* h) { return h->status; }
inline int esp_http_client_read(ShimHttp* h, char* p, int n) {
    const int r = read(h->fd, p, n);
    if (r > 0) h->want -= r;
    return r;
}
inline bool esp_http_client_is_complete_data_received(ShimHttp* h) { return !h->want; }
inline void esp_http_client_cleanup(ShimHttp* h) { if (h->fd >= 0) close(h->fd); delete h; }
