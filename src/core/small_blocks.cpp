// LeakD Env Logger - by Prostone - leakd.fr
#if defined(_WIN32) && defined(_M_X64) && !defined(__SANITIZE_ADDRESS__)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <new>

namespace {

constexpr size_t kUnit = 16, kClasses = 64;
constexpr size_t kPage = 1 << 16;
constexpr size_t kPages = size_t(1) << 20;
constexpr size_t kCommitted = 16;

struct Block {
    Block* next;
};
struct Lists {
    Block* free[kClasses + 1];
    char* at[kClasses + 1];
    char* end[kClasses + 1];
    size_t page, pages;
};
constinit thread_local Lists lists{};

constinit std::atomic<char*> range{nullptr};
constinit std::atomic<size_t> taken{0};
uint8_t sizes[kPages];

char* reserve() {
    static char* const made = static_cast<char*>(VirtualAlloc(nullptr, kPages * kPage, MEM_RESERVE, PAGE_READWRITE));
    range.store(made, std::memory_order_release);
    return made;
}

bool extend(Lists& l, size_t size) {
    char* base = range.load(std::memory_order_acquire);
    if (!base && !(base = reserve())) return false;
    if (!l.pages) {
        const size_t first = taken.fetch_add(kCommitted);
        if (first + kCommitted > kPages || !VirtualAlloc(base + first * kPage, kCommitted * kPage, MEM_COMMIT, PAGE_READWRITE)) return false;
        l.page = first;
        l.pages = kCommitted;
    }
    sizes[l.page] = uint8_t(size);
    l.at[size] = base + l.page * kPage;
    l.end[size] = l.at[size] + kPage / (size * kUnit) * (size * kUnit);
    ++l.page;
    --l.pages;
    return true;
}

// leakd.fr
void* small(size_t size) {
    Lists& l = lists;
    if (Block* block = l.free[size]) {
        l.free[size] = block->next;
        return block;
    }
    if (l.at[size] == l.end[size] && !extend(l, size)) return nullptr;
    char* block = l.at[size];
    l.at[size] += size * kUnit;
    return block;
}

void* allocate(size_t bytes) {
    const size_t size = bytes ? (bytes + kUnit - 1) / kUnit : 1;
    for (;;) {
        if (void* block = size <= kClasses ? small(size) : std::malloc(bytes)) return block;
        const std::new_handler handler = std::get_new_handler();
        if (!handler) throw std::bad_alloc();
        handler();
    }
}

void release(void* block) noexcept {
    const char* base = range.load(std::memory_order_relaxed);
    const uintptr_t place = reinterpret_cast<uintptr_t>(block) - reinterpret_cast<uintptr_t>(base);
    if (!base || place >= kPages * kPage) return std::free(block);
    Block*& list = lists.free[sizes[place / kPage]];
    static_cast<Block*>(block)->next = list;
    list = static_cast<Block*>(block);
}

}

void* operator new(size_t bytes) { return allocate(bytes); }
void* operator new[](size_t bytes) { return allocate(bytes); }
void* operator new(size_t bytes, const std::nothrow_t&) noexcept {
    try {
        return allocate(bytes);
    } catch (...) {
        return nullptr;
    }
}
void* operator new[](size_t bytes, const std::nothrow_t& none) noexcept { return operator new(bytes, none); }
void operator delete(void* block) noexcept { release(block); }
void operator delete[](void* block) noexcept { release(block); }
void operator delete(void* block, size_t) noexcept { release(block); }
void operator delete[](void* block, size_t) noexcept { release(block); }
void operator delete(void* block, const std::nothrow_t&) noexcept { release(block); }
void operator delete[](void* block, const std::nothrow_t&) noexcept { release(block); }
#endif

// by Prostone
