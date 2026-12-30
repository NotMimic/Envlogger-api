// LeakD Env Logger - by Prostone - leakd.fr
#define _CRT_SECURE_NO_WARNINGS
#include "core/log.h"

#include "core/compact.h"
#include "core/counted.h"
#include "core/http_store.h"
#include "core/json.h"
#include "core/log_text.h"
#include "core/method.h"
#include "core/outcome.h"
#include "core/secrets.h"
#include "core/text.h"
#include "core/whole_texts.h"
#include "datatypes/datatypes.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <cmath>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <iterator>
#include <mutex>
#include <new>
#include <optional>
#include <thread>
#include <utility>
#include <unordered_map>
#include <unordered_set>

namespace rbx::log {
namespace {

constexpr size_t kMaxEventString = 1 << 20;
constexpr size_t kMaxValues = 256;
constexpr int kMaxNesting = 32;
constexpr size_t kLimitReserve = 256;

constexpr const char* kKindNames[] = {"START", "GET", "SET", "CALL", "RET", "HOOK", "CONNECT", "DISCONNECT", "ENTER", "LEAVE",
    "HTTP", "ERROR", "PRINT", "STR", "LOAD", "UNIMPL", "LIMIT", "END", "HINT", "OP", "USE", "WINDOW", "LIB", "REPEAT"};
static_assert(std::size(kKindNames) == static_cast<size_t>(Kind::Repeat) + 1);

// by Prostone
constexpr const char* kTypeNames[] = {"nil", "boolean", "number", "string", "table", "function", "thread", "userdata",
    "Instance", "datatype", "vector", "signal", "buffer"};
static_assert(std::size(kTypeNames) == static_cast<size_t>(Value::Type::Buffer) + 1);

constexpr size_t kArgString = 200;
constexpr size_t kResultString = 64;
constexpr size_t kLongString = 1024;
constexpr size_t kShownValues = 16;
constexpr size_t kShownEntries = 16;
constexpr int kShownDepth = 3;
constexpr size_t kMaxLine = 4096;

void renderValue(std::string& out, const Value& v, size_t stringLimit, int depth);

void appendCount(std::string& out, uint64_t n) {
    char buf[24];
    out.append(buf, std::to_chars(buf, buf + sizeof buf, n).ptr);
}

void renderString(std::string& out, const Value& v, size_t limit) {
    if (v.str.empty() && !v.truncated && !v.text.empty()) {
        escape(out, text::prefix(v.text, limit), Escape::Code);
        return;
    }
    std::string_view shown = text::prefix(v.str, limit);
    appendQuoted(out, shown);
    if (shown.size() < v.str.size() || v.truncated) out += "...(" + std::to_string(std::max(v.length, v.str.size())) + ")";
}

void renderTable(std::string& out, const Value& v, size_t stringLimit, int depth) {
    if (v.entries.empty()) {
        if (!v.text.empty()) escape(out, v.text, Escape::Code);
        else out += v.truncated ? "{...}" : "{}";
        return;
    }
    if (depth >= kShownDepth) {
        out += "{...}";
        return;
    }
    out += '{';
    double next = 1;
    for (size_t i = 0; i < v.entries.size(); ++i) {
        if (i) out += ", ";
        if (i == kShownEntries) {
            out += "...(+" + std::to_string(v.entries.size() - i) + ")";
            break;
        }
        const auto& [key, item] = v.entries.list()[i];
        if (key.type == Value::Type::Number && key.number == next) {
            next += 1;
        } else if (key.type == Value::Type::String && !key.truncated && isIdentifier(key.str)) {
            out += key.str;
            out += " = ";
        } else {
            out += '[';
            renderValue(out, key, stringLimit, depth + 1);
            out += "] = ";
        }
        renderValue(out, item, stringLimit, depth + 1);
        if (out.size() > kMaxLine) return;
    }
    if (v.truncated) out += ", ...";
    out += '}';
}

// made by Prostone - leakd.fr
void renderValue(std::string& out, const Value& v, size_t stringLimit, int depth) {
    auto code = [&](const char* fallback) {
        if (v.text.empty()) out += fallback;
        else escape(out, text::prefix(v.text, kMaxLine), Escape::Code);
    };
    switch (v.type) {
    case Value::Type::Nil: code("nil"); break;
    case Value::Type::Boolean: out += v.number != 0 ? "true" : "false"; break;
    case Value::Type::Number:
        if (v.text.empty()) out += numberText(v.number);
        else code("0");
        break;
    case Value::Type::String: renderString(out, v, stringLimit); break;
    case Value::Type::Table: renderTable(out, v, stringLimit, depth); break;
    case Value::Type::Function:
        if (v.number == 0) {
            code("fn");
        } else {
            out += "fn#";
            appendCount(out, uint64_t(v.number));
        }
        break;
    case Value::Type::Thread: code("thread"); break;
    case Value::Type::Buffer:
        out += "buffer(";
        appendCount(out, v.length);
        out += ')';
        break;
    case Value::Type::Instance: code("Instance"); break;
    case Value::Type::Vector: code("Vector3"); break;
    case Value::Type::Signal: code("signal"); break;
    case Value::Type::Userdata:
        code("userdata");
        if (!v.entries.empty()) renderTable(out, v, stringLimit, depth);
        break;
    case Value::Type::Datatype: code("userdata"); break;
    }
}

void renderList(std::string& out, const std::vector<Value>& values, size_t first, size_t stringLimit) {
    for (size_t i = first; i < values.size(); ++i) {
        if (i > first) out += ", ";
        if (i - first == kShownValues || out.size() > kMaxLine) {
            out += "...(+" + std::to_string(values.size() - i) + ")";
            return;
        }
        renderValue(out, values[i], stringLimit, 0);
    }
}

// LeakD Env Logger
void renderResults(std::string& out, const std::vector<Value>& results) {
    if (results.empty()) return;
    out += " -> ";
    for (size_t i = 0; i < results.size(); ++i) {
        if (i) out += ", ";
        if (i == kShownValues || out.size() > kMaxLine) {
            out += "...(+" + std::to_string(results.size() - i) + ")";
            return;
        }
        const Value& r = results[i];
        if (r.type == Value::Type::String && (r.truncated || r.str.size() > kResultString)) {
            out += "string(";
            appendCount(out, std::max(r.length, r.str.size()));
            out += ')';
        } else {
            renderValue(out, r, kResultString, 0);
        }
    }
}

void renderSubject(std::string& out, const Event& e) {
    if (!e.target.empty()) {
        escape(out, text::prefix(e.target, kLongString), Escape::Code);
    } else if (!e.member.empty()) {
        if (e.receiver.type != Value::Type::Nil) {
            std::string receiver;
            renderValue(receiver, e.receiver, kArgString, 0);
            out += receiver;
            out += e.kind == Kind::Call || e.kind == Kind::Return ? ':' : '.';
        }
        escape(out, text::prefix(e.member, kLongString), Escape::Code);
    }
}

bool renderSubject(std::string& out, std::string_view before, const Event& e) {
    const size_t start = out.size();
    out += before;
    renderSubject(out, e);
    if (out.size() > start + before.size()) return true;
    out.resize(start);
    return false;
}

void renderCall(std::string& out, const Event& e, size_t stringLimit) {
    bool method = calledAsMethod(e);
    out += ' ';
    if (method) {
        renderValue(out, e.args[0], stringLimit, 0);
        out += ':';
    }
    renderSubject(out, e);
    out += '(';
    renderList(out, e.args, method ? 1 : 0, stringLimit);
    out += ')';
}

// by LeakD
void renderShortNumbers(std::string& out, const std::vector<Value>& values) {
    for (size_t i = 0; i < values.size() && i < kShownValues; ++i) {
        if (i) out += ", ";
        const Value& v = values[i];
        if (v.type != Value::Type::Number || v.number == std::floor(v.number) || !std::isfinite(v.number)) {
            renderValue(out, v, kArgString, 0);
            continue;
        }
        char buf[64];
        auto [end, ec] = std::to_chars(buf, buf + sizeof buf, v.number, std::chars_format::general, 3);
        out.append(buf, ec == std::errc() ? end : buf);
    }
}

bool isFrameSignal(std::string_view target) {
    if (!target.starts_with("game.RunService.")) return false;
    for (const char* name : {".Heartbeat", ".Stepped", ".RenderStepped", ".PreRender", ".PreSimulation",
             ".PostSimulation", ".PreAnimation"})
        if (target.ends_with(name))
            return true;
    return false;
}

const Value* entry(const Value& table, std::string_view key) {
    for (const auto& [k, item] : table.entries)
        if (k.type == Value::Type::String && k.str == key)
            return &item;
    return nullptr;
}

bool defaultHeaders(const Value& headers) {
    return headers.type != Value::Type::Table || headers.entries.empty() ||
           (headers.entries.size() == 1 && headers.entries[0].first.str == "User-Agent" &&
               headers.entries[0].second.str.starts_with("Roblox/"));
}

void renderResponse(std::string& out, const std::vector<Value>& results) {
    const Value* status = results.empty() ? nullptr : entry(results[0], "StatusCode");
    const Value* body = results.empty() ? nullptr : entry(results[0], "Body");
    if (!status || !body) {
        renderResults(out, results);
        return;
    }
    out += " -> ";
    renderValue(out, *status, kResultString, 0);
    out += ", string(" + std::to_string(std::max(body->length, body->str.size())) + ")";
    if (results.size() > 1 && results[1].type == Value::Type::String && !results[1].str.empty())
        out += " (" + std::string(text::prefix(results[1].str, 32)) + ")";
}

// Discord: prostone_hel - leakd.fr
void nameChunk(std::string& out) {
    for (size_t at = out.find("\\u{2"); at != std::string::npos; at = out.find("\\u{2", at)) {
        size_t end = at;
        size_t count = 0;
        while (end + 8 <= out.size() && out.compare(end, 4, "\\u{2") == 0 && out[end + 7] == '}') {
            end += 8;
            ++count;
        }
        if (count >= 8 && (end == out.size() || out[end] == ':')) {
            out.replace(at, end - at, "script");
            at += 6;
        } else {
            at = end > at ? end : at + 1;
        }
    }
}

void renderRaised(std::string& out, const Value& v) {
    out += " raised ";
    if (v.type == Value::Type::Table) out += "a table: ";
    else if (v.type == Value::Type::Instance) out += "an instance: ";
    else if (v.type == Value::Type::Function) out += "a function: ";
    renderValue(out, v, kArgString, 0);
    if (v.stringable) out += " (it has __tostring, not called)";
}

void appendPlain(std::string& out, std::string_view before, std::string_view message, Escape mode = Escape::Plain) {
    if (message.empty()) return;
    out += before;
    escape(out, text::prefix(message, kMaxLine), mode);
}

void renderOperation(std::string& out, const Event& e) {
    if (!e.member.empty()) {
        out.erase(out.size() - 2);
        for (char c : e.member.substr(0, 16)) out += c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
    }
    if (e.target.empty()) return appendPlain(out, " ", e.message, Escape::Code);
    if (!e.member.empty()) {
        out += ' ';
        renderSubject(out, e);
        out += '(';
        renderList(out, e.args, 0, kArgString);
        out += ')';
    } else {
        out += ' ';
        if (e.args.size() == 1) out += e.target;
        for (size_t i = 0; i < e.args.size(); ++i) {
            if (i) out += ' ' + e.target + ' ';
            renderValue(out, e.args[i], kArgString, 0);
        }
    }
    if (!e.results.empty()) {
        out += " -> ";
        renderList(out, e.results, 0, kArgString);
    }
    if (e.failed) out += " !!";
    if (!e.message.empty()) {
        out += "  (";
        appendPlain(out, "", e.message, Escape::Code);
        out += ')';
    }
}

// by LeakD - leakd.fr
template <class Write>
void appendTime(std::string& out, double time, Write write) {
    thread_local double last = std::nan("");
    thread_local std::string text;
    if (time != last || std::signbit(time) != std::signbit(last)) {
        text.clear();
        write(text);
        last = time;
    }
    out += text;
}

constexpr char kBase64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(std::string_view in) {
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    for (size_t i = 0; i < in.size(); i += 3) {
        uint32_t n = 0;
        for (size_t k = 0; k < 3; ++k) n = (n << 8) | (i + k < in.size() ? static_cast<unsigned char>(in[i + k]) : 0);
        size_t chars = std::min<size_t>(in.size() - i, 3) + 1;
        for (size_t k = 0; k < 4; ++k) out += k < chars ? kBase64[(n >> (18 - 6 * k)) & 63] : '=';
    }
    return out;
}

bool unbase64(std::string_view in, std::string& out) {
    if (in.size() % 4) return false;
    out.clear();
    uint32_t n = 0;
    int bits = 0;
    size_t padding = 0;
    for (char c : in) {
        if (c == '=') {
            ++padding;
            continue;
        }
        const char* at = c ? std::strchr(kBase64, c) : nullptr;
        if (!at || padding) return false;
        n = (n << 6) | static_cast<uint32_t>(at - kBase64);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>((n >> bits) & 0xFF);
        }
    }
    return padding <= 2;
}

// leakd.fr
void key(std::string& out, const char* name, const char* suffix = "") {
    if (out.back() != '{') out += ',';
    out += '"';
    out += name;
    out += suffix;
    out += "\":";
}

void putString(std::string& out, const char* name, std::string_view value) {
    if (text::plainRun(value, 0) == value.size()) {
        key(out, name);
        out += '"';
        out += value;
        out += '"';
    } else if (text::validUtf8(value)) {
        key(out, name);
        json::escapeString(out, value);
    } else {
        key(out, name, "64");
        out += '"' + base64(value) + '"';
    }
}

void putNumber(std::string& out, const char* name, double value) {
    key(out, name);
    if (std::isnan(value)) out += "\"nan\"";
    else if (std::isinf(value)) out += value > 0 ? "\"inf\"" : "\"-inf\"";
    else {
        char buf[32];
        out.append(buf, std::to_chars(buf, buf + sizeof buf, value).ptr);
    }
}

void putInteger(std::string& out, const char* name, uint64_t value) {
    key(out, name);
    appendCount(out, value);
}

bool isDefault(const Value& v) {
    return v.type == Value::Type::Nil && v.text.empty() && v.str.empty() && v.number == 0 && !std::signbit(v.number) &&
           v.id == 0 && v.length == 0 && !v.whole && v.entries.empty() && !v.same && v.levels == 0 && v.recipe.empty() && !v.closure && !v.stringable &&
           !v.truncated;
}

std::optional<std::string> derivedText(const Value& v) {
    if (v.type == Value::Type::String) return quote(v.str);
    if (v.type == Value::Type::Buffer) return bufferText(v.str);
    return std::nullopt;
}

// by Prostone
bool textDerives(const Value& v) {
    if (v.type == Value::Type::String && text::plainRun(v.str, 0) == v.str.size())
        return v.text.size() == v.str.size() + 2 && v.text.front() == '"' && v.text.back() == '"' && v.text.compare(1, v.str.size(), v.str) == 0;
    std::optional<std::string> derived = derivedText(v);
    return derived ? v.text == *derived : v.text.empty();
}

void writeValue(std::string& out, const Value& v, int depth) {
    out += '{';
    if (v.type != Value::Type::Nil) putString(out, "ty", kTypeNames[static_cast<size_t>(v.type)]);
    if (!textDerives(v)) putString(out, "text", v.text);
    if (!v.str.empty()) putString(out, "s", v.str);
    if (v.number != 0 || std::signbit(v.number)) putNumber(out, "n", v.number);
    if (v.id) putInteger(out, "id", v.id);
    if (v.length) putInteger(out, "len", v.length);
    if (v.whole) putInteger(out, "wt", v.whole);
    if (v.levels) putInteger(out, "lv", static_cast<uint64_t>(v.levels));
    if (v.width) putInteger(out, "w", static_cast<uint64_t>(v.width));
    if (!v.recipe.empty()) putString(out, "rc", v.recipe);
    if (v.closure) {
        key(out, "lf");
        out += "true";
    }
    if (v.stringable) {
        key(out, "ts");
        out += "true";
    }
    if (v.same) putInteger(out, "same", v.same);
    bool cut = depth >= kMaxNesting && !v.entries.empty() && !v.same;
    if (!v.entries.empty() && !cut && !v.same) {
        key(out, "e");
        out += '[';
        for (size_t i = 0; i < v.entries.size(); ++i) {
            out += i ? ",[" : "[";
            writeValue(out, v.entries[i].first, depth + 1);
            out += ',';
            writeValue(out, v.entries[i].second, depth + 1);
            out += ']';
        }
        out += ']';
    }
    if (v.truncated || cut) {
        key(out, "tr");
        out += "true";
    }
    out += '}';
}

// made by Prostone - leakd.fr
void putValues(std::string& out, const char* name, const std::vector<Value>& values) {
    if (values.empty()) return;
    key(out, name);
    out += '[';
    for (size_t i = 0; i < values.size(); ++i) {
        if (i) out += ',';
        writeValue(out, values[i], 0);
    }
    out += ']';
}

bool getString(const json::Value& object, const char* name, std::string& out, bool* present = nullptr) {
    const json::Value* v = object.find(name);
    const json::Value* encoded = v ? nullptr : object.find(std::string(name) + "64");
    if (present) *present = v || encoded;
    if (v) {
        if (v->type != json::Value::Type::String) return false;
        out = v->string;
    } else if (encoded) {
        return encoded->type == json::Value::Type::String && unbase64(encoded->string, out);
    }
    return true;
}

bool getNumber(const json::Value& object, const char* name, double& out) {
    const json::Value* v = object.find(name);
    if (!v) return true;
    if (v->type == json::Value::Type::Number) {
        out = v->number;
        return true;
    }
    if (v->type != json::Value::Type::String) return false;
    if (v->string == "nan") out = std::nan("");
    else if (v->string == "inf") out = HUGE_VAL;
    else if (v->string == "-inf") out = -HUGE_VAL;
    else return false;
    return true;
}

template <class T>
bool getInteger(const json::Value& object, const char* name, T& out) {
    const json::Value* v = object.find(name);
    if (!v) return true;
    if (v->type != json::Value::Type::Number) return false;
    const char* last = v->string.data() + v->string.size();
    auto [end, ec] = std::from_chars(v->string.data(), last, out);
    return ec == std::errc() && end == last;
}

// LeakD Env Logger
bool getBool(const json::Value& object, const char* name, bool& out) {
    const json::Value* v = object.find(name);
    if (!v) return true;
    out = v->boolean;
    return v->type == json::Value::Type::Bool;
}

template <class T, size_t N>
bool parseName(const std::string& name, const char* const (&names)[N], T& out) {
    for (size_t i = 0; i < N; ++i) {
        if (name == names[i]) {
            out = static_cast<T>(i);
            return true;
        }
    }
    return false;
}

bool readValue(const json::Value& j, Value& v, int depth) {
    if (j.type != json::Value::Type::Object || depth > kMaxNesting) return false;
    std::string type = "nil";
    bool hasText = false;
    if (!getString(j, "ty", type) || !parseName(type, kTypeNames, v.type) || !getString(j, "text", v.text, &hasText) ||
        !getString(j, "s", v.str) || !getNumber(j, "n", v.number) || !getInteger(j, "id", v.id) ||
        !getInteger(j, "len", v.length) || !getInteger(j, "wt", v.whole) || !getInteger(j, "same", v.same) || !getInteger(j, "lv", v.levels) || !getInteger(j, "w", v.width) ||
        !getString(j, "rc", v.recipe) || !getBool(j, "lf", v.closure) || !getBool(j, "ts", v.stringable) ||
        !getBool(j, "tr", v.truncated))
        return false;
    if (!hasText) {
        if (std::optional<std::string> derived = derivedText(v)) v.text = std::move(*derived);
    }
    if (const json::Value* entries = j.find("e")) {
        if (entries->type != json::Value::Type::Array) return false;
        Entries::List& list = v.entries.edit();
        for (const json::Value& pair : entries->array) {
            if (pair.type != json::Value::Type::Array || pair.array.size() != 2) return false;
            auto& entry = list.emplace_back();
            if (!readValue(pair.array[0], entry.first, depth + 1) || !readValue(pair.array[1], entry.second, depth + 1))
                return false;
        }
    }
    return true;
}

bool readValues(const json::Value& object, const char* name, std::vector<Value>& out) {
    const json::Value* v = object.find(name);
    if (!v) return true;
    if (v->type != json::Value::Type::Array) return false;
    for (const json::Value& item : v->array)
        if (!readValue(item, out.emplace_back(), 0)) return false;
    return true;
}

// by LeakD
void clampString(std::string& s, size_t max) {
    if (s.size() > max) s = std::string(text::prefix(s, max));
}

bool settled(const Entries& entries) { return entries.held() && entries.held()->settled; }

bool withinBounds(const Value& v, int depth, size_t limit) {
    if (v.str.size() > limit || v.text.size() > kMaxString || v.recipe.size() > 4 * kMaxRecipe || v.levels || v.width) return false;
    if (v.entries.empty() || settled(v.entries)) return true;
    return depth < kMaxNesting && v.entries.size() <= kMaxTotalEntries &&
           std::all_of(v.entries.begin(), v.entries.end(),
               [&](const auto& entry) { return withinBounds(entry.first, depth + 1, limit) && withinBounds(entry.second, depth + 1, limit); });
}

void clampValue(Value& v, int depth) {
    const size_t limit = std::max(kMaxEventString, stringLimit.load());
    if (withinBounds(v, depth, limit)) return;
    if (v.str.size() > limit) {
        v.length = std::max(v.length, v.str.size());
        v.str.resize(limit);
        v.truncated = true;
        if (std::optional<std::string> derived = derivedText(v)) v.text = std::move(*derived);
    }
    clampString(v.text, v.type == Value::Type::Instance ? kMaxString : 4 * kMaxEventString + 64);
    if (v.recipe.size() > 4 * kMaxRecipe) v.recipe.clear();
    if (v.levels < 0 || v.levels > kMaxLevels || v.width < 1 || v.width > kMaxWidth) v.levels = v.width = 0;
    if (v.entries.empty() || settled(v.entries)) return;
    if (depth >= kMaxNesting || v.entries.size() > kMaxTotalEntries) {
        v.entries.resize(depth >= kMaxNesting ? 0 : kMaxTotalEntries);
        v.truncated = true;
    }
    for (auto& [k, item] : v.entries) {
        clampValue(k, depth + 1);
        clampValue(item, depth + 1);
    }
}

void clampValues(std::vector<Value>& values) {
    if (values.size() > kMaxValues) {
        values.resize(kMaxValues - 1);
        Value& more = values.emplace_back();
        more.text = "...";
        more.truncated = true;
    }
    for (Value& v : values) clampValue(v, 0);
}

// Discord: prostone_hel - leakd.fr
void clampEvent(Event& e) {
    clampString(e.target, kMaxString);
    clampString(e.member, kMaxString);
    clampString(e.message, kMaxString);
    clampValue(e.receiver, 0);
    clampValues(e.args);
    clampValues(e.results);
}

size_t payload(const Value& v);
size_t payload(const Entries& entries) {
    size_t n = 0;
    for (const auto& [k, item] : entries) n += 2 * sizeof(Value) + payload(k) + payload(item);
    return n;
}
size_t payload(const Value& v) {
    return v.text.size() + v.str.size() + v.recipe.size() + (v.entries.empty() || settled(v.entries) ? 0 : payload(v.entries));
}

size_t payload(const Event& e) {
    size_t n = e.target.size() + e.member.size() + e.message.size() + payload(e.receiver);
    for (const Value& v : e.args) n += sizeof(Value) + payload(v);
    for (const Value& v : e.results) n += sizeof(Value) + payload(v);
    return n;
}

size_t longestOf(const Entries& entries) {
    if (settled(entries)) return entries.held()->longest;
    size_t longest = 0;
    for (const auto& [k, item] : entries)
        for (const Value* v : {&k, &item})
            if (v->type != Value::Type::Function) longest = std::max({longest, v->str.size(), v->entries.empty() ? 0 : longestOf(v->entries)});
    return longest;
}

void settle(Value& v) {
    Entries::Held* held = v.entries.held();
    if (!held || !held->recurring) return;
    if (!held->settled && held->settledAs.empty()) {
        Value table;
        table.type = Value::Type::Table;
        table.entries = v.entries;
        secrets::hide(table);
        clampValue(table, 0);
        Entries::Held* made = table.entries.held();
        if (!made) return;
        made->bytes = payload(table.entries);
        made->longest = longestOf(table.entries);
        made->recurring = made->settled = true;
        if (made != held) held->settledAs = std::move(table.entries);
    }
    if (!held->settled) v.entries = Entries(held->settledAs);
}

// by LeakD - leakd.fr
template <class F>
void eachValue(Event& e, F&& f) {
    f(e.receiver);
    for (Value& v : e.args) f(v);
    for (Value& v : e.results) f(v);
}

class Downloads {
public:
    void note(Event& e, std::string& hint) {
        if (e.kind == Kind::Http && !e.args.empty() && e.args[0].type == Value::Type::String) {
            const Value* body = e.results.empty() ? nullptr : entry(e.results[0], "Body");
            const std::string& url = e.args[0].str;
            if (body && !body->str.empty() && sources_.size() < kKept)
                sources_[key(*body)] = url;
            bool nothing = !e.failed && body && body->str.empty() && !body->truncated && e.results.size() > 1 &&
                           e.results[1].str == "simulated";
            if ((nothing || e.failed) && empty_.size() < kKept &&
                std::none_of(empty_.begin(), empty_.end(), [&](const Unanswered& u) { return u.url == url; }))
                empty_.push_back({url, e.failed ? e.message : std::string()});
        } else if (e.kind == Kind::Load && !e.failed && !e.args.empty() && e.args[0].type == Value::Type::String) {
            const Value& source = e.args[0];
            std::string name = e.args.size() > 1 && e.args[1].type == Value::Type::String ? e.args[1].str : std::string();
            if (!name.empty() && (name[0] == '=' || name[0] == '@'))
                name.erase(0, 1);
            loadedNothing_ = loadedNothing_ || (source.str.empty() && !source.truncated && !empty_.empty());
            auto found = source.str.empty() ? sources_.end() : sources_.find(key(source));
            if (found == sources_.end())
                return;
            if (e.message.empty())
                e.message = "source downloaded from " + found->second;
            if (chunks_.size() < kKept) {
                size_t lines = source.truncated ? SIZE_MAX : size_t(std::count(source.str.begin(), source.str.end(), '\n')) + 1;
                chunks_.push_back({name, found->second, lines});
            }
        } else if (e.kind == Kind::Error) {
            hint = where(e.message);
            if (!empty_.empty() && !told_ && missesSomething(e.message))
                hint = missing(true);
        } else if (e.kind == Kind::End && loadedNothing_ && !told_) {
            hint = missing(false);
        }
    }

