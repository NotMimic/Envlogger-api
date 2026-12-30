// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>

namespace rbx::keywords {

inline char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }
inline bool letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }

inline std::string lowered(std::string_view text) {
    std::string out(text.substr(0, 1024));
    for (char& c : out)
        c = lower(c);
    return out;
}

inline bool containsAny(std::string_view text, std::initializer_list<std::string_view> words) {
    return std::any_of(words.begin(), words.end(), [&](std::string_view w) { return text.find(w) != std::string_view::npos; });
}

inline bool aboutKey(std::string_view text) {
    text = text.substr(0, 1024);
    const std::string low = lowered(text);
    if (containsAny(low, {"licence", "license", "whitelist", "serial number", "passcode", "activation code", "cl\xc3\xa9", "clave", "chave", "hwid"}))
        return true;
    if (containsAny(low, {"press ", "toggle", "hold "}))
        return false;
    for (size_t at = low.find("key"); at != std::string::npos; at = low.find("key", at + 3)) {
        const bool begins = !at || !letter(text[at - 1]) || (text[at] == 'K' && text[at - 1] >= 'a' && text[at - 1] <= 'z');
        std::string_view before = std::string_view(low).substr(0, at), after = std::string_view(low).substr(at + 3);
        while (!after.empty() && (after.front() == ' ' || after.front() == '_' || after.front() == '-'))
            after.remove_prefix(1);
        const bool pressed = before.ends_with("hot") || before.ends_with("any ") || after.starts_with("bind") || after.starts_with("bound") || after.starts_with("is bound") || after.starts_with("board") ||
                             after.starts_with("assigned") || after.starts_with("was press") || after.starts_with("is press") || after.starts_with("held") ||
                             after.starts_with("press") || after.starts_with("down") || after.starts_with("up") || after.starts_with("stroke") ||
                             after.starts_with("frame") || after.starts_with("point") || after.starts_with("to '") || (after.starts_with("code") && begins);
        if (begins && !pressed)
            return true;
    }
    return false;
}

// by LeakD - leakd.fr
inline bool refuses(std::string_view text) {
    return text.size() <= 1024 &&
           containsAny(lowered(text), {"invalid", "incorrect", "wrong", "expired", "not valid", "isn't valid", "not whitelisted", "blacklist",
                                          "unauthori", "not authori", "denied", "no key", "missing key", "bad key", "revoked", "mismatch",
                                          "not found", "doesn't exist", "does not exist", "provide", "enter a", "enter your", "rejected",
                                          "failed", "invalide", "incorrecte"});
}

inline bool aboutTampering(std::string_view text) {
    return text.size() <= 1024 &&
           containsAny(lowered(text), {"tamper", "detected", "debugger", "deobfusc", "sandbox", "emulat", "env log", "envlog", "env-log",
                                          "integrity", "unsupported exec", "not supported", "unsupported env", "hooked", "spoof", "illegal env"});
}

}
