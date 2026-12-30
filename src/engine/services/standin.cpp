// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/assets.h"
#include "engine/suppose_parts.h"

#include <algorithm>
#include <span>

namespace rbx {

struct StandIn {
    std::string address;
    struct Use {
        std::string name;
        Variant written;
    };
    std::vector<Use> uses;
    std::shared_ptr<bool> told;
    bool game = false;
    bool sure = false;
    bool sample = false;
    std::weak_ptr<Instance> original;
};

namespace {

constexpr const char* kClasses[] = {"ScreenGui", "Frame", "TextLabel", "TextButton", "ImageLabel", "ImageButton", "TextBox",
    "ScrollingFrame", "CanvasGroup", "ViewportFrame", "VideoFrame", "UIStroke", "UIGradient", "UICorner", "UIListLayout",
    "UIPageLayout", "UIGridLayout", "UIPadding", "UIScale", "UIAspectRatioConstraint", "UISizeConstraint",
    "UITextSizeConstraint", "BillboardGui", "SurfaceGui", "Part", "MeshPart", "Attachment", "Weld", "Motor6D", "Humanoid",
    "Sound", "Animation", "Decal", "Texture", "SpecialMesh", "ParticleEmitter", "Beam", "Trail", "PointLight", "Highlight",
    "BindableEvent", "BindableFunction", "RemoteEvent", "RemoteFunction", "StringValue", "NumberValue", "IntValue",
    "BoolValue", "ObjectValue", "Color3Value", "Vector3Value", "CFrameValue", "Tool", "LocalScript", "Script", "ModuleScript",
    "Camera", "BlurEffect", "ColorCorrectionEffect"};
constexpr size_t kMaxUses = 200;
constexpr size_t kMaxChildren = 2000;

struct TypeName {
    const char* operator()(const Vector3&) { return "Vector3"; }
    const char* operator()(const Vector2&) { return "Vector2"; }
    const char* operator()(const CFrame&) { return "CFrame"; }
    const char* operator()(const Color3&) { return "Color3"; }
    const char* operator()(const UDim&) { return "UDim"; }
    const char* operator()(const UDim2&) { return "UDim2"; }
    const char* operator()(const BrickColor&) { return "BrickColor"; }
    const char* operator()(const Rect&) { return "Rect"; }
    const char* operator()(const NumberRange&) { return "NumberRange"; }
    const char* operator()(const NumberSequence&) { return "NumberSequence"; }
    const char* operator()(const ColorSequence&) { return "ColorSequence"; }
    const char* operator()(const Font&) { return "Font"; }
    const char* operator()(const Content&) { return "Content"; }
    template <class Other>
    const char* operator()(const Other&) { return ""; }
};

// by LeakD
bool accepts(const api::ValueType& type, const Variant& v) {
    std::string_view name = type.name;
    if (name.ends_with('?'))
        name.remove_suffix(1);
    if (v.index() == 0)
        return type.category == api::TypeCategory::Class;
    if (const InstanceRef* inst = std::get_if<InstanceRef>(&v))
        return type.category == api::TypeCategory::Class && (!*inst || (*inst)->isA(name));
    if (const EnumValue* item = std::get_if<EnumValue>(&v))
        return type.category == api::TypeCategory::Enum && item->type && name == item->type->name;
    if (type.category == api::TypeCategory::Class)
        return false;
    if (const std::string* text = std::get_if<std::string>(&v)) {
        if (type.category == api::TypeCategory::Enum) {
            const api::Enum* e = api::findEnum(name);
            return e && e->byName(*text);
        }
        return name == "string" || name == "ContentId" || name == "ProtectedString" || name == "BinaryString";
    }
    if (std::holds_alternative<double>(v))
        return name == "float" || name == "int" || name == "double" || name == "int64" || name == "string";
    if (std::holds_alternative<bool>(v))
        return name == "bool";
    return name == std::visit(TypeName{}, v);
}

bool fits(const api::Class& cls, const StandIn::Use& use) {
    const api::Member* member = cls.findMember(use.name);
    if (!member || (member->flags & api::kNotScriptable) || member->read > api::Security::None)
        return false;
    return use.written.index() == 0 || (member->kind == api::MemberKind::Property && accepts(member->type, use.written));
}

const api::Class* classFor(const StandIn& standIn, std::span<const char* const> classes = kClasses) {
    for (const char* name : classes) {
        const api::Class* cls = api::findClass(name);
        bool all = cls != nullptr;
        for (size_t i = 0; all && i < standIn.uses.size(); ++i)
            all = fits(*cls, standIn.uses[i]);
        if (all)
            return cls;
    }
    return nullptr;
}

// Discord: prostone_hel - leakd.fr
void tell(lua_State* L, const StandIn& standIn) {
    if (*standIn.told)
        return;
    *standIn.told = true;
    log::Event e;
    e.kind = log::Kind::Unimplemented;
    e.seq = envOf(L).nextSeq++;
    e.member = e.target = "asset contents";
    e.args.push_back(log::captureString(standIn.address.data(), standIn.address.size()));
    e.message = "not supplied: what the script looks for in it is made up from here on";
    logEvent(L, std::move(e));
}

const api::Class* commonClass(std::string_view name) {
    for (const char* known : kClasses)
        if (name == known)
            return api::findClass(known);
    return nullptr;
}

InstanceRef addChild(lua_State* L, const InstanceRef& parent, const std::string& name) {
    Env& env = envOf(L);
    if (parent->children.size() >= kMaxChildren || env.instanceCount > 500'000 || name.size() > 100 ||
        env.memoryUsed + env.engineBytes > env.memoryLimit)
        return nullptr;
    const api::Class* cls = commonClass(name);
    InstanceRef child = createInstance(env, cls ? cls->name : "Model");
    child->name = name;
    child->standIn = std::make_shared<StandIn>(StandIn{parent->standIn->address, {}, parent->standIn->told, false, false, false, {}});
    setParent(nullptr, child, parent);
    return child;
}

bool inGui(const InstanceRef& inst) {
    for (InstanceRef at = inst; at; at = at->parent.lock())
        if (at->isA("BasePlayerGui"))
            return true;
    return false;
}

}

std::shared_ptr<StandIn> copyStandIn(const std::shared_ptr<StandIn>& standIn) {
    return standIn ? std::make_shared<StandIn>(*standIn) : nullptr;
}

// by LeakD - leakd.fr
namespace {

void learn(lua_State* L, const InstanceRef& inst, const std::string& key, int value) {
    StandIn& standIn = *inst->standIn;
    static const api::Class& common = *api::findClass("Instance");
    if (common.findMember(key)) {
        if (key == "Parent" && value > 0 && std::string_view(inst->cls->name) == "Model" && standIn.uses.empty())
            if (InstanceRef parent = toInstance(L, value); parent && inGui(parent))
                inst->cls = api::findClass("ScreenGui");
        return;
    }
    StandIn::Use use{key, {}};
    if (value > 0) {
        std::optional<Variant> written = dt::toVariant(L, value);
        if (!written)
            return;
        use.written = std::move(*written);
    }
    if (value == 0 && inst->findFirstChild(key))
        return;
    if (value == 0 && key == "Image" && !inst->cls->findMember(key)) {
        tell(L, standIn);
        if (InstanceRef image = addChild(L, inst, key))
            image->cls = api::findClass("ImageLabel");
        return;
    }
    std::vector<StandIn::Use> before = standIn.uses;
    auto earlier = std::find_if(standIn.uses.begin(), standIn.uses.end(), [&](const StandIn::Use& u) { return u.name == key; });
    if (earlier == standIn.uses.end()) {
        if (standIn.uses.size() < kMaxUses)
            standIn.uses.push_back(use);
    } else if (value > 0) {
        earlier->written = use.written;
    }
    if (fits(*inst->cls, use))
        return;
    if (const api::Class* cls = classFor(standIn)) {
        tell(L, standIn);
        inst->cls = cls;
        return;
    }
    standIn.uses = std::move(before);
    if (value == 0 && !key.empty() && key.find('\0') == std::string::npos) {
        tell(L, standIn);
        addChild(L, inst, key);
    }
}

// leakd.fr
}

namespace {

using code = suppose::code::Use;
using What = suppose::code::Use::What;

constexpr const char* kStored[] = {"Folder", "RemoteEvent", "RemoteFunction", "BindableEvent", "BindableFunction", "ModuleScript",
    "IntValue", "NumberValue", "BoolValue", "StringValue", "ObjectValue", "Vector3Value", "CFrameValue", "Color3Value", "Model", "Part",
    "MeshPart", "Tool", "Sound", "Animation", "ScreenGui", "Frame", "TextLabel", "TextButton", "ImageLabel", "ImageButton", "TextBox",
    "ScrollingFrame", "BillboardGui", "Humanoid", "Attachment", "ProximityPrompt", "ClickDetector", "ParticleEmitter", "Beam", "Trail",
    "PointLight", "Highlight", "Decal", "Motor6D", "Weld", "Team", "LocalScript", "Camera"};
constexpr const char* kPlaced[] = {"Folder", "Model", "Part", "MeshPart", "Humanoid", "ProximityPrompt", "ClickDetector", "Attachment", "Tool",
    "IntValue", "NumberValue", "BoolValue", "StringValue", "ObjectValue", "Vector3Value", "CFrameValue", "Color3Value", "Sound",
    "RemoteEvent", "RemoteFunction", "BindableEvent", "BindableFunction", "ModuleScript", "BillboardGui", "SurfaceGui", "Frame", "TextLabel",
    "TextButton", "ImageLabel", "ParticleEmitter", "Beam", "Trail", "PointLight", "Highlight", "Decal", "Motor6D", "Weld", "Animation",
    "VehicleSeat", "Seat"};
constexpr const char* kShown[] = {"Frame", "ScreenGui", "TextLabel", "TextButton", "ImageLabel", "ImageButton", "TextBox", "ScrollingFrame",
    "CanvasGroup", "ViewportFrame", "UIStroke", "UIGradient", "UICorner", "UIListLayout", "UIPageLayout", "UIGridLayout", "UIPadding", "UIScale",
    "BillboardGui", "SurfaceGui", "Folder", "IntValue", "NumberValue", "BoolValue", "StringValue", "ObjectValue", "LocalScript", "ModuleScript",
    "RemoteEvent", "RemoteFunction", "BindableEvent", "BindableFunction", "Sound", "Animation", "Model"};
constexpr const char* kCarried[] = {"Tool", "Part", "MeshPart", "Folder", "Model", "Animation", "Sound", "IntValue", "NumberValue", "BoolValue",
    "StringValue", "ObjectValue", "LocalScript", "ModuleScript", "RemoteEvent", "RemoteFunction", "BindableEvent", "BindableFunction",
    "Attachment", "ParticleEmitter", "ProximityPrompt", "Highlight"};
constexpr const char* kCounted[] = {"Folder", "IntValue", "NumberValue", "StringValue", "BoolValue", "ObjectValue", "Vector3Value", "RemoteEvent",
    "RemoteFunction", "BindableEvent", "BindableFunction", "ModuleScript", "LocalScript", "Model", "Tool", "ScreenGui", "Frame"};

std::span<const char* const> classesIn(const InstanceRef& parent) {
    for (InstanceRef at = parent; at; at = at->parent.lock()) {
        if (at->isA("BasePlayerGui") || at->isA("GuiBase"))
            return kShown;
        if (at->isA("Backpack") || at->isA("StarterPack") || at->isA("Tool"))
            return kCarried;
        if (at->isA("Player"))
            return kCounted;
        if (at->isA("Workspace"))
            return kPlaced;
    }
    return kStored;
}

bool isInstanceMethod(std::string_view name) {
    static const api::Class& common = *api::findClass("Instance");
    const api::Member* m = common.findMember(name);
    return m && m->kind == api::MemberKind::Function;
}

// by Prostone
bool consistent(const api::Member& member, const code& use) {
    if (use.is(What::Unknown) || use.is(What::Kept) || use.is(What::Nothing))
        return true;
    switch (member.kind) {
    case api::MemberKind::Event:
        return use.is(What::Method) && (use.name == "Connect" || use.name == "connect" || use.name == "Once" || use.name == "Wait" ||
                                           use.name == "wait" || use.name == "ConnectParallel");
    case api::MemberKind::Function: return use.is(What::Called) || use.is(What::Function) || use.is(What::Tested);
    case api::MemberKind::Callback: return false;
    case api::MemberKind::Property: break;
    }
    std::string_view type = member.type.name;
    if (type.ends_with('?'))
        type.remove_suffix(1);
    if (member.type.category == api::TypeCategory::Class)
        return use.is(What::Method) || use.is(What::Indexed) || use.is(What::Tested) || use.is(What::Instance);
    if (type == "bool")
        return use.is(What::Tested) || use.is(What::Boolean) || use.is(What::String);
    if (type == "float" || type == "int" || type == "double" || type == "int64")
        return use.is(What::Number) || use.is(What::String) || use.is(What::Tested);
    if (type == "string" || type == "ContentId")
        return use.is(What::String) || use.is(What::Tested) || (use.is(What::Method) && !isInstanceMethod(use.name)) || use.is(What::Number) ||
               use.is(What::Table);
    if (member.type.category == api::TypeCategory::Enum)
        return use.is(What::Indexed) ? use.name == "Name" || use.name == "Value" : !use.is(What::Method) && !use.is(What::Number);
    return use.is(What::Number) || use.is(What::Tested) || (use.is(What::Method) && !isInstanceMethod(use.name)) ||
           (use.is(What::Indexed) && !api::findClass(use.name));
}

bool endsWith(std::string_view name, std::initializer_list<std::string_view> ends) {
    return std::any_of(ends.begin(), ends.end(), [&](std::string_view end) { return name.ends_with(end); });
}

const char* valueClass(std::string_view name) {
    if (name.starts_with("Is") || name.starts_with("Has") || name.starts_with("Can") ||
        endsWith(name, {"Enabled", "Loaded", "Started", "Active", "Ready", "Open", "Locked", "Equipped"}))
        return "BoolValue";
    if (endsWith(name, {"Name", "State", "Status", "Mode", "Map", "Rank", "Class", "Type", "Text", "Message", "Phase"}))
        return "StringValue";
    if (endsWith(name, {"Target", "Owner", "Character", "Killer", "creator"}))
        return "ObjectValue";
    return "IntValue";
}

const api::Class* classWith(const InstanceRef& inst, const std::string& key, const code& use) {
    const StandIn& s = *inst->standIn;
    if (key == "Value" && (use.is(What::Unknown) || use.is(What::Kept) || use.is(What::Nothing)))
        return api::findClass(valueClass(inst->name));
    for (const char* name : classesIn(inst->parent.lock())) {
        const api::Class* cls = api::findClass(name);
        const api::Member* member = cls ? cls->findMember(key) : nullptr;
        if (!member || !consistent(*member, use) ||
            !std::all_of(s.uses.begin(), s.uses.end(), [&](const StandIn::Use& u) { return fits(*cls, u); }) || !fits(*cls, {key, {}}))
            continue;
        return cls;
    }
    return nullptr;
}

// made by Prostone - leakd.fr
void remember(StandIn& s, StandIn::Use use) {
    auto known = std::find_if(s.uses.begin(), s.uses.end(), [&](const StandIn::Use& u) { return u.name == use.name; });
    if (known == s.uses.end()) {
        if (s.uses.size() < kMaxUses)
            s.uses.push_back(std::move(use));
    } else if (use.written.index()) {
        known->written = std::move(use.written);
    }
}

void prepare(Instance& inst) {
    if (inst.isA("Animation"))
        inst.properties.put("AnimationId", std::string("rbxassetid://1"));
}

void turnInto(lua_State* L, const InstanceRef& inst, const api::Class* cls) {
    inst->cls = cls;
    inst->standIn->sure = true;
    prepare(*inst);
    suppose::shaped(L, inst, true);
    if (InstanceRef original = inst->standIn->original.lock(); original && original != inst && original->standIn && !original->standIn->sure)
        turnInto(L, original, cls);
}

std::string readAt(lua_State* L) {
    const int line = suppose::code::caller(L).line;
    return line > 0 ? " (line " + std::to_string(line) + ")" : "";
}

void adaptObject(lua_State* L, const InstanceRef& inst, const std::string& key, int value) {
    StandIn& s = *inst->standIn;
    static const api::Class& common = *api::findClass("Instance");
    if (key.empty() || key.find('\0') != std::string::npos)
        return;
    if (value < 0) {
        const std::string name = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : std::string();
        if (key == "IsA" && !name.empty()) {
            if (!s.sure && !inst->isA(name))
                suppose::become(L, inst, name);
            return;
        }
        if (key == "WaitForChild" && !name.empty()) {
            if (!inst->findFirstChild(name)) {
                bool sure = false;
                const std::string cls = suppose::guessClass(inst, name, suppose::code::ofResult(L), sure);
                suppose::invent(L, inst, name, sure ? cls : std::string(), "the script waits for it" + readAt(L));
            }
            return;
        }
        if (key == "GetPropertyChangedSignal" && !name.empty() && !inst->cls->findMember(name)) {
            if (const api::Class* cls = classWith(inst, name, {}))
                turnInto(L, inst, cls);
            return;
        }
        if (common.findMember(key))
            return;
        if (!inst->cls->findMember(key))
            if (const api::Class* cls = classWith(inst, key, {What::Called, {}, {}, false}))
                turnInto(L, inst, cls);
        if (inst->cls->findMember(key)) {
            remember(s, {key, {}});
            if (!s.sure)
                turnInto(L, inst, inst->cls);
        }
        return;
    }
    if (value > 0) {
        if (common.findMember(key))
            return;
        StandIn::Use use{key, {}};
        if (std::optional<Variant> written = dt::toVariant(L, value))
            use.written = std::move(*written);
        const bool callback = lua_isfunction(L, value) || lua_isnil(L, value);
        std::vector<StandIn::Use> before = s.uses;
        remember(s, use);
        const api::Member* own = inst->cls->findMember(key);
        if (own && (callback || fits(*inst->cls, use)))
            return;
        const api::Class* cls = nullptr;
        if (lua_isfunction(L, value)) {
            for (const char* name : classesIn(inst->parent.lock())) {
                const api::Class* each = api::findClass(name);
                const api::Member* m = each ? each->findMember(key) : nullptr;
                if (!cls && m && m->kind == api::MemberKind::Callback)
                    cls = each;
            }
        } else {
            cls = classFor(s, classesIn(inst->parent.lock()));
        }
        if (cls)
            turnInto(L, inst, cls);
        else
            s.uses = std::move(before);
        return;
    }
    if (key == "ClassName" || key == "className") {
        if (!s.sure) {
            const code use = suppose::code::ofResult(L);
            if (!use.constant.empty())
                suppose::become(L, inst, use.constant);
        }
        return;
    }
    if (common.findMember(key))
        return;
    if (const api::Member* own = inst->cls->findMember(key)) {
        if (own->kind == api::MemberKind::Property && std::string_view(own->name) == "Value") {
            const code use = suppose::code::ofResult(L);
            if (!s.sure || !consistent(*own, use))
                if (const api::Class* cls = classWith(inst, key, use); cls && (cls != inst->cls || !s.sure))
                    turnInto(L, inst, cls);
            suppose::readValue(L, inst);
        }
        remember(s, {key, {}});
        return;
    }
    if (inst->findFirstChild(key))
        return;
    const code use = suppose::code::ofResult(L);
    if (const api::Class* cls = classWith(inst, key, use)) {
        turnInto(L, inst, cls);
        remember(s, {key, {}});
        if (key == "Value")
            suppose::readValue(L, inst);
        return;
    }
    suppose::missedMember(L, inst, key);
}

// LeakD Env Logger
}

namespace suppose {

bool isSupposed(const Instance& object) { return object.standIn && object.standIn->game; }

InstanceRef makeStandIn(Env& env, const InstanceRef& parent, const std::string& name, const std::string& cls, bool sure) {
    if (parent && isSupposed(*parent) && !parent->standIn->sure &&
        (parent->isA("BaseRemoteEvent") || parent->isA("RemoteFunction") || parent->isA("BindableEvent") || parent->isA("BindableFunction"))) {
        parent->cls = api::findClass("Folder");
        shaped(env.L, parent, false);
    }
    std::string made = cls;
    if (made.empty()) {
        bool known = false;
        made = guessClass(parent, name, {}, known);
    }
    InstanceRef inst = createInstance(env, made);
    if (!inst)
        inst = createInstance(env, "Folder");
    services::initialiseInstance(env, inst);
    inst->name = name;
    inst->standIn = std::make_shared<StandIn>(StandIn{{}, {}, nullptr, true, sure, false, inst});
    prepare(*inst);
    setParent(nullptr, inst, parent);
    return inst;
}

std::string concreteClass(std::string_view asked) {
    static constexpr std::pair<std::string_view, const char*> kMade[] = {{"BasePart", "Part"}, {"FormFactorPart", "Part"}, {"PVInstance", "Model"},
        {"ValueBase", "IntValue"}, {"GuiObject", "Frame"}, {"GuiButton", "TextButton"}, {"GuiLabel", "TextLabel"}, {"LayerCollector", "ScreenGui"},
        {"GuiBase2d", "Frame"}, {"GuiBase", "Frame"}, {"LuaSourceContainer", "ModuleScript"}, {"BaseScript", "LocalScript"},
        {"BaseRemoteEvent", "RemoteEvent"}, {"BackpackItem", "Tool"}, {"Light", "PointLight"}, {"JointInstance", "Weld"}, {"TriangleMeshPart", "MeshPart"},
        {"Instance", "Folder"}, {"FaceInstance", "Decal"}};
    for (const auto& [abstract, made] : kMade)
        if (asked == abstract)
            return made;
    const api::Class* cls = api::findClass(asked);
    return cls && !(cls->flags & (api::kNotCreatable | api::kService)) && cls->isA("Instance") ? std::string(cls->name) : std::string();
}

bool become(lua_State* L, const InstanceRef& inst, std::string_view asked) {
    if (!isSupposed(*inst))
        return false;
    if (inst->isA(asked)) {
        if (!inst->standIn->sure)
            turnInto(L, inst, inst->cls);
        return true;
    }
    const std::string made = concreteClass(asked);
    const api::Class* cls = made.empty() ? nullptr : api::findClass(made);
    StandIn& s = *inst->standIn;
    if (!cls || !std::all_of(s.uses.begin(), s.uses.end(), [&](const StandIn::Use& u) { return fits(*cls, u); }))
        return false;
    turnInto(L, inst, cls);
    return true;
}

// by LeakD
std::string guessClass(const InstanceRef& parent, const std::string& name, const code::Use& use, bool& sure) {
    using W = code::Use::What;
    const std::span<const char* const> classes = classesIn(parent);
    sure = true;
    if (use.is(W::Instance))
        if (std::string made = concreteClass(use.name); !made.empty())
            return made;
    if (use.is(W::Method) && !isInstanceMethod(use.name))
        for (const char* each : classes) {
            const api::Class* cls = api::findClass(each);
            const api::Member* m = cls ? cls->findMember(use.name) : nullptr;
            if (m && m->kind == api::MemberKind::Function)
                return each;
        }
    if (use.is(W::Indexed)) {
        static constexpr std::string_view kTelling[] = {"OnClientEvent", "OnClientInvoke", "Event", "OnInvoke", "Value", "Position", "CFrame",
            "Touched", "PrimaryPart", "Text", "Visible", "Activated", "MouseButton1Click", "AbsolutePosition", "Triggered", "Health",
            "WalkSpeed", "Transparency", "Anchored", "SoundId", "AnimationId", "Handle"};
        if (use.name == "Handle")
            return "Tool";
        if (use.name == "HumanoidRootPart" || use.name == "Humanoid")
            return "Model";
        if (use.name == "Value")
            return valueClass(name);
        if (std::find(std::begin(kTelling), std::end(kTelling), use.name) != std::end(kTelling))
            for (const char* each : classes)
                if (const api::Class* cls = api::findClass(each); cls && cls->findMember(use.name))
                    return each;
    }
    sure = false;
    const std::string_view n = name;
    if (n == "Humanoid")
        return "Humanoid";
    if (n == "Head" || n == "Handle" || endsWith(n, {"Torso", "RootPart", "Hitbox", "HitBox", "Arm", "Leg", "Part"}))
        return "Part";
    if (n == "leaderstats" || endsWith(n, {"Stats", "Folder", "Data", "Settings", "Values"}))
        return "Folder";
    if (::rbx::commonClass(name) && n != "Animation" && n != "Sound")
        return name;
    if (endsWith(n, {"Remotes", "Events", "Functions", "Modules", "Controllers", "Packages"}))
        return "Folder";
    if (parent && parent->isA("BasePlayerGui"))
        return "ScreenGui";
    if (classes.data() == kShown) {
        if (endsWith(n, {"Button", "Btn"}))
            return "TextButton";
        if (endsWith(n, {"Label", "Text", "Title"}))
            return "TextLabel";
        return "Frame";
    }
    if (parent && (parent->isA("Backpack") || parent->isA("StarterPack")))
        return "Tool";
    if (classes.data() == kCounted && parent && !parent->isA("Player"))
        return valueClass(name);
    if (endsWith(n, {"RemoteEvent", "Event", "Remote"}))
        return "RemoteEvent";
    if (endsWith(n, {"RemoteFunction", "Function"}))
        return "RemoteFunction";
    if (endsWith(n, {"Controller", "Module", "Service", "Handler", "Manager", "Util", "Utils", "Config"}))
        return "ModuleScript";
    if (parent && !parent->isA("Workspace") && classes.data() == kPlaced)
        return "Model";
    if (parent && parent->isA("Folder") && classes.data() == kStored) {
        if (endsWith(parent->name, {"Remote", "Remotes", "RemoteEvents", "Events"}))
            return "RemoteEvent";
        if (endsWith(parent->name, {"RemoteFunctions", "Functions"}))
            return "RemoteFunction";
    }
    return "Folder";
}

// Discord: prostone_hel - leakd.fr
bool holdsItems(const Instance& object) {
    return !object.standIn->sample && (object.isA("Folder") || object.isA("Model") || object.isA("ModuleScript") || object.isA("GuiBase2d"));
}

std::string itemName(const std::string& folder) {
    if (folder.size() > 4 && folder.ends_with("ies"))
        return folder.substr(0, folder.size() - 3) + "y";
    if (folder.size() > 2 && folder.ends_with('s') && !folder.ends_with("ss"))
        return folder.substr(0, folder.size() - 1);
    return folder.substr(0, 80) + "Item";
}

void markSample(Instance& object) {
    if (object.standIn)
        object.standIn->sample = true;
}

}

void adaptStandIn(lua_State* L, const InstanceRef& inst, const std::string& key, int value) {
    if (inst->standIn->game) {
        if (threadInfo(L).internal || threadInfo(L).game || !suppose::active(L))
            return;
        Recording recording(envOf(L));
        adaptObject(L, inst, key, value);
        return;
    }
    if (value < 0 && lua_type(L, 2) == LUA_TSTRING) {
        std::string name = lua_tostring(L, 2);
        if (key == "GetPropertyChangedSignal") {
            learn(L, inst, name, -1);
            return;
        }
        bool waits = key == "WaitForChild" && !name.empty();
        if ((waits || ((key == "FindFirstChild" || key == "FindFirstChildOfClass") && commonClass(name))) && !inst->findFirstChild(name)) {
            tell(L, *inst->standIn);
            addChild(L, inst, name);
            return;
        }
    }
    learn(L, inst, key, value);
}

namespace assets {

// by LeakD - leakd.fr
InstanceRef standIn(Env& env, const std::string& address) {
    InstanceRef model = createInstance(env, "Model");
    model->standIn = std::make_shared<StandIn>(StandIn{address, {}, std::make_shared<bool>(false), false, false, false, {}});
    return model;
}

}
}
