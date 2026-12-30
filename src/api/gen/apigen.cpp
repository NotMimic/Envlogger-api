// LeakD Env Logger - by Prostone - leakd.fr
#include "core/json.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using rbx::json::Value;

namespace {

[[noreturn]] void die(const std::string& message) { throw std::runtime_error(message); }

const Value& need(const Value& v, std::string_view key) {
    const Value* found = v.find(key);
    if (!found) die("missing field " + std::string(key));
    return *found;
}

const std::string& str(const Value& v) {
    if (v.type != Value::Type::String) die("expected a string");
    return v.string;
}

std::string lit(std::string_view s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c >= 0x20 && c < 0x7F) {
            out += static_cast<char>(c);
        } else {
            out += '\\';
            out += static_cast<char>('0' + (c >> 6));
            out += static_cast<char>('0' + ((c >> 3) & 7));
            out += static_cast<char>('0' + (c & 7));
        }
    }
    return out + '"';
}

// Discord: prostone_hel - leakd.fr
std::string valueType(const Value& v) {
    if (v.type == Value::Type::Array) return "{C::Group, \"Tuple\"}";
    const std::string& category = str(need(v, "Category"));
    if (category != "Primitive" && category != "DataType" && category != "Enum" && category != "Class" && category != "Group")
        die("unknown type category " + category);
    return "{C::" + category + ", " + lit(str(need(v, "Name"))) + "}";
}

std::string security(const Value& v) {
    static const std::map<std::string, std::string> names = {
        {"None", "S::None"}, {"LocalUserSecurity", "S::LocalUser"}, {"PluginSecurity", "S::Plugin"},
        {"RobloxScriptSecurity", "S::RobloxScript"}, {"RobloxSecurity", "S::Roblox"},
        {"NotAccessibleSecurity", "S::NotAccessible"}};
    auto it = names.find(str(v));
    if (it == names.end()) die("unknown security " + v.string);
    return it->second;
}

std::string flags(const Value& owner, const std::map<std::string, std::string>& bits, std::string* preferred = nullptr) {
    std::string out;
    if (const Value* tags = owner.find("Tags")) {
        for (const Value& tag : tags->array) {
            if (tag.type == Value::Type::Object) {
                if (preferred) *preferred = str(need(tag, "PreferredDescriptorName"));
                continue;
            }
            auto it = bits.find(str(tag));
            if (it == bits.end()) die("unknown tag " + tag.string);
            if (it->second.empty()) continue;
            if (!out.empty()) out += " | ";
            out += it->second;
        }
    }
    return out.empty() ? "0" : out;
}

const std::map<std::string, std::string> kMemberTags = {
    {"Deprecated", "kDeprecated"}, {"Hidden", "kHidden"}, {"NotScriptable", "kNotScriptable"}, {"ReadOnly", "kReadOnly"},
    {"NotReplicated", "kNotReplicated"}, {"Yields", "kYields"}, {"CanYield", "kCanYield"}, {"NoYield", "kNoYield"},
    {"CustomLuaState", "kCustomLuaState"}, {"NotBrowsable", "kNotBrowsable"}, {"WriteOnly", "kWriteOnly"}};

const std::map<std::string, std::string> kClassTags = {
    {"NotCreatable", "kNotCreatable"}, {"Service", "kService"}, {"NotReplicated", "kClassNotReplicated"},
    {"Deprecated", "kClassDeprecated"}, {"NotBrowsable", "kClassNotBrowsable"}, {"PlayerReplicated", ""}};

// by LeakD - leakd.fr
const std::set<std::string> kAbsent = {
    "StarterPlayer.ClearDefaults", "Humanoid.CacheDefaults", "TestService.isFeatureEnabled", "InsertService.LoadPackageAssetAsync"};

std::string capability(const Value& member) {
    const Value* caps = member.find("Capabilities");
    if (!caps || caps->isNull()) return "nullptr";
    if (caps->type == Value::Type::Object) caps = caps->find("Read");
    if (!caps) return "nullptr";
    if (caps->type != Value::Type::Array) die("unexpected Capabilities");
    return caps->array.empty() ? "nullptr" : lit(str(caps->array.front()));
}

std::string cloudBits(const Value& member) {
    const Value* caps = member.find("Capabilities");
    if (!caps || caps->isNull()) return "";
    auto names = [](const Value* list, const char* name) {
        if (list && list->type == Value::Type::Array)
            for (const Value& cap : list->array)
                if (cap.type == Value::Type::String && cap.string == name) return true;
        return false;
    };
    if (caps->type != Value::Type::Object)
        return std::string(names(caps, "PluginOrOpenCloud") ? " | kCloudRead" : "") +
               (names(caps, "InternalTest") ? " | kInternalTest" : "");
    std::string out;
    if (names(caps->find("Read"), "PluginOrOpenCloud")) out += " | kCloudRead";
    if (names(caps->find("Write"), "PluginOrOpenCloud")) out += " | kCloudWrite";
    if (names(caps->find("Read"), "InternalTest")) out += " | kInternalTest";
    return out;
}