    std::string from(const Value& source) const {
        const auto found = source.str.empty() ? sources_.end() : sources_.find(key(source));
        return found == sources_.end() ? std::string() : found->second;
    }

// leakd.fr
private:
    static constexpr size_t kKept = 4096;
    struct Chunk {
        std::string name, url;
        size_t lines;
    };
    struct Unanswered {
        std::string url, error;
    };

    static uint64_t key(const Value& v) {
        return std::hash<std::string>()(v.str) * 1099511628211u + std::max(v.length, v.str.size());
    }

    std::string where(const std::string& message) const {
        size_t at = 0;
        for (; at < message.size() && at < 512; ++at) {
            if (message[at] != ':')
                continue;
            size_t digits = at + 1;
            while (digits < message.size() && message[digits] >= '0' && message[digits] <= '9')
                ++digits;
            if (digits > at + 1 && digits < at + 9 && digits < message.size() && message[digits] == ':')
                break;
        }
        if (at >= message.size() || at >= 512)
            return {};
        std::string name = message.substr(0, at);
        size_t line = std::strtoull(message.c_str() + at + 1, nullptr, 10);
        const Chunk* only = nullptr;
        for (const Chunk& c : chunks_) {
            if (c.name != name || c.lines < line)
                continue;
            if (only && only->url != c.url)
                return {};
            only = &c;
        }
        return only ? "that error is at line " + std::to_string(line) + " of the code downloaded from " + only->url : std::string();
    }

