// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

namespace rbx::services {
namespace {

struct Limb {
    const char* name;
    float size[3];
    float offset[3];
    const char* mesh;
    double mass;
    bool canCollide;
    const char* joint;
    const char* parent;
};

constexpr Limb kLimbs[] = {
    {"HumanoidRootPart", {2, 2, 1}, {0, 0, 0}, nullptr, 2.8, true, nullptr, nullptr},
    {"LowerTorso", {1.67224f, 0.6320915f, 1.037435f}, {0, -0.7440758f, 0.02012849f},
        "8650168573", 0.7676045, true, "Root", "HumanoidRootPart"},
    {"UpperTorso", {1.839078f, 1.901238f, 1.073312f}, {0.004630566f, -0.02230453f, -0.03021908f},
        "8650168468", 2.627004, true, "Waist", "LowerTorso"},
    {"Head", {1.19784f, 1.2024002f, 1.209131f}, {0.01421738f, 1.513034f, -0.009424448f},
        "8650168450", 0.86160123, false, "Neck", "UpperTorso"},
    {"LeftUpperArm", {0.9424357f, 1.212645f, 0.7589428f}, {-1.123936f, 0.250118f, 0.130744f},
        "8650168402", 0.607145, false, "LeftShoulder", "UpperTorso"},
    {"LeftLowerArm", {0.8118551f, 1.160545f, 0.9022701f}, {-1.390572f, -0.2767766f, 0.05023837f},
        "8650168418", 0.5950799, false, "LeftElbow", "LeftUpperArm"},
    {"LeftHand", {0.75315f, 0.8905298f, 0.772946f}, {-1.564324f, -0.920933f, -0.3282807f},
        "8650168403", 0.3628917, false, "LeftWrist", "LeftLowerArm"},
    {"RightUpperArm", {0.9426323f, 1.212644f, 0.7589428f}, {1.119633f, 0.2212355f, 0.04083443f},
        "8650168398", 0.6072714, false, "RightShoulder", "UpperTorso"},
    {"RightLowerArm", {0.8118551f, 1.160545f, 0.9022701f}, {1.341473f, -0.3256035f, -0.04975533f},
        "8650168400", 0.5950799, false, "RightElbow", "RightUpperArm"},
    {"RightHand", {0.75315f, 0.8905298f, 0.7729461f}, {1.470573f, -0.9459217f, -0.4821243f},
        "8650168401", 0.3628918, false, "RightWrist", "RightLowerArm"},
    {"LeftUpperLeg", {0.780766f, 1.742336f, 0.8535981f}, {-0.4599056f, -1.503321f, -0.1203256f},
        "8650168539", 0.8128385, false, "LeftHip", "LowerTorso"},
    {"LeftLowerLeg", {0.721389f, 1.263423f, 0.8535963f}, {-0.611851f, -2.258557f, -0.2066483f},
        "8650168545", 0.5445892, false, "LeftKnee", "LeftUpperLeg"},
    {"LeftFoot", {0.7213894f, 0.8200607f, 1.243002f}, {-0.6536951f, -2.583213f, -0.3325212f},
        "8650168537", 0.5147374, false, "LeftAnkle", "LeftLowerLeg"},
    {"RightUpperLeg", {0.780766f, 1.742316f, 0.8536513f}, {0.4520621f, -1.486377f, -0.167665f},
        "8650168571", 0.8128802, false, "RightHip", "LowerTorso"},
    {"RightLowerLeg", {0.7213891f, 1.263409f, 0.8536259f}, {0.5925703f, -2.2323f, -0.3699131f},
        "8650168540", 0.5446017, false, "RightKnee", "RightUpperLeg"},
    {"RightFoot", {0.7213895f, 0.8200727f, 1.243026f}, {0.6317415f, -2.564589f, -0.5573394f},
        "8650168542", 0.5147548, false, "RightAnkle", "RightLowerLeg"},
};

// by Prostone
void set(const InstanceRef& parent, const char* child, const char* property, Variant value) {
    if (InstanceRef found = parent ? parent->findFirstChild(child) : nullptr)
        found->properties[property] = std::move(value);
}

void setHead(const InstanceRef& head) {
    auto& p = head->properties;
    p["Locked"] = true;
    p["CenterOfMass"] = Vector3{0.000028729197f, 0.00054981647f, -0.0036916889f};
    CFrame pivot;
    pivot.position = {0, -2.537102f, 0.0058875382f};
    p["PivotOffset"] = pivot;
    p["CollisionFidelity"] = enumValue("CollisionFidelity", "Default");
    p["MeshSize"] = p["Size"];
    p["MeshId"] = std::string("rbxassetid://104250228361467");
    p["MeshContent"] = Content{1, "rbxassetid://104250228361467"};
    p["TextureID"] = std::string("rbxassetid://111568036844040");
    p["TextureContent"] = Content{1, "rbxassetid://111568036844040"};
}

}

InstanceRef buildCharacter(Env& env, const InstanceRef& player, const InstanceRef& workspace) {
    InstanceRef model = make(env, workspace, "Model", player->name.c_str());
    model->archivable = false;
    buildTree(env, model, kCharacter);

    InstanceRef humanoid = model->findFirstChildOfClass("Humanoid");
    const std::pair<const char*, double> scales[] = {{"BodyTypeScale", 0}, {"BodyProportionScale", 0}, {"BodyWidthScale", 1},
        {"BodyHeightScale", 1}, {"BodyDepthScale", 1}, {"HeadScale", 1}};
    for (const auto& [name, value] : scales)
        set(humanoid, name, "Value", value);

    const Color3 skin{0.9098039f, 0.7254902f, 0.5843138f};
    for (const char* key : {"HeadColor3", "LeftArmColor3", "LeftLegColor3", "RightArmColor3", "RightLegColor3", "TorsoColor3"})
        set(model, "Body Colors", key, skin);

    const Vector3 origin{4.491562f, 2.9980252f, 2.44438f};
    InstanceRef root;
    for (const Limb& limb : kLimbs) {
        InstanceRef part = model->findFirstChild(limb.name);
        CFrame cf;
        cf.position = dt::math::add(origin, {limb.offset[0], limb.offset[1], limb.offset[2]});
        const Vector3 size{limb.size[0], limb.size[1], limb.size[2]};
        part->properties["CFrame"] = cf;
        part->properties["Size"] = size;
        part->properties["Mass"] = double(float(limb.mass));
        part->properties["CanCollide"] = limb.canCollide;
        part->properties["AudioCanCollide"] = false;
        if (limb.mesh) {
            part->properties["Color"] = skin;
            part->properties["BrickColor"] = BrickColor{125};
            part->properties["MeshId"] = std::string("https://assetdelivery.roblox.com/v1/asset/?id=") + limb.mesh;
        } else {
            part->properties["Transparency"] = 1.0;
            root = part;
        }
        set(part, "OriginalSize", "Value", size);
        if (limb.joint) {
            InstanceRef joint = part->findFirstChild(limb.joint);
            InstanceRef parent = model->findFirstChild(limb.parent);
            const std::string rig = std::string(limb.joint) + "RigAttachment";
            joint->properties["Attachment0"] = parent ? parent->findFirstChild(rig) : InstanceRef{};
            joint->properties["Attachment1"] = part->findFirstChild(rig);
        }
    }
    InstanceRef head = model->findFirstChild("Head");
    setHead(head);

// made by Prostone - leakd.fr
    for (const char* name : {"VarietyShades02", "Hat1"}) {
        InstanceRef handle = model->findFirstChild(name)->findFirstChild("Handle");
        handle->properties["CFrame"] = partCFrame(*head);
        handle->properties["Size"] = Vector3{1, 1, 1};
        handle->properties["CanCollide"] = false;
        handle->properties["Massless"] = true;
        set(handle, "OriginalSize", "Value", Vector3{1, 1, 1});
    }

    model->properties["PrimaryPart"] = root;
    CFrame pivot;
    pivot.position = {4.491562f, 3.008037f, 2.44438f};
    model->properties["WorldPivot"] = pivot;

    auto& h = humanoid->properties;
    h["DisplayName"] = player->properties.count("DisplayName") ? player->properties["DisplayName"] : Variant(player->name);
    h["Health"] = 100.0;
    h["MaxHealth"] = 100.0;
    h["WalkSpeed"] = 16.0;
    h["JumpPower"] = 50.0;
    h["JumpHeight"] = double(7.2f);
    h["HipHeight"] = double(1.9980254f);
    h["UseJumpPower"] = false;
    h["RigType"] = enumValue("HumanoidRigType", "R15");
    h["RootPart"] = root;
    h["FloorMaterial"] = enumValue("Material", "Plastic");
    h["AutoRotate"] = true;
    h["AutoJumpEnabled"] = true;
    h["RequiresNeck"] = true;
    h["BreakJointsOnDeath"] = true;
    h["MaxSlopeAngle"] = 89.0;
    h["HealthDisplayDistance"] = 100.0;
    h["NameDisplayDistance"] = 100.0;
    return model;
}

}
