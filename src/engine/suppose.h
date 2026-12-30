// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"
#include "core/types.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

struct lua_State;

namespace rbx {

class Env;
class Signal;

namespace suppose {

using Path = std::vector<std::string>;
std::string keyOf(const Path& path);

struct Object {
    Path path;
    std::string cls;
    bool sure = false;
    std::string why;
    std::map<std::string, Variant> properties, attributes;
    std::vector<std::string> tags;
};

struct HeapObject {
    std::vector<std::string> keys;
    bool function = false;
    std::string why;
};

struct World {
    std::vector<Object> objects;
    std::vector<HeapObject> heap;
    std::map<std::string, std::string> kinds;
    std::set<std::string> absent;
    std::set<std::string> comes;
    std::string stopped;
    int run = 2;
    size_t version = 0;

// Discord: prostone_hel - leakd.fr
    Object* find(const Path& path);
    Object* add(Object object);
};

struct Lookup {
    enum class How { Member, Child, Class, IsA, Wait, Attribute, Tag, Value, Kind, Heap, HeapFunction, Shape };
    How how = How::Child;
    Path parent;
    std::string name;
    std::string cls;
    std::vector<std::string> keys;
    std::string kind;
    std::string place;
    bool caught = false;
    const void* proto = nullptr;
    int pc = -1;
    size_t count = 0;
    bool explored = false;

    std::string key() const;
};

struct Cause {
    enum class What { Error, Wait, Poll, GaveUp };
    What what = What::Error;
    std::string key;
    std::string text;
    std::vector<Lookup> wanted;
    bool certain = false;
};

inline constexpr size_t kShort = 5000;

struct Limits {
    size_t events = 0;
    const std::unordered_set<uint64_t>* known = nullptr;
    const std::unordered_set<uint64_t>* kinds = nullptr;
    bool guess = false;
    bool again = false;
    double part = 0;
};

struct Report {
    enum class Ended { Whole, Useless, Again };
    Ended ended = Ended::Whole;
    bool tooMuch = false;
    bool mainWaits = false;
    size_t uses = 0;
    size_t events = 0;
    std::unordered_set<uint64_t> kinds;
    std::vector<log::Event> fresh;
    size_t more = 0;
    std::vector<std::string> texts;
    std::vector<Cause> causes;
    std::unordered_set<uint64_t> actions;
    std::unordered_set<uint64_t> removals;
    std::shared_ptr<World> world;
    size_t versionAtStart = 0;
    std::vector<std::string> placeReads;
    std::set<std::string> comes;
};

// by LeakD - leakd.fr
void begin(Env& env, const Limits& limits = {});
Report end(Env& env);
bool enough(Env& env);
bool ownPartOver(const Env& env, bool repeats);
std::string signature(const World& world);

bool supply(World& world, const Lookup& lookup, const std::string& why);

bool active(lua_State* L);
void announce(Env& env);
void tellPlaces(lua_State* L, const std::string& source);

bool missedMember(lua_State* L, const InstanceRef& parent, const std::string& key);
InstanceRef notFound(lua_State* L, const InstanceRef& parent, Lookup::How how, const std::string& name);
int waitStarts(lua_State* L, const InstanceRef& parent, const std::string& name, bool forever);
void waitEnds(lua_State* L, int wait, bool found);
double patience(lua_State* L, int wait);
void waitedLong(lua_State* L, int wait);
bool noAttribute(lua_State* L, const InstanceRef& object, const std::string& name);
bool nothingTagged(lua_State* L, const std::string& tag);
void listed(lua_State* L, const InstanceRef& parent);
void readValue(lua_State* L, const InstanceRef& object);

InstanceRef invent(lua_State* L, const InstanceRef& parent, const std::string& name, const std::string& cls, const std::string& why);
void shaped(lua_State* L, const InstanceRef& object, bool sure);
bool isSupposed(const Instance& object);
bool fitClass(lua_State* L, const InstanceRef& object, const std::string& wanted);

bool moduleValue(lua_State* L, const InstanceRef& module);
bool answer(lua_State* L, const InstanceRef& remote, int& results);
void awaited(lua_State* L, const std::shared_ptr<Signal>& signal);
int eventArguments(lua_State* co, const Signal& signal);
void convertValue(lua_State* L, int idx, const std::string& type);
const char* nameOfValue(lua_State* L, int idx);

void happened(lua_State* L, log::Event& event);
void raised(lua_State* co, const std::string& message);

}
}
