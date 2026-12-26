#pragma once
#include <cerrno>
#include <cstdlib>
#include "esp_err.h"
#include "lwip/sockets.h"
#define ESP_TLS_ERR_SSL_WANT_READ -0x6900
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x6880
struct esp_tls_t { int fd = -1; };
struct esp_tls_cfg_t { esp_err_t (*crt_bundle_attach)(void*); int timeout_ms; };
inline int shimConnect(const char* port) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_port = htons(atoi(getenv(port)));
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (!connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a)) return fd;
    close(fd);
    return -1;
}
inline esp_tls_t* esp_tls_init() { return new esp_tls_t; }
inline int esp_tls_conn_new_sync(const char*, int, int, const esp_tls_cfg_t*, esp_tls_t* t) { return (t->fd = shimConnect("WS_PORT")) >= 0 ? 1 : -1; }
inline esp_err_t esp_tls_get_conn_sockfd(esp_tls_t* t, int* fd) { *fd = t->fd; return ESP_OK; }
inline ssize_t esp_tls_conn_read(esp_tls_t* t, void* p, size_t n) {
    // Odd sizes, so that messages arrive split in awkward places.
    const ssize_t r = read(t->fd, p, n < 7 ? n : 1 + arc4random_uniform(n < 5000 ? n : 5000));
    return r < 0 ? (errno == EAGAIN ? ESP_TLS_ERR_SSL_WANT_READ : -1) : r;
}
inline ssize_t esp_tls_conn_write(esp_tls_t* t, const void* p, size_t n) {
    const ssize_t r = write(t->fd, p, 1 + arc4random_uniform(n));
    return r < 0 ? (errno == EAGAIN ? ESP_TLS_ERR_SSL_WANT_WRITE : -1) : r;
}
inline int esp_tls_conn_destroy(esp_tls_t* t) { if (t->fd >= 0) close(t->fd); delete t; return 0; }
