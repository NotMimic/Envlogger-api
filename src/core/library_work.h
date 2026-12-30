// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"

#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rbx::log {

class LibraryWork {
public:
    bool hides(const Event& e) {
        if (e.kind == Kind::Library) {
            asked_.insert(e.seq);
            if (!e.member.empty())
                now_[e.scope] = e.callbackId;
            return false;
        }
        if (!e.library)
            return false;
        const auto now = now_.find(e.scope);
        if (now == now_.end() || now->second != e.library || !works(e))
            return false;
        ++all_;
        objects_ += e.kind == Kind::Call && (e.target == "Instance.new" || e.member == "Clone");
        handlers_ += e.kind == Kind::Connect;
        return true;
    }
    std::string report(std::string_view stamp) {
        if (!all_)
            return {};
        const size_t all = std::exchange(all_, 0);
        return std::string(stamp) + " LIB in all " + std::to_string(all) + " steps of the libraries' own: " + std::to_string(objects_) + " objects made, " + std::to_string(handlers_) +
               " handlers connected (every one is in the JSON Lines)\n";
    }

private:
    bool works(const Event& e) const {
        if (e.failed)
            return false;
        switch (e.kind) {
        case Kind::Get:
        case Kind::Connect:
        case Kind::Disconnect: return true;
        case Kind::Set: return e.receiver.type == Value::Type::Instance;
        case Kind::Return: return !asked_.count(e.seq) && !tells(e);
        case Kind::Call: return !tells(e);
        default: return false;
        }
    }
    static bool tells(const Event& e) {
        if (e.receiver.type == Value::Type::Instance) {
            for (std::string_view name : {"FireServer", "InvokeServer", "Fire", "Invoke", "Kick", "SetCore", "GetObjects", "LoadAsset", "RequestAsync", "JSONDecode"})
                if (e.member == name)
                    return true;
            return e.member.starts_with("Http") || e.member.starts_with("Teleport") || e.member.starts_with("Prompt");
        }
        for (std::string_view name : {"Instance.new", "Drawing.new", "wait", "spawn", "delay", "getgenv", "gethui", "cloneref", "clonefunction", "newcclosure", "protectgui", "syn.protect_gui", "getcustomasset", "isfile", "isfolder", "tick", "typeof"})
            if (e.target == name)
                return false;
        return !e.target.starts_with("task.") && !e.target.starts_with("debug.");
    }

// leakd.fr
    std::unordered_set<uint64_t> asked_;
    std::unordered_map<uint32_t, uint32_t> now_;
    size_t all_ = 0, objects_ = 0, handlers_ = 0;
};

}
