#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "core/app.h"

// Answers App's requests: opens books and lays out one section at a time. Slow, so not for the screen task.
class Reader {
public:
    using Files = std::function<std::unique_ptr<books::Source>(const std::string& path)>;
    explicit Reader(Files files) : files_(std::move(files)) {}
    Reading open(const App::BookRequest& r, const std::string& path, int size);
    bool ahead() const { return next_ >= 0; }
    void prepare();  // lays out the section after the one opened last, so turning the page is quick

private:
    std::shared_ptr<const BookPart> part(int section, int size);
    Files files_;
    std::string path_;
    std::shared_ptr<const books::Book> book_;
    std::vector<std::shared_ptr<const BookPart>> made_;  // used last at the end
    int next_ = -1, size_ = 0;
};
