// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "engine/env.h"
#include "engine/internal.h"

#include <algorithm>

namespace rbx::services {

class MemoryCharge {
public:
    MemoryCharge() = default;
    MemoryCharge(const MemoryCharge& other) : env_(other.env_), bytes_(other.bytes_) {
        if (env_)
            env_->engineBytes += bytes_;
    }
    MemoryCharge& operator=(const MemoryCharge&) = delete;
    ~MemoryCharge() { release(); }

    void set(lua_State* L, size_t bytes) {
        Env& env = envOf(L);
        if (bytes > bytes_ && !fitsMemory(L, env, bytes - bytes_))
            raiseError(L, "not enough memory");
        release();
        env_ = &env;
        bytes_ = bytes;
        env.engineBytes += bytes;
    }

private:
    void release() {
        if (env_)
            env_->engineBytes -= std::min(env_->engineBytes, bytes_);
        bytes_ = 0;
    }
    Env* env_ = nullptr;
    size_t bytes_ = 0;
};

}
