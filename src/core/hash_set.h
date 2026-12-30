// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <cstddef>
#include <vector>

namespace rbx {

class HashSet {
public:
    bool insert(size_t hash) {
        if (!hash) return hasZero_ ? false : (hasZero_ = true, ++size_, true);
        if ((size_ + 1) * 2 > slots_.size()) grow();
        size_t& slot = place(hash);
        if (slot) return false;
        slot = hash;
        ++size_;
        return true;
    }
    size_t count(size_t hash) const {
        if (!hash) return hasZero_;
        return !slots_.empty() && const_cast<HashSet*>(this)->place(hash) != 0;
    }
    size_t size() const { return size_; }

private:
    size_t& place(size_t hash) {
        const size_t mask = slots_.size() - 1;
        size_t at = (hash ^ hash >> 32) & mask;
        while (slots_[at] && slots_[at] != hash) at = (at + 1) & mask;
        return slots_[at];
    }
    void grow() {
        std::vector<size_t> old(slots_.empty() ? 1024 : slots_.size() * 2);
        old.swap(slots_);
        for (size_t hash : old)
            if (hash) place(hash) = hash;
    }

    std::vector<size_t> slots_;
    size_t size_ = 0;
    bool hasZero_ = false;
};

}
