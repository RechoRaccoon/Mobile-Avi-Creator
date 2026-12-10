// Undo and redo for every editing tool. Each step knows how to undo and redo itself.
#pragma once

#include <cstddef>
#include <functional>
#include <utility>
#include <vector>

namespace avi {

class History {
public:
    struct Step {
        std::function<void()> undo;
        std::function<void()> redo;
        size_t bytes = 0;  // memory the step holds, so old steps go first when memory runs short
    };

    void push(Step step) {
        undone_.clear();
        done_.push_back(std::move(step));
        trim();
    }

    bool undo() {
        if (done_.empty()) return false;
        Step s = std::move(done_.back());
        done_.pop_back();
        if (s.undo) s.undo();
        undone_.push_back(std::move(s));
        return true;
    }

    bool redo() {
        if (undone_.empty()) return false;
        Step s = std::move(undone_.back());
        undone_.pop_back();
        if (s.redo) s.redo();
        done_.push_back(std::move(s));
        return true;
    }

    void clear() {
        done_.clear();
        undone_.clear();
    }

    bool canUndo() const { return !done_.empty(); }
    bool canRedo() const { return !undone_.empty(); }

private:
    static constexpr size_t kMaxSteps = 100;
    static constexpr size_t kMaxBytes = size_t(256) << 20;

    void trim() {
        size_t total = 0;
        for (const Step& s : done_) total += s.bytes;
        size_t drop = 0;
        while (drop + 1 < done_.size() && (done_.size() - drop > kMaxSteps || total > kMaxBytes)) {
            total -= done_[drop].bytes;
            drop++;
        }
        if (drop) done_.erase(done_.begin(), done_.begin() + long(drop));
    }

    std::vector<Step> done_;
    std::vector<Step> undone_;
};

// The app's one history, shared by every tool. UI thread.
inline History& history() {
    static History h;
    return h;
}

}  // namespace avi
