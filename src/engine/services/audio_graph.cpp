// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/byte_writer.h"
#include "engine/services/common.h"
#include "engine/services/memory_charge.h"

#include <algorithm>
#include <cmath>
#include <cfloat>
#include <limits>
#include <optional>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

namespace rbx::services {
namespace {

namespace math = dt::math;

constexpr double kInfinity = std::numeric_limits<double>::infinity();
constexpr float kPi = 3.14159265358979323846f;

using Pins = std::vector<std::string>;

struct NodeKind {
    const char* cls;
    Pins inputs, outputs;
};

Pins channels(const char* mixed) {
    Pins pins{"BackLeft", "BackRight", "Center", "Left", "Right", "Sub", "SurroundLeft", "SurroundRight", "TopBackLeft",
        "TopBackRight", "TopLeft", "TopRight", mixed};
    std::sort(pins.begin(), pins.end());
    return pins;
}

const std::vector<NodeKind>& nodeKinds() {
    static const Pins in{"Input"}, out{"Output"}, none;
    static const std::vector<NodeKind> kinds = {
        {"AudioAnalyzer", in, none}, {"AudioChannelMixer", channels("Input"), out}, {"AudioChannelSplitter", in, channels("Output")}, {"AudioChorus", in, out},
        {"AudioCompressor", {"Input", "Sidechain"}, out}, {"AudioDeviceInput", none, out}, {"AudioDeviceOutput", in, none},
        {"AudioDistortion", in, out}, {"AudioEcho", in, out}, {"AudioEmitter", in, none}, {"AudioEqualizer", in, out},
        {"AudioFader", in, out}, {"AudioFilter", in, out}, {"AudioFlanger", in, out}, {"AudioGate", in, out},
        {"AudioLimiter", in, out}, {"AudioListener", none, out}, {"AudioPitchShifter", in, out}, {"AudioPlayer", none, out},
        {"AudioRecorder", in, none}, {"AudioReverb", in, out}, {"AudioSpeechToText", in, none}, {"AudioStreamReader", in, none},
        {"AudioStreamWriter", none, out}, {"AudioTextToSpeech", none, out}, {"AudioTremolo", in, out},
        {"AudioWindSynthesizer", none, out}, {"VideoDisplay", in, none}, {"VideoPlayer", none, out}};
    return kinds;
}

// by Prostone
const NodeKind* kindOf(const Instance& inst) {
    for (const NodeKind& kind : nodeKinds())
        if (std::string_view(kind.cls) == inst.cls->name)
            return &kind;
    return nullptr;
}

bool hasPin(const Instance& inst, bool output, const std::string& name) {
    const NodeKind* kind = kindOf(inst);
    if (!kind)
        return false;
    const Pins& pins = output ? kind->outputs : kind->inputs;
    return std::find(pins.begin(), pins.end(), name) != pins.end();
}

struct Node {
    std::vector<std::weak_ptr<Instance>> wires;
    bool inside = false;
};

struct WireState {
    std::weak_ptr<Instance> source, target;
    std::string sourcePin, targetPin;
    bool connected = false;
    bool inside = false;
};

struct AudioState {
    Node node;
    std::shared_ptr<void> own;
};

Node& nodeOf(const InstanceRef& inst) {
    return stateOf<AudioState>(inst).node;
}
template <class T>
T& ownState(const InstanceRef& inst) {
    std::shared_ptr<void>& own = stateOf<AudioState>(inst).own;
    if (!own)
        own = std::make_shared<T>();
    return *static_cast<T*>(own.get());
}
template <class T>
std::shared_ptr<void> copyOwnState(const Instance& source) {
    auto out = std::make_shared<AudioState>();
    if (source.state)
        if (const std::shared_ptr<void>& own = static_cast<const AudioState*>(source.state.get())->own)
            out->own = std::make_shared<T>(*static_cast<const T*>(own.get()));
    return out;
}
std::shared_ptr<void> freshState(const Instance&) {
    return nullptr;
}

// made by Prostone - leakd.fr
bool inGame(lua_State* L, const InstanceRef& inst) {
    return inst && !inst->destroyed && inst->isDescendantOf(envOf(L).game.get());
}

void listWire(lua_State* L, const InstanceRef& end, const InstanceRef& wire, bool listed) {
    if (!end || !kindOf(*end))
        return;
    Node& node = nodeOf(end);
    std::erase_if(node.wires, [&](const std::weak_ptr<Instance>& w) { return w.expired() || w.lock() == wire; });
    if (listed)
        node.wires.push_back(wire);
    node.inside = inGame(L, end);
}

WireState& wireOf(lua_State* L, const InstanceRef& wire) {
    const bool fresh = !wire->state;
    WireState& state = stateOf<WireState>(wire);
    if (fresh) {
        const InstanceRef source = link(*wire, "SourceInstance"), target = link(*wire, "TargetInstance");
        state.source = source;
        state.target = target;
        state.sourcePin = text(*wire, "SourceName");
        state.targetPin = text(*wire, "TargetName");
        listWire(L, source, wire, true);
        if (target != source)
            listWire(L, target, wire, true);
    }
    return state;
}

bool feeds(const InstanceRef& to, const InstanceRef& from) {
    std::unordered_set<const Instance*> seen{to.get()};
    std::vector<InstanceRef> pending{to};
    while (!pending.empty()) {
        const InstanceRef at = std::move(pending.back());
        pending.pop_back();
        if (at == from)
            return true;
        for (const std::weak_ptr<Instance>& weak : nodeOf(at).wires) {
            const InstanceRef wire = weak.lock();
            if (!wire)
                continue;
            const WireState& state = stateOf<WireState>(wire);
            const InstanceRef next = state.target.lock();
            if (state.connected && next && state.source.lock() == at && seen.insert(next.get()).second)
                pending.push_back(next);
        }
    }
    return false;
}

// LeakD Env Logger
bool endsReady(const WireState& state) {
    const InstanceRef source = state.source.lock(), target = state.target.lock();
    return source && target && kindOf(*source) && kindOf(*target) && state.inside && nodeOf(source).inside && nodeOf(target).inside;
}

bool allowed(const InstanceRef& wire, const WireState& state) {
    const InstanceRef source = state.source.lock(), target = state.target.lock();
    if (!hasPin(*source, true, state.sourcePin) || !hasPin(*target, false, state.targetPin))
        return false;
    for (const std::weak_ptr<Instance>& weak : nodeOf(source).wires)
        if (const InstanceRef other = weak.lock(); other && other != wire) {
            const WireState& s = stateOf<WireState>(other);
            if (s.connected && s.source.lock() == source && s.target.lock() == target && s.sourcePin == state.sourcePin &&
                s.targetPin == state.targetPin)
                return false;
        }
    return !feeds(target, source);
}

void sayWiring(lua_State* L, const InstanceRef& wire, const WireState& state, bool connected, const InstanceRef& first) {
    const InstanceRef source = state.source.lock(), target = state.target.lock();
    const std::string sourcePin = state.sourcePin, targetPin = state.targetPin;
    for (int i = 0; i < 2; ++i) {
        const bool atSource = (first == target && target != source) ? i == 1 : i == 0;
        const InstanceRef& end = atSource ? source : target;
        if (end)
            fire(L, end, "WiringChanged", {connected, atSource ? sourcePin : targetPin, wire, atSource ? target : source});
    }
}

void setConnected(lua_State* L, const InstanceRef& wire, bool connected, const InstanceRef& first) {
    WireState& state = stateOf<WireState>(wire);
    state.connected = connected;
    sayWiring(L, wire, state, connected, first);
}

int sayConnected(lua_State* L) {
    if (const InstanceRef wire = toInstance(L, lua_upvalueindex(1)))
        fireChanged(L, wire, "Connected");
    return 0;
}
void sayConnectedLater(lua_State* L, const InstanceRef& wire) {
    Env& env = envOf(L);
    if (!env.scheduler)
        return;
    pushInstance(env.L, wire);
    deferCall(env, sayConnected, 1);
}

// by LeakD
void takeOff(lua_State* L, const InstanceRef& wire) {
    const WireState& state = stateOf<WireState>(wire);
    if (state.connected)
        setConnected(L, wire, false, nullptr);
    else if (endsReady(state))
        return;
    fireChanged(L, wire, "Connected");
}
void putBack(lua_State* L, const InstanceRef& wire) {
    const WireState& state = stateOf<WireState>(wire);
    if (endsReady(state)) {
        if (!allowed(wire, state))
            return;
        setConnected(L, wire, true, nullptr);
    }
    fireChanged(L, wire, "Connected");
}

template <class T, T WireState::*Field>
bool wireRule(lua_State* L, const InstanceRef& wire, Variant& value) {
    WireState& state = wireOf(L, wire);
    const bool inside = state.inside = inGame(L, wire);
    if constexpr (std::is_same_v<T, std::string>) {
        const std::string* next = std::get_if<std::string>(&value);
        if (!next || *next == state.*Field)
            return true;
        if (inside)
            takeOff(L, wire);
        state.*Field = *next;
    } else {
        const InstanceRef* given = std::get_if<InstanceRef>(&value);
        const bool wired = given && *given && (*given)->cls->findMember("GetConnectedWires");
        const InstanceRef next = wired ? *given : nullptr, old = (state.*Field).lock();
        value = next;
        if (next == old)
            return true;
        if (inside)
            takeOff(L, wire);
        state.*Field = next;
        for (const InstanceRef& end : {old, next}) {
            const bool still = end && (end == state.source.lock() || end == state.target.lock());
            listWire(L, end, wire, still);
        }
    }
    if (inside)
        putBack(L, wire);
    else
        sayConnectedLater(L, wire);
    return true;
}

// Discord: prostone_hel - leakd.fr
void wireMoved(lua_State* L, const InstanceRef& wire) {
    WireState& state = wireOf(L, wire);
    const bool inside = inGame(L, wire);
    if (inside == state.inside)
        return;
    state.inside = inside;
    if (inside) {
        if (endsReady(state) && !allowed(wire, state))
            return;
        fireChanged(L, wire, "Connected");
        putBack(L, wire);
        return;
    }
    if (state.connected) {
        if (inGame(L, state.source.lock()) && inGame(L, state.target.lock()))
            setConnected(L, wire, false, nullptr);
        state.connected = false;
    }
    sayConnectedLater(L, wire);
}

void nodeMoved(lua_State* L, const InstanceRef& inst) {
    if (!inst->state || !kindOf(*inst))
        return;
    const bool inside = inGame(L, inst);
    if (inside == nodeOf(inst).inside)
        return;
    nodeOf(inst).inside = inside;
    const auto wires = nodeOf(inst).wires;
    for (const std::weak_ptr<Instance>& weak : wires) {
        const InstanceRef wire = weak.lock();
        if (!wire)
            continue;
        const WireState& state = stateOf<WireState>(wire);
        if (state.connected && !inside)
            setConnected(L, wire, false, inst);
        else if (!state.connected && inside && endsReady(state) && allowed(wire, state))
            setConnected(L, wire, true, nullptr);
    }
}

void getConnected(lua_State* L, const InstanceRef& wire) {
    lua_pushboolean(L, wire->state && stateOf<WireState>(wire).connected);
}

// by LeakD - leakd.fr
int renameToDefault(lua_State* L) {
    const InstanceRef wire = self(L);
    const InstanceRef source = link(*wire, "SourceInstance"), target = link(*wire, "TargetInstance");
    setProperty(L, wire, "Name", source && target ? source->name + " to " + target->name : std::string("Wire"));
    return 0;
}

int pushPins(lua_State* L, bool outputs) {
    const NodeKind* kind = kindOf(*self(L));
    const Pins& pins = outputs ? kind->outputs : kind->inputs;
    lua_createtable(L, int(pins.size()), 0);
    int i = 0;
    for (const std::string& pin : pins) {
        lua_pushlstring(L, pin.data(), pin.size());
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}
int getInputPins(lua_State* L) { return pushPins(L, false); }
int getOutputPins(lua_State* L) { return pushPins(L, true); }

int getConnectedWires(lua_State* L) {
    const InstanceRef node = self(L), given = toInstance(L, 2);
    const std::string pin = given ? given->name : checkString(L, 2);
    std::vector<InstanceRef> out;
    for (const std::weak_ptr<Instance>& weak : nodeOf(node).wires) {
        const InstanceRef wire = weak.lock();
        if (!wire)
            continue;
        const WireState& state = stateOf<WireState>(wire);
        if (state.connected && ((state.source.lock() == node && state.sourcePin == pin) || (state.target.lock() == node && state.targetPin == pin)))
            out.push_back(wire);
    }
    pushInstances(L, out);
    return 1;
}

struct Section {
    float b0 = 1, b1 = 0, b2 = 0, a0 = 1, a1 = 0, a2 = 0;

    Section normalised() const {
        const float r = 1.0f / a0;
        return {b0 * r, b1 * r, b2 * r, 1.0f, a1 * r, a2 * r};
    }
    float decibels(float w) const {
        const float c = std::cos(w), s = std::sin(w);
        struct Complex {
            float re, im;
        };
        auto at = [&](float k0, float k1, float k2) {
            const Complex t{k2 * c + k1, -(k2 * s)};
            return Complex{(t.re * c + t.im * s) + k0, t.im * c - t.re * s};
        };
        const Complex n = at(b0, b1, b2), d = at(a0, a1, a2);
        const float size = d.re * d.re + d.im * d.im;
        const Complex h{(n.re * d.re + n.im * d.im) / size, (n.im * d.re - n.re * d.im) / size};
        const float magnitude = std::sqrt(h.re * h.re + h.im * h.im);
        return magnitude == 0 ? -80.0f : 20.0f * std::log10(magnitude);
    }
};

// leakd.fr
float radians(float hertz, float lowest) {
    const float part = hertz / 24000.0f;
    return kPi * (part < lowest ? lowest : part > 0.9999f ? 0.9999f : part);
}

Section makeSection(int type, float w, float gain, float q) {
    const float c = std::cos(w), s = std::sin(w), alpha = s / (2.0f * q);
    const float A = std::pow(10.0f, gain / 40.0f);
    switch (type) {
    case 0: return Section{1 + alpha * A, -2 * c, 1 - alpha * A, 1 + alpha / A, -2 * c, 1 - alpha / A}.normalised();
    case 1:
    case 2: {
        const float slope = std::sqrt(2.0f * A) * s, up = A + 1, down = A - 1;
        const float low0 = (up - down * c) + slope, low1 = down - up * c, low2 = (up - down * c) - slope;
        const float high0 = (up + down * c) + slope, high1 = down + up * c, high2 = (up + down * c) - slope;
        return (type == 1 ? Section{A * low0, 2 * A * low1, A * low2, high0, -2 * high1, high2}
                          : Section{A * high0, -2 * A * high1, A * high2, low0, 2 * low1, low2})
            .normalised();
    }
    case 3:
    case 4:
    case 5: return Section{(1 - c) / 2, 1 - c, (1 - c) / 2, 1 + alpha, -2 * c, 1 - alpha}.normalised();
    case 6:
    case 7:
    case 8: return Section{(1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + alpha, -2 * c, 1 - alpha}.normalised();
    case 9: return Section{alpha, 0, -alpha, 1 + alpha, -2 * c, 1 - alpha}.normalised();
    case 10: return Section{1, -2 * c, 1, 1 + alpha, -2 * c, 1 - alpha}.normalised();
    case 11: {
        const float kept = std::exp(-w);
        return {1 - kept, 0, 0, 1, -kept, 0};
    }
    default: return {};
    }
}

int getGainAt(lua_State* L) {
    const float hertz = float(checkNumber(L, 2));
    const InstanceRef filter = self(L);
    if (std::isnan(hertz)) {
        lua_pushnumber(L, -std::numeric_limits<double>::quiet_NaN());
        return 1;
    }
    const int type = enumNumber(*filter, "FilterType");
    float q = float(number(*filter, "Q"));
    const int sections = type == 4 || type == 7 ? 2 : type == 5 || type == 8 ? 4 : 1;
    for (int n = sections; n > 1; n /= 2)
        q = std::sqrt(q);
    const Section section = makeSection(type, radians(float(number(*filter, "Frequency")), 0.001f), float(number(*filter, "Gain")), q);
    lua_pushnumber(L, float(sections) * section.decibels(radians(hertz, 0.0001f)));
    return 1;
}

// by Prostone
struct CurvePoint {
    float at, volume;
};
using Curve = std::vector<CurvePoint>;

struct Spatial {
    Curve distance, angle;
    MemoryCharge charge;
    std::unordered_map<uint64_t, float> measured;
    double measuredAt = -1;
};

constexpr size_t kMaxCurvePoints = 400;

int setCurve(lua_State* L, const char* method, Curve Spatial::*member, float highest) {
    const InstanceRef inst = self(L);
    const std::string where = std::string(inst->cls->name) + ":" + method;
    Curve curve;
    if (lua_istable(L, 2)) {
        for (int it = 0; (it = lua_rawiter(L, 2, it)) >= 0; lua_pop(L, 2)) {
            int isNumber = 0;
            const float at = float(lua_tonumberx(L, -2, &isNumber));
            if (!isNumber)
                raiseError(L, where + ": numeric key expected.");
            const float volume = float(lua_tonumberx(L, -1, &isNumber));
            if (!isNumber)
                raiseError(L, where + ": numeric value expected.");
            if (curve.size() >= kMaxCurvePoints)
                raiseError(L, where + " called with too many points");
            curve.push_back({at > 0 ? std::min(at, highest) : 0.0f, volume > 0 ? std::min(volume, 1.0f) : 0.0f});
        }
        std::stable_sort(curve.begin(), curve.end(), [](const CurvePoint& a, const CurvePoint& b) { return a.at < b.at; });
        size_t kept = 0;
        for (size_t i = 0; i < curve.size(); ++i) {
            if (kept > 0 && curve[kept - 1].at == curve[i].at)
                --kept;
            curve[kept++] = curve[i];
        }
        curve.resize(kept);
    }
    Spatial& spatial = ownState<Spatial>(inst);
    const size_t others = spatial.distance.size() + spatial.angle.size() - (spatial.*member).size();
    spatial.charge.set(L, (others + curve.size()) * sizeof(CurvePoint));
    spatial.*member = std::move(curve);
    spatial.measured.clear();
    return 0;
}

// made by Prostone - leakd.fr
int getCurve(lua_State* L, Curve Spatial::*member) {
    const Curve& curve = ownState<Spatial>(self(L)).*member;
    lua_createtable(L, 0, int(curve.size()));
    for (const CurvePoint& point : curve) {
        lua_pushnumber(L, point.at);
        lua_pushnumber(L, point.volume);
        lua_rawset(L, -3);
    }
    return 1;
}

int setDistance(lua_State* L) { return setCurve(L, "SetDistanceAttenuation", &Spatial::distance, FLT_MAX); }
int getDistance(lua_State* L) { return getCurve(L, &Spatial::distance); }
int setAngle(lua_State* L) { return setCurve(L, "SetAngleAttenuation", &Spatial::angle, 180); }
int getAngle(lua_State* L) { return getCurve(L, &Spatial::angle); }

template <Curve Spatial::*Member>
std::string curveBytes(const InstanceRef& inst) {
    ByteWriter out;
    out.byte(0);
    for (const CurvePoint& point : ownState<Spatial>(inst).*Member)
        out.number(point.at).number(point.volume);
    return out.take();
}
[[noreturn]] void refuseBytes(lua_State* L, const char* property) {
    raiseError(L, std::string("Unable to get property ") + property + ", type BinaryString");
}

float sampleCurve(const Curve& curve, float x) {
    auto after = std::upper_bound(curve.begin(), curve.end(), x, [](float v, const CurvePoint& p) { return v < p.at; });
    if (after == curve.begin())
        return after->volume;
    const CurvePoint& before = *(after - 1);
    if (after == curve.end())
        return before.volume;
    return before.volume + (after->volume - before.volume) * ((x - before.at) / (after->at - before.at));
}

float presetVolume(int mode, float low, float high, float distance) {
    if (distance <= low)
        return 1;
    const float inverse = low / distance, linear = high > low ? std::clamp((high - distance) / (high - low), 0.0f, 1.0f) : 0.0f;
    switch (mode) {
    case 1: return std::min(inverse, linear * linear);
    case 2: return linear;
    case 3: return linear * linear;
    default: return distance < high ? inverse : 0.0f;
    }
}

// LeakD Env Logger
std::optional<CFrame> worldFrame(const InstanceRef& inst) {
    const InstanceRef at = inst->parent.lock();
    if (!at)
        return std::nullopt;
    if (at->isA("BasePart"))
        return partCFrame(*at);
    if (at->isA("PVInstance") || at->isA("Attachment"))
        return worldPivot(at);
    return std::nullopt;
}

int getWorldCFrame(lua_State* L) {
    const std::optional<CFrame> frame = worldFrame(self(L));
    dt::push(L, frame ? Variant(*frame) : Variant{});
    return 1;
}

float angleTo(const CFrame& from, const Vector3& point) {
    const Vector3 look = math::neg(math::column(from.r, 2)), away = math::sub(point, from.position);
    const float scale = 1.0f / std::sqrt(away.x * away.x + away.y * away.y + away.z * away.z);
    const Vector3 way{away.x * scale, away.y * scale, away.z * scale};
    if (!std::isfinite(scale))
        return 0;
    const Vector3 cross = math::cross(look, way);
    const float across = std::sqrt(cross.x * cross.x + cross.y * cross.y + cross.z * cross.z);
    return std::atan2(across, look.x * way.x + look.y * way.y + look.z * way.z) * 180.0f / kPi;
}

float audibility(const InstanceRef& emitter, const InstanceRef& listener, double now) {
    if (text(*emitter, "AudioInteractionGroup") != text(*listener, "AudioInteractionGroup"))
        return 0;
    const std::optional<CFrame> from = worldFrame(emitter), to = worldFrame(listener);
    if (!from || !to)
        return 0;
    const Spatial& sent = ownState<Spatial>(emitter);
    Spatial& heard = ownState<Spatial>(listener);
    if (heard.measuredAt != now) {
        heard.measured.clear();
        heard.measuredAt = now;
    }
    const float distance =
        heard.measured.try_emplace(emitter->id, math::magnitude(math::sub(to->position, from->position))).first->second;
    const int mode = enumNumber(*emitter, "DistanceAttenuationMode");
    const Variant bounds = getProperty(*emitter, "DistanceAttenuationBounds");
    const NumberRange* range = std::get_if<NumberRange>(&bounds);
    float volume = mode > 0 ? presetVolume(mode, range ? range->min : 4, range ? range->max : 10000, distance)
                   : !sent.distance.empty() ? sampleCurve(sent.distance, distance)
                                            : presetVolume(4, 4, 10000, distance);
    if (!heard.distance.empty())
        volume *= sampleCurve(heard.distance, distance);
    if (!sent.angle.empty())
        volume *= sampleCurve(sent.angle, angleTo(*from, to->position));
    if (!heard.angle.empty())
        volume *= sampleCurve(heard.angle, angleTo(*to, from->position));
    return volume;
}

// by LeakD
int getAudibilityFor(lua_State* L) {
    const InstanceRef inst = self(L);
    const bool emits = inst->isA("AudioEmitter");
    const InstanceRef other = checkObject(L, 2);
    const bool pair = other->isA(emits ? "AudioListener" : "AudioEmitter");
    const Env& env = envOf(L);
    const double now = env.scheduler ? env.scheduler->time() : 0;
    lua_pushnumber(L, !pair ? 0 : emits ? audibility(inst, other, now) : audibility(other, inst, now));
    return 1;
}

int getInteracting(lua_State* L) {
    const InstanceRef inst = self(L);
    Env& env = envOf(L);
    const char* wanted = inst->isA("AudioEmitter") ? "AudioListener" : "AudioEmitter";
    const std::string group = text(*inst, "AudioInteractionGroup");
    std::vector<InstanceRef> out;
    if (!inGame(L, inst)) {
        pushInstances(L, out);
        return 1;
    }
    for (const std::weak_ptr<Instance>& weak : env.instances)
        if (const InstanceRef other = weak.lock())
            if (other->isA(wanted) && other->isDescendantOf(env.game.get()) && text(*other, "AudioInteractionGroup") == group)
                out.push_back(other);
    pushInstances(L, out);
    return 1;
}

int getSpectrum(lua_State* L) {
    lua_newtable(L);
    return 1;
}

struct Playback {
    std::vector<double> pending;
    MemoryCharge charge;
};

constexpr double kMixerWrap = 4294967296.0;
double mixerTime(lua_State* L) {
    const Env& env = envOf(L);
    constexpr double kBlock = 1024.0 / 48000.0;
    return std::floor((env.scheduler ? env.scheduler->time() : 0) / kBlock) * kBlock - kMixerWrap;
}

// Discord: prostone_hel - leakd.fr
template <bool Plays>
int schedule(lua_State* L) {
    const InstanceRef player = self(L);
    if (lua_isnoneornil(L, 2)) {
        setProperty(L, player, "IsPlaying", Plays);
        lua_pushnil(L);
        return 1;
    }
    const double ahead = checkNumber(L, 2, "double") - mixerTime(L);
    if (!(ahead < kMixerWrap))
        raiseError(L, std::string("AudioPlayer:") + (Plays ? "Play" : "Stop") + "(atTime) can only use times based on SoundService:GetMixerTime()");
    if (Plays || ahead < 0)
        setProperty(L, player, "IsPlaying", Plays);
    if (ahead < 0) {
        lua_pushnil(L);
        return 1;
    }
    Playback& playback = ownState<Playback>(player);
    playback.charge.set(L, (playback.pending.size() + 1) * sizeof(double));
    playback.pending.push_back(++envOf(L).audioActions);
    lua_pushnumber(L, playback.pending.back());
    return 1;
}

int cancelAction(lua_State* L) {
    auto& pending = ownState<Playback>(self(L)).pending;
    const double id = lua_isnoneornil(L, 2) ? 0 : checkNumber(L, 2, "int64");
    lua_pushboolean(L, std::erase(pending, id) > 0);
    return 1;
}

int getPlaybackState(lua_State* L) {
    const std::string state = flag(*self(L), "IsPlaying") ? "Playing" : "Stopped";
    lua_pushlstring(L, state.data(), state.size());
    return 1;
}

int playSpeech(lua_State* L) {
    setProperty(L, self(L), "IsPlaying", true);
    return 0;
}
int pauseSpeech(lua_State* L) {
    setProperty(L, self(L), "IsPlaying", false);
    return 0;
}
int unloadSpeech(lua_State* L) {
    const InstanceRef speech = self(L);
    setProperty(L, speech, "IsPlaying", false);
    setProperty(L, speech, "IsLoaded", false);
    return 0;
}
int loadSpeech(lua_State* L) {
    dt::push(L, enumValue("AssetFetchStatus", "Failure"));
    return yieldWith(L, 0.1, 1);
}

// by LeakD - leakd.fr
int checkWaveform(lua_State* L) {
    const std::optional<Variant> range = lua_isnoneornil(L, 2) ? std::nullopt : dt::toVariant(L, 2);
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!range || !std::holds_alternative<NumberRange>(*range))
        castError(L, 2, "NumberRange");
    checkNumber(L, 3, "int");
    const InstanceRef sound = self(L);
    if (!inGame(L, sound))
        raiseError(L, std::string("GetWaveformAsync cannot be called on ") + sound->cls->name + "s that are not in a DataModel");
    lua_newtable(L);
    return yieldWith(L, 0.05, 1);
}

[[noreturn]] void notEnabled(lua_State* L, const char* more) {
    raiseError(L, std::string(self(L)->cls->name) + " is not enabled" + more);
}
int recorderOff(lua_State* L) { notEnabled(L, " yet"); }
int streamOff(lua_State* L) { notEnabled(L, ""); }

int stopRecording(lua_State* L) {
    setProperty(L, self(L), "IsRecording", false);
    return 0;
}
int clearRecording(lua_State* L) {
    setProperty(L, self(L), "TimeLength", 0.0);
    return 0;
}
int temporaryContent(lua_State* L) {
    dt::push(L, Content{});
    return 1;
}

struct AccessList {
    std::vector<double> users;
    MemoryCharge charge;
};

int setUserIds(lua_State* L) {
    const InstanceRef input = self(L);
    if (lua_isnoneornil(L, 2))
        missingArgument(L, 1);
    if (!lua_istable(L, 2) || castName(L, 2) == "Dictionary")
        castError(L, 2, "Array");
    const int count = lua_objlen(L, 2);
    AccessList& list = ownState<AccessList>(input);
    list.charge.set(L, (list.users.size() + size_t(count) * 8) * sizeof(double));
    std::vector<double> users;
    std::unordered_set<double> seen;
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(L, 2, i);
        const double id = lua_type(L, -1) == LUA_TNUMBER ? std::round(lua_tonumber(L, -1)) : kInfinity;
        lua_pop(L, 1);
        if (std::abs(id) < 9223372036854775808.0 && seen.insert(id).second)
            users.push_back(id);
    }
    list.charge.set(L, users.size() * sizeof(double));
    list.users = std::move(users);
    return 0;
}
int getUserIds(lua_State* L) {
    const InstanceRef input = self(L);
    const std::vector<double>& users = ownState<AccessList>(input).users;
    lua_createtable(L, int(users.size()), 0);
    for (size_t i = 0; i < users.size(); ++i) {
        lua_pushnumber(L, users[i]);
        lua_rawseti(L, -2, int(i + 1));
    }
    return 1;
}

// leakd.fr
int getMixerTime(lua_State* L) {
    lua_pushnumber(L, mixerTime(L));
    return 1;
}

int resetNode(lua_State*) {
    return 0;
}

}

void audioMoved(lua_State* L, const std::vector<InstanceRef>& subtree) {
    for (const InstanceRef& inst : subtree)
        if (std::string_view(inst->cls->name) == "Wire")
            wireMoved(L, inst);
        else
            nodeMoved(L, inst);
}

void openAudioGraph() {
    for (const NodeKind& kind : nodeKinds()) {
        registerMethod(kind.cls, "GetInputPins", getInputPins);
        registerMethod(kind.cls, "GetOutputPins", getOutputPins);
        registerMethod(kind.cls, "GetConnectedWires", getConnectedWires);
        registerStateCopy(kind.cls, freshState);
    }
    registerPropertyRule("Wire", "SourceInstance", wireRule<std::weak_ptr<Instance>, &WireState::source>);
    registerPropertyRule("Wire", "TargetInstance", wireRule<std::weak_ptr<Instance>, &WireState::target>);
    registerPropertyRule("Wire", "SourceName", wireRule<std::string, &WireState::sourcePin>);
    registerPropertyRule("Wire", "TargetName", wireRule<std::string, &WireState::targetPin>);
    registerProperty("Wire", "Connected", getConnected, nullptr);
    registerMethod("Wire", "RenameToDefault", renameToDefault);
    registerStateCopy("Wire", freshState);

    registerMethod("AudioFilter", "GetGainAt", getGainAt);
    registerMethod("AudioAnalyzer", "GetSpectrum", getSpectrum);

    for (const char* cls : {"AudioEmitter", "AudioListener"}) {
        registerMethod(cls, "SetDistanceAttenuation", setDistance);
        registerMethod(cls, "GetDistanceAttenuation", getDistance);
        registerMethod(cls, "SetAngleAttenuation", setAngle);
        registerMethod(cls, "GetAngleAttenuation", getAngle);
        registerMethod(cls, "GetAudibilityFor", getAudibilityFor);
        registerMethod(cls, "GetWorldCFrame", getWorldCFrame);
        registerStateCopy(cls, copyOwnState<Spatial>);
        registerStoredBytes(cls, "DistanceAttenuation", curveBytes<&Spatial::distance>);
        registerStoredBytes(cls, "AngleAttenuation", curveBytes<&Spatial::angle>);
        registerProperty(cls, "DistanceAttenuation", [](lua_State* L, const InstanceRef&) { refuseBytes(L, "DistanceAttenuation"); }, nullptr);
        registerProperty(cls, "AngleAttenuation", [](lua_State* L, const InstanceRef&) { refuseBytes(L, "AngleAttenuation"); }, nullptr);
    }
    registerMethod("AudioEmitter", "GetInteractingListeners", getInteracting);
    registerMethod("AudioListener", "GetInteractingEmitters", getInteracting);

// by Prostone
    registerMethod("AudioPlayer", "Play", schedule<true>);
    registerMethod("AudioPlayer", "Stop", schedule<false>);
    registerMethod("AudioPlayer", "Cancel", cancelAction);
    registerMethod("AudioPlayer", "GetPlaybackState", getPlaybackState);
    registerMethod("AudioTextToSpeech", "Play", playSpeech);
    registerMethod("AudioTextToSpeech", "Pause", pauseSpeech);
    registerMethod("AudioTextToSpeech", "Unload", unloadSpeech);
    registerMethod("AudioTextToSpeech", "LoadAsync", loadSpeech, finishYield);
    registerMethod("AudioTextToSpeech", "GetWaveformAsync", checkWaveform, finishYield);
    registerMethod("AudioRecorder", "CanRecordAsync", recorderOff, nullptr, false);
    registerMethod("AudioRecorder", "RecordAsync", recorderOff, nullptr, false);
    registerMethod("AudioRecorder", "GetUnrecordableInstancesAsync", recorderOff, nullptr, false);
    registerMethod("AudioRecorder", "Stop", stopRecording);
    registerMethod("AudioRecorder", "Clear", clearRecording);
    registerMethod("AudioRecorder", "GetTemporaryContent", temporaryContent);
    registerMethod("AudioDeviceInput", "SetUserIdAccessList", setUserIds);
    registerMethod("AudioDeviceInput", "GetUserIdAccessList", getUserIds);
    registerStateCopy("AudioDeviceInput", copyOwnState<AccessList>);
    registerMethod("AudioStreamReader", "Read", streamOff, nullptr, false);
    registerMethod("AudioStreamReader", "Peek", streamOff, nullptr, false);
    registerMethod("AudioStreamWriter", "Write", streamOff, nullptr, false);
    registerMethod("AudioStreamWriter", "Space", streamOff, nullptr, false);
    registerMethod("SoundService", "GetMixerTime", getMixerTime);
    for (const char* cls : {"AudioEcho", "AudioGate", "AudioListener", "AudioReverb"})
        registerMethod(cls, "Reset", resetNode);
}

}
