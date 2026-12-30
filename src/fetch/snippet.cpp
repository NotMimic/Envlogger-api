// LeakD Env Logger - by Prostone - leakd.fr
#include "fetch/snippet.h"

#include "core/config.h"
#include "core/json.h"
#include "core/secrets.h"
#include "fetch/names.h"

#include "Luau/Ast.h"
#include "Luau/Parser.h"

#include <algorithm>
#include <unordered_map>

namespace rbx::fetch {
namespace {

constexpr size_t kMinKey = 4;
constexpr size_t kMinRandom = 16;
constexpr size_t kMaxKey = 4096;
constexpr size_t kMaxKeys = 50;
constexpr size_t kMaxParsed = size_t(1) << 20;

std::string lowered(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return out;
}

bool alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

bool replaceAll(std::string& text, std::string_view from, std::string_view to) {
    bool any = false;
    for (size_t at = 0; (at = text.find(from, at)) != text.npos; at += to.size(), any = true)
        text.replace(at, from.size(), to);
    return any;
}

bool parses(const std::string& source) {
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    return Luau::Parser::parse(source.data(), source.size(), names, allocator).errors.empty();
}

// by LeakD - leakd.fr
bool takeLinks(std::string& text) {
    bool any = false;
    for (size_t at = 0; (at = text.find("](http", at)) != text.npos;) {
        const size_t open = text.rfind('[', at), close = text.find(')', at);
        const size_t line = text.rfind('\n', at);
        const std::string_view address = close == text.npos ? std::string_view() : std::string_view(text).substr(at + 2, close - at - 2);
        if (open == text.npos || (line != text.npos && line > open) || !isUrl(address)) {
            ++at;
            continue;
        }
        const std::string kept(address);
        text.replace(open, close + 1 - open, kept);
        at = open + kept.size();
        any = true;
    }
    for (size_t at = 0; (at = text.find("<http", at)) != text.npos; ++at) {
        const size_t close = text.find('>', at);
        if (close == text.npos || !isUrl(std::string_view(text).substr(at + 1, close - at - 1)))
            continue;
        text.erase(close, 1).erase(at, 1);
        any = true;
    }
    return any;
}

struct KeyFinder : Luau::AstVisitor {
    std::vector<Key> found;
    std::unordered_map<Luau::AstLocal*, std::string> texts;

