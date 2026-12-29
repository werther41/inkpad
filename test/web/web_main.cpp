// The Add books page on a Mac: the real page and the real rules, with a folder in place of the SD card.
// web PORT FOLDER PAGE [FREE_MB]. The code is 123456. Used by run.py, and for trying the page in a browser.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "books/book.h"
#include "core/book_web.h"

namespace fs = std::filesystem;

namespace {
class File : public books::Source {
public:
    explicit File(const fs::path& p) : in_(p, std::ios::binary), size_(static_cast<int64_t>(fs::file_size(p))) {}
    int64_t size() override { return size_; }
    size_t read(size_t at, void* to, size_t n) override {
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(at));
        in_.read(static_cast<char*>(to), static_cast<std::streamsize>(n));
        return static_cast<size_t>(in_.gcount());
    }

private:
    std::ifstream in_;
    int64_t size_;
};

class Folder : public BookWeb::Card {
public:
    Folder(fs::path f, int64_t free) : folder_(std::move(f)), free_(free) { changed(0); }
    std::shared_ptr<const books::Shelf> shelf() override { return std::make_shared<books::Shelf>(shelf_); }
    int64_t freeBytes() override { return free_; }
    bool names(std::vector<std::string>& out) override {
        for (const auto& e : fs::directory_iterator(folder_))
            if (e.is_regular_file()) out.push_back(e.path().filename());
        return true;
    }
    bool begin() override { return discard(), true; }
    bool append(const void* d, size_t n) override {
        std::ofstream o(temporary(), std::ios::binary | std::ios::app);
        return o.write(static_cast<const char*>(d), static_cast<std::streamsize>(n)).good();
    }
    bool finish(const std::string& name) override { return fs::rename(temporary(), folder_ / name), true; }
    void discard() override { fs::remove(temporary()); }
    bool remove(const std::string& path) override { return fs::remove(folder_ / path); }
    void changed(int64_t id) override {
        if (auto* e = shelf_.find(id)) e->bytes = -1;
        std::vector<std::pair<std::string, int64_t>> files;
        for (const auto& e : fs::recursive_directory_iterator(folder_))
            if (e.is_regular_file() && e.path().filename().string()[0] != '.') files.push_back({fs::relative(e.path(), folder_), static_cast<int64_t>(e.file_size())});
        shelf_.adopt(files);
        for (auto& e : shelf_.list) {
            if (!e.here || e.known) continue;
            File f(folder_ / e.path);
            std::string title;
            e.error = books::details(f, e.path, title, e.author);
            if (!title.empty()) e.title = title;
            e.known = true;
        }
    }

private:
    fs::path temporary() const { return folder_ / ".upload"; }
    fs::path folder_;
    int64_t free_;
    books::Shelf shelf_;
};

void answer(int fd, int status, const char* type, const std::string& body) {
    const std::string s = "HTTP/1.1 " + std::to_string(status) + " x\r\nContent-Type: " + type + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    for (size_t at = 0; at < s.size();) {
        const ssize_t n = write(fd, s.data() + at, s.size() - at);
        if (n <= 0) return;
        at += static_cast<size_t>(n);
    }
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 4) return fprintf(stderr, "web PORT FOLDER PAGE [FREE_MB]\n"), 2;
    signal(SIGPIPE, SIG_IGN);
    std::ifstream p(argv[3]);
    const std::string page{std::istreambuf_iterator<char>(p), {}};
    Folder folder(argv[2], (argc > 4 ? atoll(argv[4]) : 5000) * 1024 * 1024);
    BookWeb web(folder, "123456", nullptr);
    const int s = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a = {};
    a.sin_family = AF_INET, a.sin_port = htons(static_cast<uint16_t>(atoi(argv[1]))), a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&a), sizeof a) || listen(s, 8)) return perror("listen"), 1;
    printf("ready\n"), fflush(stdout);
    while (true) {
        const int fd = accept(s, nullptr, nullptr);
        if (fd < 0) continue;
        std::string head, rest;
        char b[4096];
        size_t end = std::string::npos;
        while (end == std::string::npos && head.size() < 16384) {
            const ssize_t n = read(fd, b, sizeof b);
            if (n <= 0) break;
            head.append(b, static_cast<size_t>(n));
            end = head.find("\r\n\r\n");
        }
        if (end != std::string::npos) {
            rest = head.substr(end + 4);
            head.resize(end + 2);
            const auto header = [&](const std::string& name) {
                std::string low = head;
                for (char& c : low) c = static_cast<char>(tolower(c));
                const size_t at = low.find("\r\n" + name + ": ");
                return at == std::string::npos ? std::string() : head.substr(at + name.size() + 4, head.find("\r\n", at + 2) - at - name.size() - 4);
            };
            BookWeb::Request q;
            q.method = head.substr(0, head.find(' '));
            const size_t from = q.method.size() + 1;
            const std::string uri = head.substr(from, head.find(' ', from) - from);
            q.path = uri.substr(0, uri.find('?'));
            if (uri.find('?') != std::string::npos) q.query = uri.substr(uri.find('?') + 1);
            q.code = header("x-code");
            q.length = atoll(header("content-length").c_str());
            q.read = [&](char* to, size_t n) {
                if (rest.empty()) return static_cast<int>(read(fd, to, n));
                n = std::min(n, rest.size());
                memcpy(to, rest.data(), n);
                rest.erase(0, n);
                return static_cast<int>(n);
            };
            if (q.path == "/") answer(fd, 200, "text/html; charset=utf-8", page);
            else {
                const auto r = web.handle(q);
                answer(fd, r.status, "application/json", r.json);
            }
        }
        close(fd);
    }
}