    static bool missesSomething(const std::string& message) {
        for (std::string_view sign : {"nil", "attempt to index", "attempt to call", "JSON", "json", "parse", "empty"})
            if (message.find(sign) != std::string::npos)
                return true;
        return false;
    }

// by Prostone
    std::string missing(bool stopped) {
        told_ = true;
        const auto& [url, error] = empty_.front();
        std::string host = url.substr(0, 512);
        if (size_t scheme = host.find("://"); scheme != std::string::npos)
            host.erase(0, scheme + 3);
        host = host.substr(0, host.find_first_of("/?#:"));
        std::string out = error.empty() ? "a download was answered with nothing" : "a download failed";
        out += stopped ? ", which may be why: " : " and was run as code: ";
        out += url.substr(0, 512) + " (" + (error.empty() ? "simulated: no network by default" : error.substr(0, 256)) + ")";
        if (empty_.size() > 1)
            out += " and " + std::to_string(empty_.size() - 1) + " more";
        return out + ". Let the run go on the internet with --internet, or give its content with --http-mock URL FILE, or allow the host alone with --allow-host " + host +
               " (--http-record DIR keeps what it answers, --http-replay DIR gives it back offline)";
    }

    std::unordered_map<uint64_t, std::string> sources_;
    std::vector<Unanswered> empty_;
    std::vector<Chunk> chunks_;
    bool loadedNothing_ = false, told_ = false;
};

class Pace {
public:
    bool now() {
        auto time = std::chrono::steady_clock::now();
        tokens_ = std::min(kBurst, tokens_ + std::chrono::duration<double, std::milli>(time - last_).count());
        last_ = time;
        if (tokens_ < 1)
            return false;
        tokens_ -= 1;
        return true;
    }

private:
    static constexpr double kBurst = 4000;
    double tokens_ = kBurst;
    std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
};

std::mutex& logMutex() {
    static std::mutex mutex;
    return mutex;
}

// made by Prostone - leakd.fr
}