    static bool text(Luau::AstExpr* e, std::string& out) {
        if (auto* group = e->as<Luau::AstExprGroup>())
            return text(group->expr, out);
        if (auto* s = e->as<Luau::AstExprConstantString>()) {
            out.assign(s->value.data, s->value.size);
            return true;
        }
        return false;
    }
    bool resolved(Luau::AstExpr* e, std::string& out) const {
        if (text(e, out))
            return true;
        if (auto* local = e->as<Luau::AstExprLocal>())
            if (auto it = texts.find(local->local); it != texts.end()) {
                out = it->second;
                return true;
            }
        return false;
    }
    static std::string nameOf(Luau::AstExpr* e) {
        if (auto* global = e->as<Luau::AstExprGlobal>())
            return global->name.value;
        if (auto* index = e->as<Luau::AstExprIndexName>()) {
            std::string base = nameOf(index->expr);
            return base.empty() ? base : base + "." + index->index.value;
        }
        if (auto* index = e->as<Luau::AstExprIndexExpr>()) {
            std::string base = nameOf(index->expr), key;
            return base.empty() || !text(index->index, key) ? std::string() : base + "[" + quoted(key) + "]";
        }
        if (auto* call = e->as<Luau::AstExprCall>()) {
            std::string base = call->args.size == 0 ? nameOf(call->func) : std::string();
            return base.empty() ? base : base + "()";
        }
        return {};
    }
    void add(std::string name, const char* given, std::string value) {
        if (found.size() < kMaxKeys && std::none_of(found.begin(), found.end(), [&](const Key& k) { return k.name == name && k.value == value; }))
            found.push_back({std::move(name), given, std::move(value)});
    }
    void give(const std::string& name, Luau::AstExpr* value, int depth) {
        std::string key;
        if (resolved(value, key)) {
            if (looksLikeKey(name, key))
                add(name, "global", key);
        } else if (auto* table = value->as<Luau::AstExprTable>(); table && depth < 10) {
            for (const Luau::AstExprTable::Item& item : table->items)
                if (std::string field; item.key && text(item.key, field))
                    give(name + "." + field, item.value, depth + 1);
        }
    }

// leakd.fr
    bool visit(Luau::AstStatLocal* s) override {
        for (size_t i = 0; i < s->vars.size && i < s->values.size; ++i)
            if (std::string value; text(s->values.data[i], value))
                texts[s->vars.data[i]] = value;
        return true;
    }
    bool visit(Luau::AstStatAssign* s) override {
        for (size_t i = 0; i < s->vars.size && i < s->values.size; ++i)
            if (std::string name = nameOf(s->vars.data[i]); !name.empty())
                give(name, s->values.data[i], 0);
        return true;
    }
    bool visit(Luau::AstExprCall* call) override {
        auto* loaded = call->func->as<Luau::AstExprCall>();
        if (auto* group = call->func->as<Luau::AstExprGroup>(); !loaded && group)
            loaded = group->expr->as<Luau::AstExprCall>();
        const std::string by = loaded ? nameOf(loaded->func) : std::string();
        if (by == "loadstring" || by == "load" || by.ends_with(".loadstring"))
            for (size_t i = 0; i < call->args.size; ++i)
                if (std::string value; resolved(call->args.data[i], value) && value.size() >= kMinKey && value.size() <= kMaxKey && !isUrl(value) &&
                                       value.find_first_of(" \t\r\n") == value.npos)
                    add("argument " + std::to_string(i + 1), "argument", value);
        return true;
    }
};

}

std::string cleanPaste(std::string text, std::vector<std::string>& notes) {
    if (std::string_view inside = trimmed(text); inside.starts_with("```")) {
        const size_t first = inside.find('\n');
        inside = first == inside.npos ? inside.substr(3) : inside.substr(first + 1);
        if (const size_t end = inside.rfind("```"); end != inside.npos)
            inside = inside.substr(0, end);
        text = std::string(trimmed(inside));
        notes.push_back("the ``` around the code");
    }
    if (takeLinks(text))
        notes.push_back("the Markdown around the address");
    if (text.size() <= kMaxParsed && text.find("\xE2\x80") != text.npos && !parses(text)) {
        std::string plain = text;
        for (std::string_view quote : {"\xE2\x80\x9C", "\xE2\x80\x9D", "\xE2\x80\x9E"})
            replaceAll(plain, quote, "\"");
        for (std::string_view quote : {"\xE2\x80\x98", "\xE2\x80\x99"})
            replaceAll(plain, quote, "'");
        if (parses(plain)) {
            text = std::move(plain);
            notes.push_back("typographic quotes");
        }
    }
    return text;
}

// by Prostone
bool looksLikeKey(std::string_view name, std::string_view value) {
    if (value.size() < kMinKey || value.size() > kMaxKey || isUrl(value) || value.find_first_of(" \t\r\n") != value.npos)
        return false;
    const std::string low = lowered(name);
    for (std::string_view word : {"key", "token", "licen", "whitelist", "serial", "password", "auth"})
        if (low.find(word) != low.npos)
            return true;
    return value.size() >= kMinRandom && std::all_of(value.begin(), value.end(), [](char c) { return alnum(c) || c == '_' || c == '-'; }) &&
           std::any_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; }) &&
           std::any_of(value.begin(), value.end(), [](char c) { return alnum(c) && !(c >= '0' && c <= '9'); });
}

std::vector<Key> keysIn(const std::string& source) {
    KeyFinder finder;
    if (source.size() <= kMaxParsed) {
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator);
        if (result.root)
            result.root->visit(&finder);
        for (const std::string& url : urlsIn(source, 20))
            for (size_t at = url.find('?'); at != url.npos;) {
                const size_t end = url.find_first_of("&#", at + 1), equals = url.find('=', at + 1);
                if (equals < std::min(end, url.size())) {
                    const std::string name = url.substr(at + 1, equals - at - 1), value = url.substr(equals + 1, end == url.npos ? end : end - equals - 1);
                    if (looksLikeKey(name, value) && value.find('.') == value.npos)
                        finder.add(name, "address", value);
                }
                at = end;
            }
    }
    return std::move(finder.found);
}

bool isPlaceholder(std::string_view key) {
    const std::string low = lowered(key);
    if (low.find_first_not_of(low.empty() ? ' ' : low[0]) == low.npos)
        return true;
    if (low.find_first_of("<>[]{} ") != low.npos || low.find("...") != low.npos || low.find("xxxxxx") != low.npos)
        return true;
    std::string letters;
    for (char c : low)
        if (alnum(c))
            letters += c;
    for (std::string_view word : {"yourkey", "yourlicense", "yourscript", "keyhere", "licensehere", "enterkey", "enteryour", "insertkey", "insertyour", "pastekey",
             "pasteyour", "putkey", "putyour", "examplekey", "placeholder", "changeme"})
        if (letters.find(word) != letters.npos)
            return true;
    for (std::string_view word : {"key", "scriptkey", "license", "none", "nil", "null", "test", "example", "here"})
        if (letters == word)
            return true;
    return false;
}