struct Emitter {
    std::ostringstream arrays;
    std::map<std::string, std::string> paramArrays;

    std::string params(const Value* list) {
        if (!list || list->array.empty()) return "nullptr, 0";
        std::string body;
        for (const Value& p : list->array) {
            const Value* def = p.find("Default");
            body += "{" + lit(str(need(p, "Name"))) + ", " + valueType(need(p, "Type")) + ", "
                + (def ? lit(str(*def)) : "nullptr") + "},\n";
        }
        auto [it, added] = paramArrays.try_emplace(body, "p" + std::to_string(paramArrays.size()));
        if (added) arrays << "const Param " << it->second << "[] = {\n" << body << "};\n";
        return it->second + ", " + std::to_string(list->array.size());
    }

// leakd.fr
    std::string member(const Value& m) {
        const std::string& kind = str(need(m, "MemberType"));
        std::string type, read, write, def = "nullptr";
        const Value& sec = need(m, "Security");
        if (sec.type == Value::Type::Object) {
            read = security(need(sec, "Read"));
            write = security(need(sec, "Write"));
        } else {
            read = write = security(sec);
        }
        if (kind == "Property") {
            type = valueType(need(m, "ValueType"));
            if (const Value* d = m.find("Default"); d && !str(*d).starts_with("__api_dump_")) def = lit(d->string);
        } else if (kind == "Function" || kind == "Callback") {
            type = valueType(need(m, "ReturnType"));
        } else if (kind == "Event") {
            type = "{C::DataType, \"RBXScriptSignal\"}";
        } else {
            die("unknown member type " + kind);
        }
        std::string preferred;
        const std::string bits = flags(m, kMemberTags, &preferred) + cloudBits(m);
        return "{K::" + kind + ", " + lit(str(need(m, "Name"))) + ", " + type + ", " + read + ", " + write + ", " + bits + ", "
            + def + ", " + params(m.find("Parameters")) + ", " + capability(m) + ", "
            + (preferred.empty() ? "nullptr" : lit(preferred)) + "},\n";
    }
};

template <class Name>
std::vector<const Value*> sortedByName(const std::vector<Value>& list, Name name) {
    std::vector<const Value*> out;
    for (const Value& v : list) out.push_back(&v);
    std::sort(out.begin(), out.end(), [&](const Value* a, const Value* b) { return name(*a) < name(*b); });
    for (size_t i = 1; i < out.size(); ++i)
        if (name(*out[i - 1]) == name(*out[i])) die("duplicate name " + name(*out[i]));
    return out;
}

const std::string& nameOf(const Value& v) { return str(need(v, "Name")); }

std::string pointers(const std::string& name, const std::vector<std::string>& addresses) {
    std::string out = "const Member* const " + name + "[] = {\n";
    for (const std::string& address : addresses) out += address;
    return out + "};\nconst size_t " + name + "Count = " + std::to_string(addresses.size()) + ";\n";
}