void setCaptureStringLimit(size_t bytes) {
    stringLimit = std::max(kMaxString, bytes);
}

namespace {

void writeLine(std::string& out, const Event& e) {
    out += '[';
    appendTime(out, e.time, [&](std::string& text) {
        char buf[400];
        auto [end, ec] = std::to_chars(buf, buf + sizeof buf, e.time, std::chars_format::fixed, 3);
        text = ec == std::errc() ? std::string(buf, end) : "?";
    });
    out += "] ";
    bool boundary = e.kind == Kind::Enter || e.kind == Kind::Leave || e.kind == Kind::Repeat;
    if (e.scope && !boundary) {
        out += "  #";
        appendCount(out, e.scope);
        out += ' ';
    }
    size_t kind = static_cast<size_t>(e.kind);
    out += kind < std::size(kKindNames) ? kKindNames[kind] : "?";

    bool messageShown = false;
    auto id = [&](std::string_view before, std::string_view after = {}) {
        out += before;
        out += '#';
        appendCount(out, e.callbackId ? e.callbackId : e.scope);
        out += after;
    };
    switch (e.kind) {
    case Kind::Start:
    case Kind::End:
    case Kind::Limit:
    case Kind::Hint:
        appendPlain(out, " ", e.message, Escape::Code);
        messageShown = true;
        if (!e.args.empty()) out += ' ';
        renderList(out, e.args, 0, kArgString);
        break;
    case Kind::Get: {
        out += ' ';
        renderSubject(out, e);
        if (!e.results.empty() && e.results[0].text != e.target) renderResults(out, e.results);
        break;
    }
    case Kind::Set:
        out += ' ';
        renderSubject(out, e);
        if (!e.args.empty()) {
            out += " = ";
            renderValue(out, e.args[0], kArgString, 0);
        }
        break;
    case Kind::Call:
    case Kind::Unimplemented:
    case Kind::Load:
        renderCall(out, e, e.kind == Kind::Load ? kResultString * 2 : kArgString);
        renderResults(out, e.results);
        if (e.callbackId) id(" [", "]");
        break;
    case Kind::Return:
        out += ' ';
        renderSubject(out, e);
        if ((e.target == "task.wait" || e.target == "wait") && !e.results.empty()) {
            out += " -> ";
            renderShortNumbers(out, e.results);
        } else {
            renderResults(out, e.results);
        }
        if (e.callbackId) id(" -- the coroutine goes on as ");
        break;
    case Kind::Hook:
        renderCall(out, e, kArgString);
        renderResults(out, e.results);
        if (e.callbackId) id(" [", "]");
        break;
    case Kind::Library:
        if (e.member.empty()) {
            out += ' ';
            renderSubject(out, e);
            out += " loaded";
        } else {
            renderCall(out, e, kArgString);
        }
        break;
    case Kind::Connect:
        renderCall(out, e, kArgString);
        if (e.callbackId) id(" -> ");
        break;
    case Kind::Disconnect:
        id(" ");
        if (const size_t before = out.size(); renderSubject(out, " ", e) && std::string_view(out).substr(before) == " Disconnect") out.resize(before);
        break;
    case Kind::Enter:
        id(" ");
        if (isFrameSignal(e.target) && !e.args.empty()) {
            out += ' ';
            renderSubject(out, e);
            out += '(';
            renderShortNumbers(out, e.args);
            out += ')';
        } else if (!e.target.empty() || !e.member.empty()) {
            renderCall(out, e, kArgString);
        } else if (!e.args.empty()) {
            out += " (";
            renderList(out, e.args, 0, kArgString);
            out += ')';
        }
        break;
    case Kind::Leave:
        id(" ");
        renderSubject(out, " ", e);
        renderResults(out, e.results);
        break;
    case Kind::Http:
        appendPlain(out, " ", e.message.empty() || e.failed ? std::string_view() : std::string_view(e.message));
        messageShown = !e.failed;
        if (!e.args.empty()) {
            out += ' ';
            renderValue(out, e.args[0], kLongString, 0);
        }
        if (e.args.size() > 1 && !defaultHeaders(e.args[1])) {
            out += " headers ";
            renderValue(out, e.args[1], kArgString, 0);
        }
        if (e.args.size() > 2 && (!e.args[2].str.empty() || e.args[2].truncated)) {
            out += " body ";
            renderValue(out, e.args[2], kArgString, 0);
        }
        renderSubject(out, " via ", e);
        renderResponse(out, e.results);
        break;
    case Kind::Error:
        if (!e.args.empty() && e.args[0].type != Value::Type::String && e.args[0].type != Value::Type::Number)
            renderRaised(out, e.args[0]);
        else if (!e.message.empty())
            appendPlain(out, " ", e.message);
        else
            out += " (empty message)";
        messageShown = true;
        renderSubject(out, " in ", e);
        break;
    case Kind::Output:
        if (e.target == "warn") out.replace(out.size() - 5, 5, "WARN");
        else if (e.target == "error") out.replace(out.size() - 5, 5, "ERROR");
        if (!e.message.empty()) {
            appendPlain(out, " ", e.message);
        } else {
            out += ' ';
            renderList(out, e.args, 0, kLongString);
        }
        messageShown = true;
        break;
    case Kind::String:
        out += ' ';
        if (!e.args.empty()) {
            renderValue(out, e.args[0], kArgString, 0);
        } else {
            std::string_view shown = text::prefix(e.message, kArgString);
            appendQuoted(out, shown);
            if (shown.size() < e.message.size()) out += "...(" + std::to_string(e.message.size()) + ")";
            messageShown = true;
        }
        renderSubject(out, " via ", e);
        break;
    case Kind::Op:
        renderOperation(out, e);
        messageShown = true;
        break;
    case Kind::Repeat:
        if (e.callbackId || e.scope) id(" ");
        out += ' ';
        appendPlain(out, "", e.target.empty() ? std::string_view("a loop that waits") : text::prefix(e.target, 256));
        out += " ran ";
        appendCount(out, e.args.empty() ? 0 : uint64_t(e.args[0].number));
        out += !e.args.empty() && e.args[0].number == 1 ? " more time" : " more times";
        out += " like its runs above, values aside";
        break;
    case Kind::Use:
    case Kind::Window:
        appendPlain(out, " ", e.message);
        messageShown = true;
        break;
    }
    if (!messageShown) {
        if (e.failed && e.message.empty()) out += " !! (no error message)";
        else appendPlain(out, e.failed ? " !! " : " -- ", e.message);
    }
    if (e.synthetic) out += e.game ? " [game]" : " [explorer]";
    if (e.supposed && e.kind != Kind::Hint) out += " [supposed]";
    nameChunk(out);
    if (out.size() > kMaxLine) {
        out.resize(text::prefix(out, kMaxLine).size());
        out += "...";
    }
}

// LeakD Env Logger
void writeRecord(std::string& out, const Event& e) {
    out += '{';
    appendTime(out, e.time, [&](std::string& text) {
        text = '{';
        putNumber(text, "t", e.time);
        text.erase(0, 1);
    });
    size_t kind = static_cast<size_t>(e.kind);
    putString(out, "k", kind < std::size(kKindNames) ? kKindNames[kind] : "CALL");
    if (e.seq) putInteger(out, "seq", e.seq);
    if (e.scope) putInteger(out, "scope", e.scope);
    if (e.callbackId) putInteger(out, "cb", e.callbackId);
    if (!e.target.empty()) putString(out, "target", e.target);
    if (!isDefault(e.receiver)) {
        key(out, "recv");
        writeValue(out, e.receiver, 0);
    }
    if (!e.member.empty()) putString(out, "member", e.member);
    putValues(out, "args", e.args);
    putValues(out, "results", e.results);
    if (e.failed) {
        key(out, "failed");
        out += "true";
    }
    if (e.synthetic) {
        key(out, "synth");
        out += "true";
    }
    if (e.game) {
        key(out, "game");
        out += "true";
    }
    if (e.detached) {
        key(out, "co");
        out += "true";
    }
    if (e.supposed) {
        key(out, "supposed");
        out += "true";
    }
    if (e.library) putInteger(out, "lib", e.library);
    if (!e.message.empty()) putString(out, "msg", e.message);
    out += '}';
}

// by LeakD
}