// made by Prostone - leakd.fr
void hideKeys(const std::vector<Key>& keys) {
    std::vector<secrets::Form> all = std::move(secrets::forms());
    for (const Key& key : keys) {
        Config one;
        json::Value value;
        value.type = json::Value::Type::String;
        value.string = key.value;
        one.globals.emplace_back(key.name, value);
        secrets::take(one);
        for (secrets::Form& form : secrets::forms()) {
            if (std::any_of(all.begin(), all.end(), [&](const secrets::Form& f) { return f.bytes == form.bytes; }))
                continue;
            if (key.given != "global")
                form.expression.clear(), form.global.clear();
            all.push_back(std::move(form));
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const secrets::Form& a, const secrets::Form& b) { return a.bytes.size() > b.bytes.size(); });
    secrets::forms() = std::move(all);
}

void hideIdentity(const std::string& hwid, const std::string& clientId) {
    hideKeys({{"hwid", "identity", hwid}, {"client id", "identity", clientId}});
    auto also = [](std::string bytes, const char* shown) {
        std::vector<secrets::Form>& all = secrets::forms();
        if (bytes.size() >= secrets::kShortest && std::none_of(all.begin(), all.end(), [&](const secrets::Form& f) { return f.bytes == bytes; }))
            all.push_back({std::move(bytes), shown, {}, {}});
    };
    auto upper = [](std::string s) {
        for (char& c : s)
            c = c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
        return s;
    };
    also(lowered(hwid), "<hwid, other case>"), also(upper(hwid), "<hwid, other case>");
    std::string plain = clientId;
    std::erase(plain, '-');
    also(lowered(clientId), "<client id, other case>");
    also(upper(plain), "<client id, without dashes>"), also(lowered(plain), "<client id, without dashes>");
    std::stable_sort(secrets::forms().begin(), secrets::forms().end(), [](const secrets::Form& a, const secrets::Form& b) { return a.bytes.size() > b.bytes.size(); });
    for (secrets::Form& form : secrets::forms())
        if (form.bytes == hwid)
            form.expression = "gethwid()";
        else if (form.bytes == clientId)
            form.expression = "game:GetService(\"RbxAnalyticsService\"):GetClientId()";
}

// LeakD Env Logger
size_t findKey(std::string_view text, std::string_view key, size_t from) {
    if (key.empty())
        return text.npos;
    for (size_t at = from; (at = text.find(key, at)) != text.npos; ++at) {
        const size_t end = at + key.size();
        if ((at == 0 || !(alnum(text[at - 1]) || text[at - 1] == '_')) && (end == text.size() || !(alnum(text[end]) || text[end] == '_')))
            return at;
    }
    return text.npos;
}

std::string withoutKeys(std::string text, const std::vector<Key>& keys) {
    secrets::hide(text);
    for (const Key& key : keys) {
        const std::string shown = "<" + key.name + ">";
        for (size_t at = 0; (at = findKey(text, key.value, at)) != text.npos; at += shown.size())
            text.replace(at, key.value.size(), shown);
    }
    return text;
}

std::string quoted(std::string_view text) {
    std::string out = "\"";
    for (unsigned char c : text) {
        if (c == '"' || c == '\\')
            out += '\\';
        if (c < 0x20 || c == 0x7F) {
            char code[8];
            std::snprintf(code, sizeof code, "\\%03u", unsigned(c));
            out += code;
        } else {
            out += char(c);
        }
    }
    return out + '"';
}

std::string refusalIn(std::string_view text) {
    const std::string low = lowered(text.substr(0, 4000));
    auto says = [&](std::initializer_list<std::string_view> words) {
        return std::any_of(words.begin(), words.end(), [&](std::string_view word) { return low.find(word) != low.npos; });
    };
    if (says({"expire", "ran out", "no longer valid"}))
        return "expired";
    if (says({"hwid", "hardware", "another device", "different device", "other device", "machine id"}))
        return "another device";
    if (says({"blacklist", "banned", "suspended", "revoked"}))
        return "banned";
    if (says({"invalid key", "invalid script_key", "invalid license", "invalid token", "key is invalid", "key not found", "incorrect key", "wrong key",
            "key does not exist", "key doesn't exist", "unknown key", "key is required", "key required", "key is missing", "missing key", "no key", "not whitelisted",
            "a key is needed", "unauthorized"}))
        return "invalid key";
    if (says({"too many", "rate limit", "limit reached", "limit exceeded", "try again later"}))
        return "limit reached";
    return {};
}

// by LeakD
}
