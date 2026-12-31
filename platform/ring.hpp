// Copyright (c) 2026 Jiraiya43
// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Items first in, first out, in one block that grows when it must and never shrinks: taking them out neither allocates
// nor frees, so that a real-time thread never waits there for malloc's locks, which any other thread may hold.
#ifndef ENTRY_AAD_PLATFORM_RING_HPP
#define ENTRY_AAD_PLATFORM_RING_HPP

#include <stddef.h>

#include <algorithm>
#include <vector>

namespace evo {

// T: a plain value. Not thread-safe.
template <typename T>
class Ring {
public:
    Ring() : first_(0), count_(0) {}
    size_t size() const { return count_; }
    bool empty() const { return !count_; }
    void clear() { first_ = count_ = 0; }
    // The oldest and the newest: not on an empty ring.
    T& front() { return room_[first_]; }
    const T& front() const { return room_[first_]; }
    const T& back() const { return room_[at(count_ - 1)]; }
    void append(const T* items, size_t n) {
        grow(n);
        const size_t end = at(count_), part = std::min(n, room_.size() - end);
        std::copy(items, items + part, room_.begin() + static_cast<long>(end));
        std::copy(items + part, items + n, room_.begin());
        count_ += n;
    }
    // n times the same item.
    void append(size_t n, const T& item) {
        grow(n);
        const size_t end = at(count_), part = std::min(n, room_.size() - end);
        std::fill_n(room_.begin() + static_cast<long>(end), part, item);
        std::fill_n(room_.begin(), n - part, item);
        count_ += n;
    }
    // The n oldest (size() at most), left in the ring; then dropped from it.
    void copy(T* out, size_t n) const {
        const size_t part = std::min(n, room_.size() - first_);
        std::copy(room_.begin() + static_cast<long>(first_), room_.begin() + static_cast<long>(first_ + part), out);
        std::copy(room_.begin(), room_.begin() + static_cast<long>(n - part), out + part);
    }
    void drop(size_t n) {
        first_ = at(n);
        count_ -= n;
    }

private:
    static const size_t kLeast = 64;
    size_t at(size_t i) const { return room_.empty() ? 0 : (first_ + i) % room_.size(); }
    void grow(size_t n) {
        if (count_ + n <= room_.size()) {
            return;
        }
        std::vector<T> bigger(std::max(std::max(room_.size() * 2, count_ + n), static_cast<size_t>(kLeast)));
        if (count_) {
            copy(bigger.data(), count_);
        }
        room_.swap(bigger);
        first_ = 0;
    }

    std::vector<T> room_;
    size_t first_, count_;
};

}  // namespace evo

#endif  // ENTRY_AAD_PLATFORM_RING_HPP
