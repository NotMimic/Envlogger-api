// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include <cmath>
#include <map>
#include <string>

namespace rbx::services {
namespace {

#include "engine/services/rig_data.inc"

struct Animation {
    const char* path;
    const char* id;
    double weight;
};

constexpr Animation kR15Animations[] = {
    {"cheer/CheerAnim", "507770677", 0}, {"climb/ClimbAnim", "507765644", 0}, {"dance/Animation1", "507771019", 10},
    {"dance/Animation2", "507771955", 10}, {"dance/Animation3", "507772104", 10}, {"dance2/Animation1", "507776043", 10},
    {"dance2/Animation2", "507776720", 10}, {"dance2/Animation3", "507776879", 10}, {"dance3/Animation1", "507777268", 10},
    {"dance3/Animation2", "507777451", 10}, {"dance3/Animation3", "507777623", 10}, {"fall/FallAnim", "507767968", 0},
    {"idle/Animation1", "507766388", 9}, {"idle/Animation2", "507766666", 1}, {"jump/JumpAnim", "507765000", 0},
    {"laugh/LaughAnim", "507770818", 0}, {"point/PointAnim", "507770453", 0}, {"run/RunAnim", "913376220", 0},
    {"sit/SitAnim", "2506281703", 0}, {"swim/Swim", "913384386", 0}, {"swimidle/SwimIdle", "913389285", 0},
    {"toollunge/ToolLungeAnim", "522638767", 0}, {"toolnone/ToolNoneAnim", "507768375", 0},
    {"toolslash/ToolSlashAnim", "522635514", 0}, {"walk/WalkAnim", "913402848", 0}, {"wave/WaveAnim", "507770239", 0},
    {"mood/Animation1", "75129275006901", 0},
};
constexpr Animation kR6Animations[] = {
    {"idle/Animation1", "180435571", 9}, {"idle/Animation2", "180435792", 1}, {"walk/WalkAnim", "180426354", 0},
    {"run/RunAnim", "180426354", 0}, {"jump/JumpAnim", "125750702", 0}, {"climb/ClimbAnim", "180436334", 0},
    {"toolnone/ToolNoneAnim", "182393478", 0}, {"fall/FallAnim", "180436148", 0}, {"sit/SitAnim", "178130996", 0},
};

struct Motor {
    const char* name;
    const char* part0;
    const char* part1;
    float c0[12], c1[12];
};
#define RBX_SIDE_LEFT 0, 0, -1, 0, 1, 0, 1, 0, 0
#define RBX_SIDE_RIGHT 0, 0, 1, 0, 1, 0, -1, 0, 0
#define RBX_UPRIGHT -1, 0, 0, 0, 0, 1, 0, 1, 0
constexpr Motor kMotors[] = {
    {"RootJoint", "HumanoidRootPart", "Torso", {0, 0, 0, RBX_UPRIGHT}, {0, 0, 0, RBX_UPRIGHT}},
    {"Neck", "Torso", "Head", {0, 1, 0, RBX_UPRIGHT}, {0, -0.5f, 0, RBX_UPRIGHT}},
    {"Right Shoulder", "Torso", "Right Arm", {1, 0.5f, 0, RBX_SIDE_RIGHT}, {-0.5f, 0.5f, 0, RBX_SIDE_RIGHT}},
    {"Left Shoulder", "Torso", "Left Arm", {-1, 0.5f, 0, RBX_SIDE_LEFT}, {0.5f, 0.5f, 0, RBX_SIDE_LEFT}},
    {"Right Hip", "Torso", "Right Leg", {1, -1, 0, RBX_SIDE_RIGHT}, {0.5f, 1, 0, RBX_SIDE_RIGHT}},
    {"Left Hip", "Torso", "Left Leg", {-1, -1, 0, RBX_SIDE_LEFT}, {-0.5f, 1, 0, RBX_SIDE_LEFT}},
};

// made by Prostone - leakd.fr
CFrame frame(const float (&v)[12]) {
    CFrame cf;
    cf.position = {v[0], v[1], v[2]};
    cf.r = {v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]};
    return cf;
}

std::string_view lastName(std::string_view path) {
    size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string strip(std::string_view name, std::string_view suffix) {
    return std::string(name.ends_with(suffix) ? name.substr(0, name.size() - suffix.size()) : name);
}

InstanceRef childAttachment(const InstanceRef& part, const std::string& name) {
    return part ? part->findFirstChild(name) : nullptr;
}

}

InstanceRef buildDescriptionRig(Env& env, bool r15) {
    InstanceRef model = make(env, nullptr, "Model", "Player");
    if (!model)
        return nullptr;
    const RigNode* nodes = r15 ? kR15Rig : kR6Rig;
    const size_t count = r15 ? std::size(kR15Rig) : std::size(kR6Rig);
    const float headHeight = r15 ? 0 : 1.5f;
    std::map<std::string, InstanceRef, std::less<>> built;
    std::vector<std::pair<InstanceRef, InstanceRef>> joints;
    for (size_t i = 0; i < count; ++i) {
        const RigNode& node = nodes[i];
        std::string_view path = node.path;
        if (std::string_view(node.className) == "HumanoidDescription")
            continue;
        size_t slash = path.rfind('/');
        InstanceRef parent = slash == std::string_view::npos ? model : built[std::string(path.substr(0, slash))];
        std::string name(lastName(path));
        InstanceRef inst = make(env, parent, node.className, name.c_str());
        if (!inst)
            return nullptr;
        built[std::string(path)] = inst;
        auto& p = inst->properties;
        if (inst->isA("BasePart")) {
            const Vector3 size{node.size[0], node.size[1], node.size[2]};
            CFrame at;
            at.position = {node.offset[0], node.offset[1] + headHeight, node.offset[2]};
            p["Size"] = size;
            p["CFrame"] = at;
            p["Transparency"] = double(node.transparency);
        } else if (name == "OriginalSize" && parent) {
            auto size = parent->properties.find("Size");
            if (size != parent->properties.end())
                p["Value"] = size->second;
        } else if (inst->isA("AnimationConstraint") || inst->isA("BallSocketConstraint") ||
                   inst->isA("NoCollisionConstraint") || inst->isA("Motor6D")) {
            joints.emplace_back(inst, parent);
        } else if (inst->isA("SpecialMesh")) {
            p["MeshType"] = enumValue("MeshType", "Head");
            p["Scale"] = Vector3{1.25f, 1.25f, 1.25f};
        } else if (name == "face") {
            p["Texture"] = std::string("rbxasset://textures/face.png");
        }
    }

// LeakD Env Logger
    for (auto& [joint, part] : joints) {
        auto& p = joint->properties;
        if (joint->isA("Motor6D")) {
            for (const Motor& motor : kMotors)
                if (joint->name == motor.name) {
                    p["Part0"] = model->findFirstChild(motor.part0);
                    p["Part1"] = model->findFirstChild(motor.part1);
                    p["C0"] = frame(motor.c0);
                    p["C1"] = frame(motor.c1);
                }
        } else if (joint->isA("NoCollisionConstraint")) {
            p["Part0"] = part;
            p["Part1"] = model->findFirstChild(strip(joint->name, "NoCollision"));
        } else {
            std::string rig = strip(joint->name, "BallSocket") + "RigAttachment";
            p["Attachment1"] = childAttachment(part, rig);
            for (const InstanceRef& other : model->children)
                if (other != part)
                    if (InstanceRef attachment = childAttachment(other, rig))
                        p["Attachment0"] = attachment;
        }
    }

    if (InstanceRef animate = model->findFirstChild("Animate")) {
        const Animation* list = r15 ? kR15Animations : kR6Animations;
        const size_t total = r15 ? std::size(kR15Animations) : std::size(kR6Animations);
        for (size_t i = 0; i < total; ++i) {
            InstanceRef animation = built[std::string("Animate/") + list[i].path];
            if (!animation)
                continue;
            animation->properties["AnimationId"] = std::string("http://www.roblox.com/asset/?id=") + list[i].id;
            if (InstanceRef weight = animation->findFirstChild("Weight"))
                weight->properties["Value"] = list[i].weight;
        }
        if (InstanceRef scale = animate->findFirstChild("ScaleDampeningPercent"))
            scale->properties["Value"] = 1.0;
    }

    InstanceRef root = model->findFirstChild("HumanoidRootPart");
    InstanceRef humanoid = model->findFirstChildOfClass("Humanoid");
    if (!root || !humanoid)
        return nullptr;
    auto& h = humanoid->properties;
    h["Health"] = 100.0;
    h["MaxHealth"] = 100.0;
    h["WalkSpeed"] = 16.0;
    h["JumpPower"] = 50.0;
    h["JumpHeight"] = double(7.2f);
    h["UseJumpPower"] = true;
    h["HipHeight"] = r15 ? 2.192423105239868 : 0.0;
    h["RigType"] = enumValue("HumanoidRigType", r15 ? "R15" : "R6");
    h["RootPart"] = root;
    model->properties["PrimaryPart"] = r15 ? root : model->findFirstChild("Head");
    return model;
}

// by LeakD
}