std::string formatLine(const Event& e) {
    std::string out;
    writeLine(out, e);
    return out;
}

std::string toJson(const Event& e) {
    std::string out;
    writeRecord(out, e);
    return out;
}

bool fromJson(const std::string& line, Event& out) {
    std::optional<json::Value> j = json::parse(line);
    if (!j || j->type != json::Value::Type::Object || !j->find("t") || !j->find("k")) return false;
    Event e;
    std::string kind;
    if (!getNumber(*j, "t", e.time) || !getString(*j, "k", kind) || !parseName(kind, kKindNames, e.kind) ||
        !getInteger(*j, "seq", e.seq) ||
        !getInteger(*j, "scope", e.scope) || !getInteger(*j, "cb", e.callbackId) || !getInteger(*j, "lib", e.library) || !getString(*j, "target", e.target) ||
        !getString(*j, "member", e.member) || !readValues(*j, "args", e.args) || !readValues(*j, "results", e.results) ||
        !getBool(*j, "failed", e.failed) || !getBool(*j, "synth", e.synthetic) || !getBool(*j, "game", e.game) || !getBool(*j, "co", e.detached) || !getBool(*j, "supposed", e.supposed) ||
        !getString(*j, "msg", e.message))
        return false;
    if (const json::Value* receiver = j->find("recv")) {
        if (!readValue(*receiver, e.receiver, 0)) return false;
    }
    out = std::move(e);
    return true;
}

constexpr size_t kSharedBytes = 512 * 1024, kSharedEvents = 1000;

class Shares {
public:
    bool allows(const Event& e, const size_t (&used)[2], const size_t (&total)[2]) {
        if (e.kind == Kind::Start || e.kind == Kind::End || e.kind == Kind::Limit || e.kind == Kind::Hint || e.kind == Kind::Repeat) return true;
        if (e.kind == Kind::Leave)
            if (auto it = entered_.find(e.callbackId); it != entered_.end()) {
                if (--it->second == 0) entered_.erase(it);
                ++skipped_[size_t(e.kind)];
                return false;
            }
        const Use& kind = kinds_[size_t(e.kind)];
        bool allowed = true;
        seldom_ = false;
        for (int i = 0; i < 2 && allowed; ++i) {
            if (used[i] <= total[i] / 8 * 7 || total[i] < (i ? kSharedEvents : kSharedBytes)) continue;
            size_t left = total[i] - std::min(used[i], total[i]);
            if (kind.of[i] < left / 4) continue;
            auto it = members_.find(member(e));
            seldom_ = true;
            allowed = kind.seldom[i] < left / 4 && (it == members_.end() || it->second.of[i] < std::max<size_t>(left / 256, i ? 8 : 4096));
        }
        if (!allowed) ++skipped_[size_t(e.kind)];
        if (!allowed && e.kind == Kind::Enter) ++entered_[e.callbackId];
        return allowed;
    }
    void add(const Event& e, size_t bytes) {
        Use& kind = kinds_[size_t(e.kind)];
        kind.of[0] += bytes;
        ++kind.of[1];
        if (seldom_) {
            kind.seldom[0] += bytes;
            ++kind.seldom[1];
        }
        if (members_.size() < 100'000) {
            Use& use = members_[member(e)];
            use.of[0] += bytes;
            ++use.of[1];
        }
    }
    std::string skipped() const {
        std::string out;
        for (size_t i = 0; i < std::size(skipped_); ++i)
            if (skipped_[i])
                out += (out.empty() ? "" : ", ") + std::to_string(skipped_[i]) + " " + kKindNames[i];
        return out;
    }

// Discord: prostone_hel - leakd.fr
private:
    struct Use {
        size_t of[2] = {0, 0};
        size_t seldom[2] = {0, 0};
    };
    static uint64_t member(const Event& e) {
        std::string_view name = e.kind == Kind::Error || e.kind == Kind::Output || e.kind == Kind::String ? e.message
                                : e.member.empty()                                                       ? e.target
                                                                                                         : e.member;
        uint64_t hash = (14695981039346656037ull ^ uint64_t(e.kind)) * 1099511628211ull;
        for (char c : text::prefix(name, 48))
            if (c < '0' || c > '9') hash = (hash ^ static_cast<unsigned char>(c)) * 1099511628211ull;
        return hash;
    }
    Use kinds_[std::size(kKindNames)];
    std::unordered_map<uint64_t, Use> members_;
    bool seldom_ = false;
    std::unordered_map<uint32_t, size_t> entered_;
    size_t skipped_[std::size(kKindNames)] = {};
};