// by Prostone
std::string generate(const Value& dump, const std::string& version) {
    const auto classes = sortedByName(need(dump, "Classes").array, nameOf);
    const auto enums = sortedByName(need(dump, "Enums").array, nameOf);
    if (classes.empty() || enums.empty()) die("empty dump");

    std::map<std::string, size_t> classIndex;
    for (size_t i = 0; i < classes.size(); ++i) classIndex[nameOf(*classes[i])] = i;

    Emitter emit;
    std::ostringstream classTable, enumTable, indexTable;
    std::vector<std::string> unsaved, unloaded;
    for (size_t i = 0; i < classes.size(); ++i) {
        const Value& c = *classes[i];
        std::string super = "nullptr";
        if (const std::string& s = str(need(c, "Superclass")); s != "<<<ROOT>>>") {
            auto it = classIndex.find(s);
            if (it == classIndex.end()) die("unknown superclass " + s);
            super = "&classes[" + std::to_string(it->second) + "]";
        }
        auto members = sortedByName(need(c, "Members").array, nameOf);
        std::erase_if(members, [&](const Value* m) { return kAbsent.count(str(need(c, "Name")) + "." + str(need(*m, "Name"))) != 0; });
        std::string body;
        for (size_t j = 0; j < members.size(); ++j) {
            const Value& m = *members[j];
            body += emit.member(m);
            if (const Value* files = m.find("Serialization")) {
                const std::string address = "&m" + std::to_string(i) + "[" + std::to_string(j) + "],\n";
                if (!files->getBool("CanSave", true)) unsaved.push_back(address);
                if (!files->getBool("CanLoad", true)) unloaded.push_back(address);
            }
        }
        std::string array = "nullptr";
        if (!members.empty()) {
            array = "m" + std::to_string(i);
            emit.arrays << "const Member " << array << "[] = {\n" << body << "};\n";
        }
        classTable << "{" << lit(nameOf(c)) << ", " << super << ", " << flags(c, kClassTags) << ", " << array << ", "
                   << members.size() << "},\n";
    }

    for (size_t i = 0; i < enums.size(); ++i) {
        const Value& e = *enums[i];
        const std::vector<Value>& items = need(e, "Items").array;
        if (items.size() > 0xFFFF) die("too many items in " + nameOf(e));
        if (items.empty()) {
            enumTable << "{" << lit(nameOf(e)) << ", nullptr, 0},\n";
            indexTable << "{nullptr, 0, nullptr},\n";
            continue;
        }
        const std::string id = std::to_string(i);

// made by Prostone - leakd.fr
        std::vector<std::pair<std::string, size_t>> names;
        std::vector<std::pair<long long, size_t>> values;
        emit.arrays << "const EnumItem i" << id << "[] = {\n";
        for (size_t j = 0; j < items.size(); ++j) {
            const Value& item = items[j];
            const long long value = item.getInt("Value", -1);
            if (value < 0 || value > 0x7FFFFFFF) die("unexpected item value in " + nameOf(e));
            bool deprecated = false;
            if (const Value* tags = item.find("Tags"))
                for (const Value& tag : tags->array) deprecated |= tag.type == Value::Type::String && tag.string == "Deprecated";
            emit.arrays << "{" << lit(nameOf(item)) << ", " << value << ", " << (deprecated ? "true" : "false") << "},\n";
            names.emplace_back(nameOf(item), j);
            values.emplace_back(value, j);
            if (const Value* legacy = item.find("LegacyNames"))
                for (const Value& old : legacy->array) names.emplace_back(str(old), j);
        }
        emit.arrays << "};\n";

        std::sort(names.begin(), names.end());
        std::sort(values.begin(), values.end());
        emit.arrays << "const NameEntry n" << id << "[] = {\n";
        for (size_t k = 0; k < names.size(); ++k) {
            if (k && names[k - 1].first == names[k].first) die("ambiguous item name " + names[k].first + " in " + nameOf(e));
            emit.arrays << "{" << lit(names[k].first) << ", " << names[k].second << "},\n";
        }
        emit.arrays << "};\nconst uint16_t v" << id << "[] = {";
        for (const auto& [value, j] : values) emit.arrays << j << ",";
        emit.arrays << "};\n";

        enumTable << "{" << lit(nameOf(e)) << ", i" << id << ", " << items.size() << "},\n";
        indexTable << "{n" << id << ", " << names.size() << ", v" << id << "},\n";
    }

    std::ostringstream out;
    out << "// Generated by rbx_apigen from the official API dump. Do not edit.\n"
           "#include \"api/api_tables.h\"\n\n"
           "namespace rbx::api::tables {\n"
           "namespace {\n"
           "using C = TypeCategory;\n"
           "using K = MemberKind;\n"
           "using S = Security;\n"
        << emit.arrays.str()
        << "} // namespace\n\n"
        << "const Class classes[" << classes.size() << "] = {\n" << classTable.str() << "};\n"
        << "const size_t classCount = " << classes.size() << ";\n"
        << pointers("unsaved", unsaved) << pointers("unloaded", unloaded)
        << "const Enum enums[" << enums.size() << "] = {\n" << enumTable.str() << "};\n"
        << "const EnumIndex enumIndex[" << enums.size() << "] = {\n" << indexTable.str() << "};\n"
        << "const size_t enumCount = " << enums.size() << ";\n"
        << "const char* const version = " << lit(version) << ";\n"
        << "} // namespace rbx::api::tables\n";
    return out.str();
}

// LeakD Env Logger
std::string readFile(const char* path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) die(std::string("cannot read ") + path);
    std::ostringstream content;
    content << in.rdbuf();
    return content.str();
}

}

int main(int argc, char** argv) {
    if (argc != 4) {
        std::fputs("usage: rbx_apigen <Full-API-Dump.json> <VERSION.txt> <output.cpp>\n", stderr);
        return 2;
    }
    try {
        std::string error;
        const auto dump = rbx::json::parse(readFile(argv[1]), &error);
        if (!dump) die(error);

        const std::string versionFile = readFile(argv[2]);
        const std::string_view key = "roblox_version=";
        const size_t at = versionFile.find(key);
        if (at == std::string::npos) die("no roblox_version in VERSION.txt");
        const size_t begin = at + key.size();
        const std::string version = versionFile.substr(begin, versionFile.find_first_of("\r\n", begin) - begin);

        const std::string code = generate(*dump, version);
        std::ofstream out(argv[3], std::ios::binary);
        out << code;
        out.close();
        if (!out) die(std::string("cannot write ") + argv[3]);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "rbx_apigen: %s\n", e.what());
        return 1;
    }
    return 0;
}