class LongTexts {
public:
    bool shorten(Event& e, size_t used, size_t logBytes) {
        if (logBytes < kSharedBytes) return false;
        plenty_ = logBytes / 16;
        most_ = logBytes / 4;
        long_ = used > logBytes / 2 ? kLong / 4 : kLong;
        mine_ = nullptr;
        const bool before = cut_;
        for (std::vector<Value>* values : {&e.args, &e.results})
            for (Value& v : *values) shorten(e, v, 0);
        if (!whole(e, e.message)) {
            size_t length = e.message.size();
            clampString(e.message, long_ / 4);
            e.message += "...(" + std::to_string(length) + ")";
        }
        return cut_ && !before;
    }

private:
    static constexpr size_t kLong = 2048;

    void shorten(const Event& e, Value& v, int depth) {
        if (v.type == Value::Type::Function || depth >= kMaxNesting) return;
        if (!whole(e, v.str)) {
            if (v.type == Value::Type::String && v.recipe.empty() && !v.truncated) v.recipe = stringRecipe(v.str);
            if (v.recipe.size() > kLong) v.recipe.clear();
            v.length = std::max(v.length, v.str.size());
            if (v.type == Value::Type::String) v.id = again_;
            if (!again_ && !v.truncated && v.recipe.empty()) v.whole = whole::keep(v.str);
            clampString(v.str, long_ / 4);
            v.truncated = true;
            if (std::optional<std::string> derived = derivedText(v)) v.text = std::move(*derived);
        }
        if (v.same || v.entries.empty() || longestOf(v.entries) < long_) return;
        for (auto& [k, item] : v.entries) {
            shorten(e, k, depth + 1);
            shorten(e, item, depth + 1);
        }
    }

// by LeakD - leakd.fr
    bool whole(const Event& e, const std::string& text) {
        if (text.size() < long_) return true;
        const uint64_t hash = textHash(text);
        const bool known = seen_.contains(hash);
        again_ = known ? hash : 0;
        if (roomFor(e, text, known)) {
            if (!known && seen_.size() < 200'000) seen_.insert(hash);
            bytes_ += text.size();
            return true;
        }
        cut_ = true;
        return false;
    }

    bool roomFor(const Event& e, const std::string& text, bool known) {
        if (bytes_ + text.size() > plenty_ && known) return false;
        if (bytes_ + text.size() > most_) {
            if (!mine_) mine_ = &members_[std::string(kKindNames[size_t(e.kind)]) + std::string(text::prefix(e.member.empty() ? e.target : e.member, 48))];
            if (bytes_ + text.size() > 2 * most_ || *mine_ + text.size() > most_ / 64 || members_.size() > 10'000) return false;
            *mine_ += text.size();
        }
        return true;
    }

    size_t bytes_ = 0;
    size_t plenty_ = 0, most_ = 0, long_ = kLong;
    bool cut_ = false;
    uint64_t again_ = 0;
    std::unordered_set<uint64_t> seen_;
    std::unordered_map<std::string, size_t> members_;
    size_t* mine_ = nullptr;
};

constexpr size_t kSameBytes = 4096;

class PlainOperation {
public:
    bool write(const Event& e, std::string* line, std::string* record) {
        if (e.target.empty() || e.member.size() > 16 || e.synthetic || e.game || e.detached || e.supposed || e.seq || e.callbackId || !isDefault(e.receiver) ||
            e.args.size() > kValues || e.results.size() > kValues)
            return false;
        size_t texts = e.target.size() * (e.args.size() + 1) + 2 * e.message.size();
        for (const std::vector<Value>* values : {&e.args, &e.results})
            for (const Value& v : *values) {
                if (!plain(v)) return false;
                texts += v.text.size() + v.str.size();
            }
        if (texts > kTexts || !plain(e.target) || !plain(e.member) || !plain(e.message)) return false;
        if (std::memcmp(&time_, &e.time, sizeof time_) != 0) {
            time_ = e.time;
            lineStart_ = "[";
            char buf[400];
            auto [end, ec] = std::to_chars(buf, buf + sizeof buf, e.time, std::chars_format::fixed, 3);
            lineStart_ += ec == std::errc() ? std::string(buf, end) : "?";
            lineStart_ += "] ";
            recordStart_ = "{";
            putNumber(recordStart_, "t", e.time);
            recordStart_ += ",\"k\":\"OP\"";
            if (lineStart_.size() + recordStart_.size() > kStart) return false;
        }
        if (line) writeLine(*line, e);
        if (record) writeRecord(*record, e);
        return true;
    }

// leakd.fr
private:
    static constexpr size_t kValues = 8, kTexts = 1500, kStart = 100;
    static constexpr size_t kRoom = kTexts + kStart + 2 * kValues * 120 + 200;

    char buffer_[kRoom];
    char* at_ = buffer_;
    double time_ = std::nan("");
    std::string lineStart_, recordStart_;

    static bool plain(std::string_view s) { return text::plainRun(s, 0) == s.size(); }
    static bool plain(const Value& v) {
        if (v.id || v.same || v.levels || v.width || v.truncated || v.closure || v.stringable || !v.recipe.empty() || !v.entries.empty()) return false;
        switch (v.type) {
        case Value::Type::String: return v.str.size() <= kArgString && plain(v.str) && textDerives(v) && v.number == 0 && !std::signbit(v.number);
        case Value::Type::Buffer: return false;
        case Value::Type::Number:
        case Value::Type::Boolean: return v.str.empty() && !v.text.empty() && plain(v.text);
        default: return v.str.empty() && !v.text.empty() && plain(v.text) && v.number == 0 && !std::signbit(v.number);
        }
    }

    void put(std::string_view s) {
        std::memcpy(at_, s.data(), s.size());
        at_ += s.size();
    }
    template <class T>
    void number(T n) { at_ = std::to_chars(at_, buffer_ + kRoom, n).ptr; }

    void writeLine(std::string& out, const Event& e) {
        at_ = buffer_;
        put(lineStart_);
        if (e.scope) {
            put("  #");
            number(e.scope);
            put(" ");
        }
        if (e.member.empty()) {
            put("OP ");
            if (e.args.size() == 1) put(e.target);
            for (size_t i = 0; i < e.args.size(); ++i) {
                if (i) {
                    put(" ");
                    put(e.target);
                    put(" ");
                }
                shown(e.args[i]);
            }
        } else {
            for (char c : e.member) *at_++ = c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : c;
            put(" ");
            put(e.target);
            put("(");
            list(e.args);
            put(")");
        }
        if (!e.results.empty()) {
            put(" -> ");
            list(e.results);
        }
        if (e.failed) put(" !!");
        if (!e.message.empty()) {
            put("  (");
            put(e.message);
            put(")");
        }
        out.assign(buffer_, size_t(at_ - buffer_));
    }
    void list(const std::vector<Value>& values) {
        for (size_t i = 0; i < values.size(); ++i) {
            if (i) put(", ");
            shown(values[i]);
        }
    }
    void shown(const Value& v) { put(v.type == Value::Type::Boolean ? (v.number != 0 ? "true" : "false") : std::string_view(v.text)); }

// by Prostone
    void writeRecord(std::string& out, const Event& e) {
        at_ = buffer_;
        put(recordStart_);
        if (e.scope) {
            put(",\"scope\":");
            number(e.scope);
        }
        member(",\"target\":\"", e.target);
        if (!e.member.empty()) member(",\"member\":\"", e.member);
        values(",\"args\":[", e.args);
        values(",\"results\":[", e.results);
        if (e.failed) put(",\"failed\":true");
        if (!e.message.empty()) member(",\"msg\":\"", e.message);
        put("}");
        out.assign(buffer_, size_t(at_ - buffer_));
    }
    void member(std::string_view start, std::string_view text) {
        put(start);
        put(text);
        put("\"");
    }
    void values(std::string_view start, const std::vector<Value>& list) {
        if (list.empty()) return;
        put(start);
        for (size_t i = 0; i < list.size(); ++i) {
            if (i) put(",");
            value(list[i]);
        }
        put("]");
    }
    void value(const Value& v) {
        put("{");
        const char* before = v.type == Value::Type::Nil ? "\"" : ",\"";
        if (v.type != Value::Type::Nil) member("\"ty\":\"", kTypeNames[size_t(v.type)]);
        if (v.type != Value::Type::String) {
            put(before);
            member("text\":\"", v.text);
        } else if (!v.str.empty()) {
            member(",\"s\":\"", v.str);
        }
        if (v.number != 0 || std::signbit(v.number)) {
            put(",\"n\":");
            if (std::isnan(v.number)) put("\"nan\"");
            else if (std::isinf(v.number)) put(v.number > 0 ? "\"inf\"" : "\"-inf\"");
            else if (std::fabs(v.number) < 100'000 && v.number == int(v.number) && v.number != 0) number(int(v.number));
            else number(v.number);
        }
        if (v.length) {
            put(",\"len\":");
            number(v.length);
        }
        put("}");
    }
};

// made by Prostone - leakd.fr
struct Logger::Impl {
    Options options;
    std::FILE* textFile = nullptr;
    std::FILE* jsonFile = nullptr;
    size_t textBytes = 0, jsonBytes = 0, keptBytes = 0;
    size_t operationBytes = 0;
    Shares shares;
    LongTexts texts;
    bool shared = false;
    bool full = false;
    Compactor compact;
    Downloads downloads;
    Outcome outcome;
    std::optional<HttpStore> record;
    Pace pace;
    PlainOperation plain;
    Counted counted;
    std::vector<Event> due;
    bool dirty = false;
    uint64_t serial = 0;
    std::string line, json;
    std::string compacted;
    std::vector<Entries> tables;
    struct Idle {
        unsigned row = 0;
        uint64_t passed = 0;
    };
    std::unordered_map<uint32_t, Idle> idles;
    bool idle(Event& e, Events& events) {
        constexpr size_t kMany = 20'000;
        constexpr unsigned kRow = 3;
        if (e.kind == Kind::Enter) {
            if (auto it = idles.find(e.callbackId); it != idles.end() && it->second.passed) {
                Value passed;
                passed.type = Value::Type::Number;
                passed.number = double(std::exchange(it->second.passed, 0));
                e.results.assign(1, std::move(passed));
            }
            return false;
        }
        if (e.kind != Kind::Leave || events.size() < kMany)
            return false;
        const Event& last = events.back();
        if (last.kind != Kind::Enter || last.callbackId != e.callbackId || !last.message.empty() || last.synthetic || last.receiver.type != Value::Type::Nil || e.failed ||
            !e.message.empty() || !e.results.empty()) {
            if (auto it = idles.find(e.callbackId); it != idles.end())
                it->second.row = 0;
            return false;
        }
        Idle& now = idles[e.callbackId];
        if (++now.row <= kRow)
            return false;
        now.passed = 1 + (last.results.empty() ? 0 : uint64_t(last.results[0].number));
        events.pop_back();
        return true;
    }
    std::thread flusher;
    std::condition_variable wake;
    bool closing = false;

// LeakD Env Logger
    ~Impl() {
        {
            std::lock_guard lock(logMutex());
            closing = true;
        }
        wake.notify_all();
        if (flusher.joinable())
            flusher.join();
        std::string rest;
        if (options.fold)
            compact.finish(rest);
        writeText(rest);
        flushFiles();
        if (textFile) std::fclose(textFile);
        if (jsonFile) std::fclose(jsonFile);
    }

    void startFlusher() {
        flusher = std::thread([this] {
            std::unique_lock lock(logMutex());
            while (!closing) {
                wake.wait_for(lock, std::chrono::milliseconds(20));
                if (dirty)
                    flushFiles();
            }
        });
    }

    bool wantsText() const { return textFile || options.toStdout; }

    void flushFiles() {
        if (options.toStdout) std::fflush(stdout);
        if (textFile) std::fflush(textFile);
        if (jsonFile) std::fflush(jsonFile);
        dirty = false;
    }

    void writeText(const std::string& text) {
        if (text.empty()) return;
        if (options.toStdout) std::fwrite(text.data(), 1, text.size(), stdout);
        if (textFile) std::fwrite(text.data(), 1, text.size(), textFile);
        textBytes += text.size();
        dirty = true;
    }

// by LeakD
    void render(const Event& event) {
        line.clear();
        json.clear();
        if (wantsText()) {
            writeLine(line, event);
            line += '\n';
        }
        if (jsonFile) {
            writeRecord(json, event);
            json += '\n';
        }
    }

    void writeOperation(const Event& event) {
        const bool hidden = options.fold && event.quiet;
        line.clear();
        json.clear();
        if (plain.write(event, wantsText() && !hidden ? &line : nullptr, jsonFile ? &json : nullptr)) {
            if (!line.empty()) line += '\n';
            if (!json.empty()) json += '\n';
        } else {
            render(event);
            if (hidden) line.clear();
        }
        if (operationBytes + line.size() + json.size() > options.maxBytes / 2) return;
        operationBytes += line.size() + json.size();
        size_t counted = textBytes;
        writeText(line);
        textBytes = counted;
        if (jsonFile) {
            std::fwrite(json.data(), 1, json.size(), jsonFile);
            dirty = true;
        }
        if (dirty && pace.now())
            flushFiles();
    }

    static uint64_t contents(const Entries& entries, uint64_t h) {
        const auto mix = [&](uint64_t word) { h = (h ^ word) * 1099511628211ull; h ^= h >> 32; };
        const auto one = [&](const Value& v) {
            mix(uint64_t(v.type) | uint64_t(v.closure) << 8 | uint64_t(v.stringable) << 9 | uint64_t(v.truncated) << 10);
            mix(textHash(v.text));
            mix(textHash(v.str));
            mix(std::bit_cast<uint64_t>(v.number));
            mix(v.id);
            mix(v.length);
            mix(v.entries.size());
            if (!v.entries.empty()) h = contents(v.entries, h);
        };
        for (const auto& [key, item] : entries.list()) one(key), one(item);
        return h;
    }
    std::unordered_map<uint64_t, uint64_t> said;
    void look(Event& event) {
        tables.clear();
        eachValue(event, [&](Value& v) {
            settle(v);
            const Entries::Held* held = v.entries.held();
            if (!held || !held->settled) return;
            if (held->logger != serial && held->bytes >= kSameBytes && options.count)
                if (const auto it = said.find(contents(v.entries, 1)); it != said.end())
                    v.entries.held()->logger = serial, v.entries.held()->seq = it->second;
            if (held->logger != serial) tables.push_back(v.entries);
            else v.same = held->seq;
        });
    }
    size_t weigh() const {
        size_t n = 0;
        for (const Entries& table : tables) n += table.held()->bytes;
        return n;
    }
    void hold(const Event& event) {
        for (const Entries& table : tables) {
            table.held()->logger = serial;
            table.held()->seq = table.held()->bytes >= kSameBytes ? event.seq : 0;
            if (options.count && table.held()->seq && said.size() < 100'000) said.emplace(contents(table, 1), event.seq);
        }
    }

// Discord: prostone_hel - leakd.fr
    void write(const Event& event) {
        if (!options.fold) {
            writeText(line);
        } else if (!line.empty()) {
            compacted.clear();
            compact.add(event, line, compacted);
            writeText(compacted);
        }
        if (jsonFile) {
            std::fwrite(json.data(), 1, json.size(), jsonFile);
            dirty = true;
        }
        jsonBytes += json.size();
        if (dirty && pace.now())
            flushFiles();
    }

    std::string store(const Event& event) {
        if (!record || event.kind != Kind::Http || event.failed || event.args.empty() || event.results.size() < 2 ||
            event.results[1].str != "live")
            return {};
        const Value* status = entry(event.results[0], "StatusCode");
        const Value* body = entry(event.results[0], "Body");
        const Value* headers = entry(event.results[0], "Headers");
        const Value& url = event.args[0];
        if (!status || !body || body->truncated || url.truncated)
            return "not recorded: the response was too large";
        std::vector<std::pair<std::string, std::string>> kept;
        if (headers)
            for (const auto& [name, value] : headers->entries)
                if (name.type == Value::Type::String && value.type == Value::Type::String)
                    kept.emplace_back(name.str, value.str);
        std::string error;
        if (!record->save(url.str, event.message, int(status->number), kept, body->str, error))
            return error;
        return {};
    }
};

static uint64_t nextSerial() {
    static std::atomic<uint64_t> last{0};
    return ++last;
}

Logger::Logger() {
    forgetRecipes();
}
Logger::~Logger() = default;

// by LeakD - leakd.fr
bool Logger::full() const {
    std::lock_guard lock(logMutex());
    return impl_ && impl_->full;
}

bool Logger::open(const Options& options, std::string& error) {
    std::unique_ptr<Impl> previous;
    auto next = std::make_unique<Impl>();
    next->options = options;
    next->serial = nextSerial();
    if (!options.textPath.empty() && options.textPath == options.jsonlPath) {
        error = "the text log and the JSON Lines log cannot be the same file";
        return false;
    }
    auto create = [&](const std::string& path, std::FILE*& file) {
        if (path.empty()) return true;
        file = text::openFile(path, "wb");
        if (!file) error = "cannot create log file '" + path + "': " + std::strerror(errno);
        else std::setvbuf(file, nullptr, _IOFBF, 1 << 18);
        return file != nullptr;
    };
    if (!create(options.textPath, next->textFile) || !create(options.jsonlPath, next->jsonFile)) return false;
    if (!options.httpRecord.empty()) {
        next->record.emplace();
        if (!next->record->open(options.httpRecord, error)) return false;
    }
    if (next->textFile || next->jsonFile || options.toStdout)
        next->startFlusher();
    {
        std::lock_guard lock(logMutex());
        previous = std::move(impl_);
        impl_ = std::move(next);
        counts_ = options.count;
        events_ = {};
        count_ = 0;
    }
    return true;
}

void Logger::emit(Event&& event) {
    if (!enabled) return;
    std::unique_lock lock(logMutex());
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
        impl_->options.toStdout = false;
        impl_->serial = nextSerial();
    }
    Impl& sink = *impl_;
    if (event.kind == Kind::Op) {
        if (sink.full || (event.quiet && sink.options.fold && !sink.jsonFile)) return;
        secrets::hide(event);
        clampEvent(event);
        return sink.writeOperation(event);
    }
    if (!counts_) return write(std::move(event));
    if (sink.full || (!sink.options.reads && event.kind == Kind::Get)) return;
    sink.counted.take(std::move(event), sink.due);
    for (Event& e : sink.due) write(std::move(e));
    sink.due.clear();
}

// leakd.fr
void Logger::begins(const Turn& turn) {
    if (!counts_) return;
    std::lock_guard lock(logMutex());
    impl_->counted.begins(turn);
}

void Logger::ends(double time) {
    if (!counts_) return;
    std::lock_guard lock(logMutex());
    impl_->counted.ends(time, impl_->due);
    for (Event& e : impl_->due) write(std::move(e));
    impl_->due.clear();
}

void Logger::write(Event&& event) {
    Impl& sink = *impl_;
    std::string notRecorded = sink.store(event);
    if (sink.full || (!sink.options.reads && event.kind == Kind::Get)) return;
    sink.look(event);
    secrets::hide(event);
    clampEvent(event);
    std::string hint;
    sink.downloads.note(event, hint);
    std::vector<std::string> notes;
    sink.outcome.note(event, notes);
    if (!notRecorded.empty())
        hint = notRecorded;

    const std::string &line = sink.line, &record = sink.json;
    const size_t max = sink.options.maxBytes;
    auto over = [&](size_t used, size_t more) { return more && used + more + kLimitReserve > max; };
    const char* reached = nullptr;
    size_t kept = 0;
    const size_t maxEvents = keep_ ? std::min(sink.options.maxEvents, sink.options.maxKept) : sink.options.maxEvents;
    const size_t usedBytes = std::max({sink.textBytes, sink.jsonBytes, sink.keptBytes});
    if (sink.options.share && !sink.shares.allows(event, {usedBytes, count_}, {max, maxEvents})) {
        if (std::exchange(sink.shared, true)) return;
        const double at = event.time;
        event = Event{};
        event.time = at;
        event.kind = Kind::Hint;
        sink.tables.clear();
        event.message = "the log is filling up with the same things: from here on, of those only what is new is recorded";
        hint.clear();
        notes.clear();
    }
    if (sink.texts.shorten(event, usedBytes, max) && hint.empty())
        hint = "the log holds many long texts: from here on, one that is already in it is cut to its beginning (every call is still recorded)";
    if (count_ >= maxEvents) {
        reached = "maxEvents";
    } else {
        sink.render(event);
        if (keep_) kept = payload(event) + sink.weigh();
        if (over(sink.textBytes, line.size()) || over(sink.jsonBytes, record.size()) || over(sink.keptBytes, kept))
            reached = "maxBytes";
    }
    if (reached) {
        sink.full = true;
        Event limit;
        limit.kind = Kind::Limit;
        limit.time = event.time;
        size_t bound = std::strcmp(reached, "maxEvents") == 0 ? maxEvents : max;
        limit.message = std::string("log limit reached (") + reached + " = " + std::to_string(bound) +
                        "), later events are not recorded";
        event = std::move(limit);
        kept = 0;
        sink.tables.clear();
        sink.render(event);
    }
    double time = event.time;
    Kind kind = event.kind;
    auto keep = [&](Event&& e) {
        try {
            events_.push_back(std::move(e));
        } catch (const std::bad_alloc&) {
            if (events_.size() < 16)
                throw;
            events_.shorten(events_.size() - 8);
            Event last;
            last.kind = Kind::Limit;
            last.time = time;
            last.message = "no memory left, later events are not recorded";
            events_.push_back(std::move(last));
            sink.full = true;
        }
    };
    auto say = [&] {
        Event told;
        told.kind = Kind::Hint;
        told.time = time;
        told.message = std::move(hint);
        hint.clear();
        sink.render(told);
        sink.write(told);
        ++count_;
        if (keep_) keep(std::move(told));
    };
    auto sayNotes = [&] {
        for (std::string& note : std::exchange(notes, {})) {
            hint = std::move(note);
            say();
        }
    };
    if (kind == Kind::End && !hint.empty() && !sink.full)
        say();
    if (kind == Kind::End && !sink.full)
        sayNotes();
    if (kind == Kind::End && !sink.full)
        if (std::string skipped = sink.shares.skipped(); !skipped.empty()) {
            hint = "the log was filling up with the same things: not recorded: " + skipped + " (--max-log-mb, --max-events)";
            say();
        }
    if (kind == Kind::End) sink.render(event);
    sink.shares.add(event, std::max({line.size(), record.size(), kept}));
    sink.hold(event);
    sink.write(event);
    const bool idle = keep_ && sink.idle(event, events_);
    if (!idle) sink.keptBytes += kept;
    ++count_;
    if (keep_ && !idle) keep(std::move(event));
    if (!hint.empty() && !sink.full)
        say();
    if (!sink.full)
        sayNotes();
}

// by Prostone
void Logger::flush() {
    std::lock_guard lock(logMutex());
    if (impl_) impl_->flushFiles();
}

std::string Logger::downloadedFrom(const Value& source) const { return impl_ ? impl_->downloads.from(source) : std::string(); }
void Logger::writeHeld() {
    std::unique_lock lock(logMutex(), std::try_to_lock);
    if (!lock.owns_lock() || !impl_ || !counts_) return;
    impl_->counted.stop(impl_->due);
    for (Event& e : impl_->due) write(std::move(e));
    impl_->due.clear();
    impl_->flushFiles();
}

void Logger::flushOnCrash() {
    std::unique_lock lock(logMutex(), std::try_to_lock);
    if (lock.owns_lock() && impl_) impl_->flushFiles();
}

}
