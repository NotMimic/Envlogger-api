// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <set>
#include <string>
#include <utility>

namespace rbx::services {
namespace {

std::vector<std::string> words(std::string_view list) {
    std::vector<std::string> out;
    for (size_t at = 0; at < list.size();) {
        const size_t end = std::min(list.find(' ', at), list.size());
        out.emplace_back(list.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

constexpr double kNone = std::numeric_limits<double>::infinity();
constexpr double kLargest = std::numeric_limits<float>::max();
constexpr double kAboveZero = std::numeric_limits<float>::denorm_min();
constexpr unsigned kNeverNaN = kNaNRefused | kNaNIsLow;

struct Range {
    const char* classes;
    const char* properties;
    PropertyRange range;
};
const Range kRanges[] = {
    {"AlignOrientation", "MaxAngularVelocity MaxTorque", {0, kNone, kNaNIsLow}},
    {"AlignPosition", "MaxAxesForce", {0, kNone}},
    {"AlignPosition", "MaxForce MaxVelocity", {0, kNone, kNaNIsLow}},
    {"AlignOrientation AlignPosition", "Responsiveness", {5, 200}},
    {"AngularVelocity", "MaxTorque", {0, kNone, kNaNIsLow}},
    {"AnimationConstraint", "AngularDamping AngularStrength LinearDamping LinearStrength MaxForce MaxTorque",
        {0, kNone, kNaNIsLow}},
    {"BallSocketConstraint", "MaxFrictionTorque Radius", {0, kNone, kNaNIsLow}},
    {"BallSocketConstraint", "TwistLowerAngle TwistUpperAngle", {-180, 180}},
    {"BallSocketConstraint", "UpperAngle", {0, 180}},
    {"BallSocketConstraint HingeConstraint RopeConstraint SlidingBallConstraint TorsionSpringConstraint UniversalConstraint",
        "Restitution", {0, 1}},
    {"CylindricalConstraint", "AngularResponsiveness", {5, 200}},
    {"CylindricalConstraint", "AngularRestitution", {0, 1}},
    {"CylindricalConstraint", "AngularSpeed MotorMaxTorque ServoMaxTorque", {0, kNone, kNaNIsLow}},
    {"CylindricalConstraint", "MotorMaxAngularAcceleration", {0, kNone}},
    {"CylindricalConstraint", "InclinationAngle LowerAngle UpperAngle", {-180, 180}},
    {"HingeConstraint", "AngularResponsiveness", {5, 200}},
    {"HingeConstraint", "AngularSpeed MotorMaxTorque Radius ServoMaxTorque", {0, kNone, kNaNIsLow}},
    {"HingeConstraint", "MotorMaxAcceleration", {0, kNone}},
    {"HingeConstraint", "LowerAngle UpperAngle", {-180, 180}},
    {"LineForce", "MaxForce", {0, kNone, kNaNIsLow}},
    {"RodConstraint", "Length", {0.2f, kNone, kNaNIsLow}},
    {"RodConstraint", "LimitAngle0 LimitAngle1", {0, 180}},
    {"RodConstraint", "Thickness", {0, kNone, kNaNIsLow}},
    {"RopeConstraint", "Length Thickness WinchForce WinchSpeed WinchTarget", {0, kNone, kNaNIsLow}},
    {"RopeConstraint", "WinchResponsiveness", {5, 200}},
    {"SlidingBallConstraint", "MotorMaxAcceleration MotorMaxForce ServoMaxForce Size Speed", {0, kNone, kNaNIsLow}},
    {"SpringConstraint TorsionSpringConstraint", "Coils", {0, 8}},
    {"SpringConstraint", "Damping MaxForce MinLength Radius Stiffness Thickness", {0, kNone, kNaNIsLow}},
    {"SpringConstraint", "FreeLength MaxLength", {0.1f, kNone, kNaNIsLow}},
    {"TorsionSpringConstraint", "Damping MaxTorque Radius Stiffness", {0, kNone, kNaNIsLow}},
    {"TorsionSpringConstraint", "MaxAngle", {0.1f, 180}},
    {"UniversalConstraint", "MaxAngle", {-180, 180}},
    {"UniversalConstraint", "Radius", {0, kNone, kNaNIsLow}},

// by LeakD
    {"AirController", "BalanceMaxTorque BalanceSpeed MoveMaxForce TurnMaxTorque TurnSpeedFactor", {0, kNone, kNeverNaN}},
    {"ClimbController", "AccelerationTime BalanceMaxTorque BalanceSpeed MoveMaxForce", {0, kNone, kNeverNaN}},
    {"ControllerBase", "MoveSpeedFactor", {0, kNone, kNeverNaN}},
    {"ControllerManager", "BaseMoveSpeed BaseTurnSpeed", {0, kNone, kNeverNaN}},
    {"ControllerPartSensor", "LadderSearchHeight LadderSearchOffset", {0, kNone, kNaNIsLow}},
    {"ControllerPartSensor", "SearchDistance", {-kNone, 15000, kNaNRefused}},
    {"GroundController", "AccelerationLean", {0, 1, kNaNRefused}},
    {"GroundController", "AccelerationTime BalanceMaxTorque BalanceSpeed DecelerationTime GroundOffset StandForce StandSpeed TurnSpeedFactor",
        {0, kNone, kNeverNaN}},
    {"GroundController", "Friction", {0, 2, kNeverNaN}},
    {"GroundController", "FrictionWeight", {0, 100, kNaNRefused}},
    {"SwimController", "AccelerationTime PitchMaxTorque PitchSpeedFactor RollMaxTorque RollSpeedFactor", {0, kNone, kNeverNaN}},
    {"Humanoid", "HealthDisplayDistance JumpHeight MaxHealth NameDisplayDistance WalkSpeed", {0, kNone, kNaNIsLow}},
    {"Humanoid", "HipHeight", {-2048, 2048, kNaNRefused}},
    {"Player", "CameraMaxZoomDistance", {-kNone, 100000}},
    {"Player", "CameraMinZoomDistance", {0.5f, kNone}},
    {"Player", "HealthDisplayDistance NameDisplayDistance", {0, kNone}},
    {"UserInputService", "MouseDeltaSensitivity", {-kNone, 10}},
    {"Humanoid", "JumpPower", {0, 1000}},
    {"Humanoid", "MaxSlopeAngle", {0, 89.9f}},
    {"FaceControls",
        "ChinRaiser ChinRaiserUpperLip Corrugator EyesLookDown EyesLookLeft EyesLookRight EyesLookUp FlatPucker Funneler JawDrop "
        "JawLeft JawRight LeftBrowLowerer LeftCheekPuff LeftCheekRaiser LeftDimpler LeftEyeClosed LeftEyeUpperLidRaiser "
        "LeftInnerBrowRaiser LeftLipCornerDown LeftLipCornerPuller LeftLipStretcher LeftLowerLipDepressor LeftNoseWrinkler "
        "LeftOuterBrowRaiser LeftUpperLipRaiser LipPresser LipsTogether LowerLipSuck MouthLeft MouthRight Pucker "
        "RightBrowLowerer RightCheekPuff RightCheekRaiser RightDimpler RightEyeClosed RightEyeUpperLidRaiser "
        "RightInnerBrowRaiser RightLipCornerDown RightLipCornerPuller RightLipStretcher RightLowerLipDepressor "
        "RightNoseWrinkler RightOuterBrowRaiser RightUpperLipRaiser TongueDown TongueOut TongueUp UpperLipSuck", {0, 1}},
    {"SkateboardPlatform", "Steer Throttle", {-1, 1}},
    {"VehicleSeat", "SteerFloat ThrottleFloat", {-1, 1}},
    {"WrapLayer", "Puffiness", {-1, 1}},
    {"WrapLayer", "TargetShaping", {0, 1, kNaNRefused}},
    {"WrapTarget", "Stiffness", {0, 1}},

    {"BasePart", "CollisionGroupId", {-1, 31}},
    {"BasePart", "Elasticity", {0, 1}},
    {"BasePart", "Friction", {0, 2}},
    {"Dialog", "TriggerDistance", {0, 400}},
    {"DragDetector", "MaxDragAngle MinDragAngle", {-180, 180}},
    {"DragDetector", "MaxForce MaxTorque", {0, kNone, kNaNIsLow}},
    {"DragDetector", "TrackballRadialPullFactor TrackballRollFactor", {0, 1}},
    {"Terrain", "GrassLength", {0.1f, 1}},
    {"Terrain", "WaterReflectance WaterTransparency WaterWaveSize", {0, 1}},
    {"Terrain", "WaterWaveSpeed", {0, 100}},
    {"Workspace", "AirDensity", {0, 10}},
    {"Workspace", "AirTurbulenceIntensity", {0, 1}},
    {"Workspace", "FallenPartsDestroyHeight", {-50000, 50000}},

// Discord: prostone_hel - leakd.fr
    {"Decal", "EmissiveStrength", {0, kNone}},
    {"Decal", "Rotation", {0, 360}},
    {"Decal", "Shiny", {kAboveZero, kNone, kIgnoredOutside}},
    {"Decal", "Specular", {0, kNone, kIgnoredOutside}},
    {"Texture", "StudsPerTileU StudsPerTileV", {kAboveZero, kNone, kIgnoredOutside | kNaNRefused}},
    {"MaterialVariant SurfaceAppearance TerrainDetail", "EmissiveStrength", {0, kNone}},
    {"MaterialVariant TerrainDetail", "StudsPerTile", {kAboveZero, kNone, kIgnoredOutside}},
    {"FloorWire", "StudsBetweenTextures", {kAboveZero, kNone, kIgnoredOutside | kNaNRefused}},
    {"Decal MaterialVariant SurfaceAppearance TerrainDetail", "EmissiveTint", {0, 1}},
    {"SurfaceAppearance", "Color", {0, 1}},

    {"Beam Decal Explosion Fire ParticleEmitter Smoke Sparkles Trail", "LocalTransparencyModifier", {0, 1}},
    {"Beam Trail", "LightEmission LightInfluence", {0, 1}},
    {"Beam ParticleEmitter ParticleEmitter2D Trail", "Brightness", {0, 10000}},
    {"Beam Trail", "TextureLength", {0.1f, kNone, kNaNIsLow}},
    {"Beam", "Segments", {1, 1000, kNaNIsLow}},
    {"Beam", "Width0 Width1", {0, kNone, kNaNIsLow}},
    {"Trail", "Lifetime", {0.01f, 20}},
    {"Trail", "MaxLength MinLength", {0, kNone, kNaNIsLow}},
    {"ParticleEmitter ParticleEmitter2D", "FlipbookSizeX FlipbookSizeY", {1, 64}},
    {"ParticleEmitter ParticleEmitter2D", "TimeScale", {0, 1}},
    {"ParticleEmitter2D", "Blend", {0, 1}},
    {"Explosion", "BlastRadius", {0, 100}},
    {"Explosion", "DestroyJointRadiusPercent", {0, 1}},
    {"Fire", "Heat", {-25, 25}},
    {"Fire", "Size", {2, 30}},
    {"Smoke", "Opacity", {0, 1}},
    {"Smoke", "RiseVelocity", {-25, 25}},
    {"Smoke", "Size", {0.1f, 100}},
    {"Atmosphere", "Density Offset", {0, 1}},
    {"Atmosphere", "Glare Haze", {0, 10}},
    {"Atmosphere", "StartDistance", {0, kNone, kNaNIsLow}},
    {"Clouds", "Cover Density", {0, 1}},
    {"ColorCorrectionEffect", "ColorLutIntensity", {0, 1}},
    {"DepthOfFieldEffect", "FarIntensity NearIntensity", {0, 1}},
    {"DepthOfFieldEffect", "FocusDistance", {0, 500}},
    {"DepthOfFieldEffect", "InFocusRadius", {-500, 500}},
    {"HapticEffect", "Radius", {0.1f, kNone, kNaNIsLow}},
    {"Light", "Brightness", {0, kNone}},
    {"PointLight SpotLight SurfaceLight", "Range", {0, 120}},
    {"SpotLight SurfaceLight", "Angle", {0, 180}},
    {"Lighting", "EnvironmentDiffuseScale EnvironmentSpecularScale ShadowSoftness", {0, 1}},
    {"Sky", "MoonAngularSize SunAngularSize", {0, 60}},
    {"Sky", "StarCount", {0, 5000, kNaNIsLow}},

// by LeakD - leakd.fr
    {"BillboardGui SurfaceGui", "Brightness", {0, 10000}},
    {"BillboardGui", "DistanceLowerLimit DistanceStep", {0, kNone, kNaNIsLow}},
    {"SurfaceGui", "MaxDistance", {0, kNone}},
    {"SurfaceGui", "PixelsPerStud", {1, 10000}},
    {"CanvasGroup", "GroupColor3 GroupTransparency", {0, 1}},
    {"GuiObject", "AnchorPoint", {0, 1, kNaNIsLow}},
    {"GuiObject", "BorderSizePixel", {0, 100}},
    {"ImageButton ImageLabel InputActionLabel ViewportFrame", "ImageTransparency", {0, 1}},
    {"InputActionLabel", "TextSize", {1, 200}},
    {"InputActionLabel", "TextTransparency", {0, 1}},
    {"ScrollingFrame", "ScrollBarImageTransparency", {0, 1}},
    {"ScrollingFrame", "ScrollBarThickness", {0, kNone}},
    {"TextBox TextButton TextLabel", "LineHeight", {0, 3}},
    {"TextBox TextButton TextLabel", "MaxVisibleGraphemes", {-1, kNone}},
    {"UIBlur UIShadow", "Transparency", {0, 1}},
    {"UIDragDetector", "SelectionModeDragSpeed SelectionModeRotateSpeed", {0, kNone, kNaNIsLow}},
    {"UIPageLayout", "TweenTime", {0.01f, kNone, kNaNIsLow}},
    {"UIScale", "Scale", {1e-7f, 1000}},
    {"UIStroke", "ZIndex", {0, kNone}},
    {"UITextSizeConstraint", "MaxTextSize MinTextSize", {1, 100, kNaNIsLow}},
    {"HandleAdornment", "ZIndex", {-kNone, 10, kIgnoredOutside}},
    {"CylinderHandleAdornment", "Angle", {0, 360}},
    {"PyramidHandleAdornment", "Sides", {3, 32}},
    {"WireframeHandleAdornment", "Thickness", {0, kNone, kNeverNaN}},
    {"InputBinding", "Deadzone PressedThreshold", {0, 1}},
    {"InputBinding", "PointerIndex", {0, 10}},
    {"InputBinding", "ReleasedThreshold", {0, kNone}},
    {"InputBinding", "ResponseCurve", {1, 10}},

    {"Sound SoundGroup VideoFrame AudioFader AudioPlayer", "Volume", {0, 10, kNaNRefused}},
    {"Sound AudioPlayer AudioTextToSpeech", "PlaybackSpeed", {0, 20, kNaNRefused}},
    {"Sound AudioPlayer AudioTextToSpeech", "TimePosition", {-kNone, kNone, kNaNRefused}},
    {"Sound", "RollOffMaxDistance RollOffMinDistance", {0, kLargest, kNaNRefused}},
    {"SoundService", "DistanceFactor", {0, kNone}},
    {"SoundService", "DopplerScale RolloffScale", {0.001f, kNone}},
    {"DistortionSoundEffect", "Level", {-kNone, kNone, kNaNRefused}},
    {"EchoSoundEffect", "Delay DryLevel Feedback WetLevel", {-kNone, kNone, kNaNRefused}},
    {"EqualizerSoundEffect", "HighGain LowGain MidGain", {-kNone, kNone, kNaNRefused}},
    {"PitchShiftSoundEffect", "Octave", {-kNone, kNone, kNaNRefused}},
    {"ReverbSoundEffect", "DecayTime Density Diffusion DryLevel WetLevel", {-kNone, kNone, kNaNRefused}},
    {"AudioChorus", "Depth Mix", {0, 1, kNaNRefused}},
    {"AudioChorus AudioFlanger", "Rate", {0, 20, kNaNRefused}},
    {"AudioCompressor", "Attack", {0.0001f, 0.5, kNaNRefused}},
    {"AudioCompressor", "MakeupGain", {-30, 30, kNaNRefused}},
    {"AudioCompressor", "Ratio", {1, 50, kNaNRefused}},
    {"AudioCompressor", "Release", {0.01f, 5, kNaNRefused}},
    {"AudioCompressor", "Threshold", {-60, 0, kNaNRefused}},
    {"AudioDeviceInput AudioTextToSpeech AudioWindSynthesizer", "Volume", {0, 3, kNaNRefused}},
    {"AudioDistortion", "Level", {0, 1, kNaNRefused}},
    {"AudioEcho", "DelayTime", {0.001f, 5, kNaNRefused}},
    {"AudioEcho", "DryLevel WetLevel", {-80, 10, kNaNRefused}},
    {"AudioEcho", "Feedback", {0, 1, kNaNRefused}},
    {"AudioEcho", "RampTime", {0, 60000, kNaNRefused}},
    {"AudioEqualizer", "HighGain LowGain MidGain", {-80, 10, kNaNRefused}},
    {"AudioEqualizer", "MidRange", {200, 20000}},
    {"AudioFilter", "Frequency", {20, 22000, kNaNRefused}},
    {"AudioFilter", "Gain", {-30, 30, kNaNRefused}},
    {"AudioFilter", "Q", {0.1f, 10, kNaNRefused}},
    {"AudioFlanger", "Depth", {0.01f, 1, kNaNRefused}},
    {"AudioFlanger", "Mix", {0, 1, kNaNRefused}},
    {"AudioGate", "Attack Release", {0.001f, 5, kNaNRefused}},
    {"AudioGate", "Threshold", {-80, 30}},
    {"AudioLimiter", "MaxLevel", {-12, 0, kNaNRefused}},
    {"AudioLimiter", "Release", {0.001f, 1, kNaNRefused}},
    {"AudioPitchShifter", "Pitch", {0.5, 2, kNaNRefused}},
    {"AudioReverb", "DecayRatio Density Diffusion", {0.1f, 1, kNaNRefused}},
    {"AudioReverb", "DecayTime", {0.1f, 20, kNaNRefused}},
    {"AudioReverb", "DryLevel WetLevel", {-80, 20, kNaNRefused}},
    {"AudioReverb", "EarlyDelayTime", {0, 0.3f, kNaNRefused}},
    {"AudioReverb", "HighCutFrequency LowShelfFrequency ReferenceFrequency", {20, 20000, kNaNRefused}},
    {"AudioReverb", "LateDelayTime", {0, 0.1f, kNaNRefused}},
    {"AudioReverb", "LowShelfGain", {-36, 12, kNaNRefused}},
    {"AudioTextToSpeech", "Pitch", {-12, 12, kNaNRefused}},
    {"AudioTextToSpeech", "Speed", {0.5, 2, kNaNRefused}},
    {"AudioTremolo", "Depth Duty Shape Square", {0, 1, kNaNRefused}},
    {"AudioTremolo", "Frequency", {0, 20, kNaNRefused}},
    {"AudioTremolo", "Skew", {-1, 1, kNaNRefused}},
};

// leakd.fr
struct Events {
    const char* classes;
    const char* properties;
    const char* told;
    Tells when = Tells::Change;
};
const Events kEvents[] = {
    {"AlignOrientation", "Mode", "Attachment1 * ~PrimaryAxis ~SecondaryAxis ~LookAtPosition ~Attachment1"},
    {"AlignOrientation", "RigidityEnabled", "~MaxTorque ~MaxAngularVelocity ~Responsiveness *"},
    {"AlignPosition", "ForceLimitMode", "~MaxForce ~MaxAxesForce ~ForceRelativeTo *"},
    {"AlignPosition", "Mode", "* Attachment1 ~Position ~Attachment1"},
    {"AlignPosition", "RigidityEnabled",
        "* ~Responsiveness ~MaxVelocity ~ForceLimitMode ~MaxForce ~MaxAxesForce ~ForceRelativeTo ~Attachment1"},
    {"AngularVelocity Torque VectorForce", "RelativeTo", "* ~Attachment1"},
    {"BallSocketConstraint", "LimitsEnabled",
        "~Restitution ~UpperAngle ~TwistLimitsEnabled ~TwistUpperAngle ~TwistLowerAngle *"},
    {"BallSocketConstraint", "TwistLimitsEnabled", "~TwistUpperAngle ~TwistLowerAngle *"},
    {"CylindricalConstraint", "AngularActuatorType",
        "~MotorMaxTorque ~AngularVelocity ~MotorMaxAngularAcceleration ~ServoMaxTorque ~AngularSpeed ~TargetAngle "
        "~AngularResponsiveness ~SoftlockAngularServoUponReachingTarget *"},
    {"CylindricalConstraint", "AngularLimitsEnabled", "~UpperAngle ~LowerAngle ~AngularRestitution *"},
    {"HingeConstraint", "ActuatorType",
        "~MotorMaxTorque ~AngularVelocity ~MotorMaxAcceleration ~ServoMaxTorque ~AngularSpeed ~TargetAngle "
        "~AngularResponsiveness ~SoftlockServoUponReachingTarget *"},
    {"HingeConstraint", "AngularResponsiveness", "*", Tells::EveryWrite},
    {"HingeConstraint", "LimitsEnabled", "~UpperAngle ~LowerAngle ~Restitution *"},
    {"LinearVelocity", "ForceLimitMode", "* ~MaxForce ~MaxAxesForce ~MaxPlanarAxesForce"},
    {"LinearVelocity", "ForceLimitsEnabled", "* ~ForceLimitMode ~MaxForce ~MaxAxesForce ~MaxPlanarAxesForce"},
    {"LinearVelocity", "PrimaryTangentAxis", "* SecondaryTangentAxis"},
    {"LinearVelocity", "SecondaryTangentAxis", "*", Tells::OtherValue},
    {"LinearVelocity", "RelativeTo",
        "* ~Attachment1 ~PrimaryTangentAxis ~SecondaryTangentAxis ~LineDirection ~VectorVelocity"},
    {"LinearVelocity", "VelocityConstraintMode",
        "* ~LineDirection ~LineVelocity ~PrimaryTangentAxis ~SecondaryTangentAxis ~PlaneVelocity ~VectorVelocity ~MaxForce "
        "~MaxPlanarAxesForce ~MaxAxesForce"},
    {"RodConstraint", "LimitsEnabled", "~LimitAngle0 ~LimitAngle1 *"},
    {"RopeConstraint", "WinchEnabled", "WinchTarget WinchSpeed WinchForce *"},
    {"SlidingBallConstraint", "ActuatorType",
        "~MotorMaxForce ~MotorMaxAcceleration ~Velocity ~ServoMaxForce ~LinearResponsiveness ~Speed ~TargetPosition "
        "~SoftlockServoUponReachingTarget *"},
    {"SlidingBallConstraint", "LimitsEnabled", "~LowerLimit ~UpperLimit ~Restitution *"},
    {"SpringConstraint", "LimitsEnabled", "~MinLength ~MaxLength *"},
    {"TorsionSpringConstraint", "LimitsEnabled", "~MaxAngle *"},
    {"UniversalConstraint", "LimitsEnabled", "~MaxAngle ~Restitution *"},
    {"Motor", "DesiredAngle", "* CurrentAngle"},
    {"AnimationConstraint Motor6D", "Transform", ""},

// by Prostone
    {"BasePart", "Anchored", "* AssemblyMass AssemblyCenterOfMass"},
    {"BasePart", "AssemblyAngularVelocity AssemblyLinearVelocity", ""},
    {"BasePart", "Massless", "* AssemblyMass"},
    {"BasePart", "Material MaterialVariant", "* ~CurrentPhysicalProperties"},
    {"BasePart", "CustomPhysicalProperties", "~CurrentPhysicalProperties * AssemblyMass AssemblyCenterOfMass"},
    {"BasePart", "Size", "* AssemblyMass Mass"},
    {"BasePart", "BackSurface", "* BackSurfaceInput"},
    {"BasePart", "BottomSurface", "* BottomSurfaceInput"},
    {"BasePart", "FrontSurface", "* FrontSurfaceInput"},
    {"BasePart", "LeftSurface", "* LeftSurfaceInput"},
    {"BasePart", "RightSurface", "* RightSurfaceInput"},
    {"BasePart", "TopSurface", "* TopSurfaceInput"},
    {"Part", "Shape", "AssemblyMass AssemblyCenterOfMass * AssemblyMass AssemblyCenterOfMass"},
    {"Part", "shape", "AssemblyMass AssemblyCenterOfMass *"},
    {"BasePart", "DraggingV1", ""},
    {"Fire", "Size", "!size_xml *"},
    {"Fire", "Heat", "!heat_xml *"},
    {"Camera", "CFrame", "* CoordinateFrame"},
    {"DragDetector", "DragStyle", "* TrackballRadialPullFactor TrackballRollFactor"},
    {"DragDetector", "ResponseStyle", "* ApplyAtCenterOfMass MaxForce MaxTorque Responsiveness"},
    {"Decal", "Rotation UVOffset UVScale", "* *"},
    {"Decal", "Texture TextureContent", "TextureContent Texture ColorMap ColorMapContent"},
    {"ControllerPartSensor", "SearchDistance", "*", Tells::OtherValue},
    {"Smoke", "Opacity", "!opacity_xml *", Tells::OtherValue},
    {"Smoke", "RiseVelocity", "!riseVelocity_xml *", Tells::OtherValue},
    {"Smoke", "Size", "!size_xml *", Tells::OtherValue},
    {"FloorWire", "CycleOffset Texture TextureSize Velocity WireRadius", ""},
    {"FloorWire", "StudsBetweenTextures", "*", Tells::EveryWrite},
    {"DynamicRotate", "BaseAngle", ""},
    {"Humanoid", "CameraOffset TargetPoint", ""},
    {"Animator", "PreferLodEnabled", ""},
    {"AnimationTrack", "Priority", ""},
    {"EulerRotationCurve", "RotationOrder", ""},
    {"BodyColors", "HeadColor3", "HeadColor *"},
    {"BodyColors", "LeftArmColor3", "LeftArmColor *"},
    {"BodyColors", "LeftLegColor3", "LeftLegColor *"},
    {"BodyColors", "RightArmColor3", "RightArmColor *"},
    {"BodyColors", "RightLegColor3", "RightLegColor *"},
    {"BodyColors", "TorsoColor3", "TorsoColor *"},
    {"CharacterMesh", "BaseTextureContent", "* BaseTextureId"},
    {"CharacterMesh", "MeshContent", "* MeshId"},
    {"CharacterMesh", "OverlayTextureContent", "* OverlayTextureId"},
    {"CustomEventReceiver", "Source", "*", Tells::OtherValue},
    {"AvatarBodyRules", "CustomBuildBodyType", "* CustomBodyTypeScale"},
    {"AvatarBodyRules", "CustomBuildHead", "* CustomHeadScale"},
    {"AvatarBodyRules", "CustomBuildHeight", "* CustomHeightScale"},
    {"AvatarBodyRules", "CustomBuildProportions", "* CustomProportionsScale"},
    {"AvatarBodyRules", "CustomBuildWidth", "* CustomWidthScale"},
    {"AvatarBodyRules", "CustomWorldHeight", "* CustomHeight"},
    {"AvatarCollisionRules", "TouchAndQueryDetectionMode", "* HitAndTouchDetectionMode"},

// made by Prostone - leakd.fr
    {"GuiObject", "BackgroundColor3", "BackgroundColor *"},
    {"GuiObject", "BorderColor3", "BorderColor *"},
    {"GuiObject", "Interactable", "GuiState *"},
    {"TextBox TextButton TextLabel", "FontFace", "* Font"},
    {"TextBox TextButton TextLabel", "Text", "* ContentText"},
    {"TextBox TextButton TextLabel", "TextColor3", "TextColor *"},
    {"TextBox TextButton TextLabel", "TextSize", "* FontSize"},
    {"TextBox", "ShowNativeInput", "*", Tells::EveryWrite},
    {"UICorner", "TopLeftRadius", "* CornerRadius"},
    {"WireframeHandleAdornment", "Scale", ""},

    {"AudioEmitter AudioListener", "AcousticSimulationEnabled", "SimulationFidelity *"},
    {"AudioPlayer", "Asset", "IsReady TimeLength AssetId * ~AudioContent"},
    {"AudioPlayer", "AudioContent", "IsReady TimeLength AssetId Asset *"},
    {"AudioSearchParams", "AudioSubType", "* AudioSubtype"},
    {"Sound", "PlaybackRegionsEnabled", "* ~LoopRegion ~PlaybackRegion"},
    {"Sound", "PlaybackSpeed", "* Pitch"},
    {"Sound", "RollOffMaxDistance", "* MaxDistance"},
    {"Sound", "RollOffMinDistance", "* MinDistance"},

    {"ExperienceInviteOptions", "InviteMessageId InviteUser LaunchData PromptMessage", ""},
    {"TeleportOptions", "ServerInstanceId ShouldReserveServer", ""},
};

Variant same(const Variant& value) { return value; }

Variant toBrick(const Variant& color) { return dt::nearestBrickColor(std::get<Color3>(color)); }
Variant fromBrick(const Variant& brick) { return dt::brickColorColor(std::get<BrickColor>(brick).number); }

Variant toFontItem(const Variant& value) {
    const Font& face = std::get<Font>(value);
    const api::Enum* fonts = api::findEnum("Font");
    for (const api::EnumItem& item : fonts->all())
        if (std::optional<Font> font = dt::fontFromEnumValue(item.value);
            font && font->family == face.family && font->weight == face.weight && font->style == face.style)
            return EnumValue{fonts, &item};
    return EnumValue{fonts, fonts->byName("Unknown")};
}
Variant fromFontItem(const Variant& value) {
    const EnumValue& item = std::get<EnumValue>(value);
    if (!item.item || std::string_view(item.item->name) == "Unknown")
        return {};
    std::optional<Font> font = dt::fontFromEnumValue(item.item->value);
    return font ? Variant(*font) : Variant();
}

// LeakD Env Logger
double pixelsOf(const api::EnumItem& size) { return std::atof(size.name + 4); }
Variant toFontSize(const Variant& value) {
    const double pixels = std::get<double>(value);
    const api::Enum* sizes = api::findEnum("FontSize");
    const api::EnumItem* best = sizes->byName("Size96");
    for (const api::EnumItem& size : sizes->all())
        if (pixelsOf(size) != 42 && pixelsOf(size) >= pixels && pixelsOf(size) < pixelsOf(*best))
            best = &size;
    return EnumValue{sizes, best};
}
Variant fromFontSize(const Variant& value) {
    const EnumValue& size = std::get<EnumValue>(value);
    return size.item ? Variant(pixelsOf(*size.item)) : Variant();
}

Variant toSparkle(const Variant& value) {
    const Color3& c = std::get<Color3>(value);
    return Color3{c.r * 255.0f / 144, c.g * 255.0f / 25, c.b};
}
Variant fromSparkle(const Variant& value) {
    const Color3& c = std::get<Color3>(value);
    return Color3{c.r * 144.0f / 255, c.g * 25.0f / 255, c.b};
}

Variant toWhole(const Variant& value) { return std::round(std::get<double>(value)) + 0.0; }

Variant toSpread(const Variant& value) { return double(std::get<Vector2>(value).x); }
Variant fromSpread(const Variant& value) {
    const float spread = float(std::get<double>(value));
    return Vector2{spread, spread};
}

Variant toFidelity(const Variant& value) {
    return enumValue("AudioSimulationFidelity", std::get<bool>(value) ? "Automatic" : "None");
}
Variant fromFidelity(const Variant& value) {
    const EnumValue& item = std::get<EnumValue>(value);
    return item.item && std::string_view(item.item->name) != "None";
}

Variant toAssetNumber(const Variant& value) {
    constexpr std::string_view kScheme = "rbxassetid://";
    const std::string& uri = std::get<Content>(value).uri;
    return uri.starts_with(kScheme) ? std::strtod(uri.c_str() + kScheme.size(), nullptr) : 0.0;
}
Variant fromAssetNumber(const Variant& value) {
    char uri[64];
    std::snprintf(uri, sizeof uri, "rbxassetid://%.0f", std::get<double>(value));
    return std::get<double>(value) == 0 ? Content{} : Content{1, uri};
}

// by LeakD
Variant toHitDetection(const Variant& value) { return enumValue("AvatarSettingsHitAndTouchDetectionMode", std::get<EnumValue>(value).item->name); }
Variant fromHitDetection(const Variant& value) {
    return enumValue("AvatarSettingsTouchAndQueryDetectionMode", std::get<EnumValue>(value).item->name);
}

struct View {
    const char* classes;
    const char* name;
    const char* shown;
    Variant (*read)(const Variant& shown);
    Variant (*write)(const Variant& given);
    const char* told = nullptr;
};
constexpr View kViews[] = {
    {"GuiObject", "BackgroundColor", "BackgroundColor3", toBrick, fromBrick},
    {"GuiObject", "BorderColor", "BorderColor3", toBrick, fromBrick},
    {"GuiObject", "Transparency", "BackgroundTransparency", same, same},
    {"TextBox TextButton TextLabel", "TextColor", "TextColor3", toBrick, fromBrick},
    {"TextBox TextButton TextLabel", "Font", "FontFace", toFontItem, fromFontItem},
    {"TextBox TextButton TextLabel", "FontSize", "TextSize", toFontSize, fromFontSize},
    {"GuiBase3d", "Color", "Color3", toBrick, fromBrick},
    {"SelectionBox SelectionSphere", "SurfaceColor", "SurfaceColor3", toBrick, fromBrick},
    {"BodyColors", "HeadColor", "HeadColor3", toBrick, fromBrick},
    {"BodyColors", "LeftArmColor", "LeftArmColor3", toBrick, fromBrick},
    {"BodyColors", "LeftLegColor", "LeftLegColor3", toBrick, fromBrick},
    {"BodyColors", "RightArmColor", "RightArmColor3", toBrick, fromBrick},
    {"BodyColors", "RightLegColor", "RightLegColor3", toBrick, fromBrick},
    {"BodyColors", "TorsoColor", "TorsoColor3", toBrick, fromBrick},
    {"Sparkles", "Color", "SparkleColor", toSparkle, fromSparkle},
    {"VehicleSeat", "Steer", "SteerFloat", toWhole, same},
    {"VehicleSeat", "Throttle", "ThrottleFloat", toWhole, same},
    {"ParticleEmitter", "VelocitySpread", "SpreadAngle", toSpread, fromSpread},
    {"DoubleConstrainedValue IntConstrainedValue", "ConstrainedValue", "Value", same, same},
    {"Decal", "ColorMap", "Texture", same, same},
    {"Decal", "ColorMapContent", "TextureContent", same, same},
    {"CharacterMesh", "BaseTextureId", "BaseTextureContent", toAssetNumber, fromAssetNumber},
    {"CharacterMesh", "MeshId", "MeshContent", toAssetNumber, fromAssetNumber},
    {"CharacterMesh", "OverlayTextureId", "OverlayTextureContent", toAssetNumber, fromAssetNumber},
    {"AvatarCollisionRules", "HitAndTouchDetectionMode", "TouchAndQueryDetectionMode", toHitDetection, fromHitDetection},
    {"AudioEmitter AudioListener", "SimulationFidelity", "AcousticSimulationEnabled", toFidelity, fromFidelity,
        "AcousticSimulationEnabled SimulationFidelity"},
    {"TeleportOptions", "ReservedServerAccessCode", "ReservedServerId", same, same, ""},
};

template <size_t I>
void getView(lua_State* L, const InstanceRef& self) {
    dt::push(L, kViews[I].read(getProperty(*self, kViews[I].shown)));
}

// Discord: prostone_hel - leakd.fr
template <size_t I>
bool writeView(lua_State* L, const InstanceRef& self, Variant& value) {
    constexpr View view = kViews[I];
    const Variant shown = view.write(value);
    if (shown.index() == 0)
        return false;
    if (!view.told)
        setProperty(L, self, view.shown, shown);
    else if (storeProperty(L, self, view.shown, shown))
        tellChanges(L, self, view.told);
    return false;
}

template <size_t... I>
void registerViews(std::index_sequence<I...>) {
    auto add = [](const View& view, PropertyGetter get, PropertyRule write) {
        for (const std::string& cls : words(view.classes)) {
            registerProperty(cls.c_str(), view.name, get, nullptr);
            registerPropertyRule(cls.c_str(), view.name, write);
        }
    };
    (add(kViews[I], getView<I>, writeView<I>), ...);
}

const View* viewOf(const Instance& inst, std::string_view name) {
    for (const View& view : kViews)
        if (name == view.name)
            for (const std::string& cls : words(view.classes))
                if (inst.isA(cls))
                    return &view;
    return nullptr;
}

struct ContentPair {
    const char* classes;
    const char* id;
    const char* content;
    bool idFirst = false;
    bool idTold = true;
};
constexpr ContentPair kContentPairs[] = {
    {"Animation", "AnimationId", "AnimationContent", true},
    {"MeshPart", "TextureID", "TextureContent", true},
    {"VideoFrame", "Video", "VideoContent", true},
    {"Sound", "SoundId", "AudioContent", true},
    {"AudioPlayer", "Asset", "AudioContent"},
    {"ImageButton ImageHandleAdornment ImageLabel", "Image", "ImageContent"},
    {"ImageButton", "HoverImage", "HoverImageContent"},
    {"ImageButton", "PressedImage", "PressedImageContent"},
    {"ScrollingFrame", "BottomImage", "BottomImageContent"},
    {"ScrollingFrame", "MidImage", "MidImageContent"},
    {"ScrollingFrame", "TopImage", "TopImageContent"},
    {"Beam Decal ParticleEmitter Trail", "Texture", "TextureContent"},
    {"Decal", "MetalnessMap", "MetalnessMapContent"},
    {"Decal", "NormalMap", "NormalMapContent"},
    {"Decal", "RoughnessMap", "RoughnessMapContent"},
    {"BackpackItem FileMesh", "TextureId", "TextureContent"},
    {"Pants", "PantsTemplate", "PantsTemplateContent", true},
    {"Shirt", "ShirtTemplate", "ShirtTemplateContent", true},
    {"ShirtGraphic", "Graphic", "TextureContent"},
    {"ClickDetector UIDragDetector", "CursorIcon", "CursorIconContent"},
    {"DragDetector UIDragDetector", "ActivatedCursorIcon", "ActivatedCursorIconContent"},
    {"UserInputService", "MouseIcon", "MouseIconContent"},
    {"Mouse", "Icon", "IconContent"},
    {"Sky", "MoonTextureId", "MoonTextureContent"},
    {"Sky", "SunTextureId", "SunTextureContent"},
    {"Sky", "SkyboxBk", "SkyboxBackContent"},
    {"Sky", "SkyboxDn", "SkyboxDownContent"},
    {"Sky", "SkyboxFt", "SkyboxFrontContent"},
    {"Sky", "SkyboxLf", "SkyboxLeftContent"},
    {"Sky", "SkyboxRt", "SkyboxRightContent"},
    {"Sky", "SkyboxUp", "SkyboxUpContent"},
    {"MaterialVariant SurfaceAppearance TerrainDetail", "ColorMap", "ColorMapContent"},
    {"MaterialVariant SurfaceAppearance TerrainDetail", "MetalnessMap", "MetalnessMapContent"},
    {"MaterialVariant SurfaceAppearance TerrainDetail", "NormalMap", "NormalMapContent"},
    {"MaterialVariant SurfaceAppearance TerrainDetail", "RoughnessMap", "RoughnessMapContent"},
    {"FileMesh MeshPart", "MeshId", "MeshContent"},
    {"BaseWrap", "CageMeshId", "CageMeshContent"},
    {"WrapLayer", "ReferenceMeshId", "ReferenceMeshContent", false, false},
};

// by LeakD - leakd.fr
}

const char* contentTwin(const api::Class& cls, std::string_view property) {
    for (const ContentPair& pair : kContentPairs)
        if (property == pair.id || property == pair.content)
            for (const std::string& name : words(pair.classes))
                if (cls.isA(name))
                    return property == pair.id ? pair.content : pair.id;
    return nullptr;
}

namespace {

template <size_t I>
bool idWritten(lua_State* L, const InstanceRef& self, Variant& value) {
    const std::string& uri = std::get<std::string>(value);
    if (uri != text(*self, kContentPairs[I].id)) {
        if (kContentPairs[I].id == std::string_view("MeshId") && !uri.empty() && self->isA("SpecialMesh"))
            setProperty(L, self, "MeshType", enumValue("MeshType", "FileMesh"));
        storeProperty(L, self, kContentPairs[I].content, Content{uri.empty() ? 0 : 1, uri});
    }
    return true;
}

template <size_t I>
bool contentWritten(lua_State* L, const InstanceRef& self, Variant& value) {
    storeProperty(L, self, kContentPairs[I].id, std::get<Content>(value).uri);
    return true;
}

template <size_t... I>
void registerContentPairs(std::index_sequence<I...>) {
    static std::set<std::string> told;
    auto add = [](const ContentPair& pair, PropertyRule id, PropertyRule content) {
        const std::string first = pair.idFirst ? pair.id : pair.content, second = pair.idFirst ? pair.content : pair.id;
        const char* events = told.insert(pair.idTold ? first + " " + second : pair.content).first->c_str();
        for (const std::string& cls : words(pair.classes)) {
            registerPropertyRule(cls.c_str(), pair.id, id);
            registerPropertyRule(cls.c_str(), pair.content, content);
            registerPropertyEvents(cls.c_str(), pair.id, events);
            registerPropertyEvents(cls.c_str(), pair.content, events);
        }
    };
    (add(kContentPairs[I], idWritten<I>, contentWritten<I>), ...);
}

// leakd.fr
bool neverTaken(lua_State*, const InstanceRef&, Variant&) { return false; }

bool zoomOut(lua_State*, const InstanceRef& self, Variant& value) {
    double& given = std::get<double>(value);
    given = std::max(given, number(*self, "CameraMinZoomDistance"));
    return true;
}
bool zoomIn(lua_State*, const InstanceRef& self, Variant& value) {
    double& given = std::get<double>(value);
    given = std::min(given, number(*self, "CameraMaxZoomDistance"));
    return true;
}
bool taken(lua_State*, const InstanceRef&, Variant&) { return true; }

bool is(const Variant& value, std::initializer_list<std::string_view> items) {
    const EnumValue& item = std::get<EnumValue>(value);
    return item.item && std::find(items.begin(), items.end(), item.item->name) != items.end();
}

bool knownItem(lua_State*, const InstanceRef&, Variant& value) {
    return !is(value, {"CFrame", "Bezier", "Spring", "RotationRate", "PitchRate", "YawRate", "RollRate", "LinearAcceleration", "Gravity",
                          "PitchTilt", "RollTilt", "SpatialOrientation"});
}

bool cameraSubject(lua_State*, const InstanceRef&, Variant& value) {
    InstanceRef& subject = std::get<InstanceRef>(value);
    if (subject && !subject->isA("PVInstance") && !subject->isA("Humanoid"))
        subject = nullptr;
    return true;
}
bool sideChain(lua_State*, const InstanceRef&, Variant& value) {
    InstanceRef& source = std::get<InstanceRef>(value);
    if (source && !source->isA("Sound") && !source->isA("SoundGroup"))
        source = nullptr;
    return true;
}
bool hiddenFrom(lua_State* L, const InstanceRef&, Variant& value) {
    if (const InstanceRef& player = std::get<InstanceRef>(value); player && !player->isA("Player"))
        raiseError(L, "HideFromPlayer can only be of type Player");
    return true;
}

bool textSize(lua_State*, const InstanceRef&, Variant& value) {
    double& size = std::get<double>(value);
    size = std::isfinite(size) ? std::clamp(std::trunc(size), 1.0, 100.0) : 1.0;
    return true;
}

// by Prostone
bool aspectRatio(lua_State* L, const InstanceRef&, Variant& value) {
    if (std::get<double>(value) <= 0)
        raiseError(L, "UIAspectRatioConstraint.AspectRatio set to a non-positive value. Value must be a positive.");
    return true;
}

bool maxCells(lua_State* L, const InstanceRef&, Variant& value) {
    if (std::get<double>(value) < 0)
        raiseError(L, "UIGridLayout.FillDirectionMaxCells must be set to a non-negative number");
    return true;
}

bool cursorPosition(lua_State*, const InstanceRef& box, Variant& value) {
    double& at = std::get<double>(value);
    if (at == -1)
        return true;
    const std::string shown = text(*box, "Text");
    at = std::clamp(at, 1.0, double(shown.size() + 1));
    while (at > 1 && at <= double(shown.size()) && (shown[size_t(at) - 1] & 0xC0) == 0x80)
        --at;
    return true;
}

bool textOfBox(lua_State* L, const InstanceRef& box, Variant& value) {
    const double end = double(std::get<std::string>(value).size() + 1);
    for (const char* name : {"CursorPosition", "SelectionStart"})
        if (number(*box, name) > end && storeProperty(L, box, name, end))
            tellChanges(L, box, name);
    return true;
}

bool textTransparency(lua_State* L, const InstanceRef& label, Variant& value) {
    setProperty(L, label, "TextTransparency", value);
    setProperty(L, label, "BackgroundTransparency", value);
    return false;
}

void scaled(lua_State* L, const InstanceRef& self, const Variant& value) {
    if (std::get<bool>(value))
        setProperty(L, self, "TextWrapped", true);
}

bool lowerCase(lua_State*, const InstanceRef&, Variant& value) {
    for (char& c : std::get<std::string>(value))
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return true;
}

// made by Prostone - leakd.fr
bool someText(lua_State*, const InstanceRef&, Variant& value) { return !std::get<std::string>(value).empty(); }

bool colorInBytes(lua_State*, const InstanceRef&, Variant& value) {
    Color3& color = std::get<Color3>(value);
    for (float* c : {&color.r, &color.g, &color.b})
        *c = std::floor(std::clamp(*c, 0.0f, 1.0f) * 255.0f + 0.5f) / 255.0f;
    return true;
}

bool gravity(lua_State*, const InstanceRef&, Variant& value) {
    double& g = std::get<double>(value);
    g = std::isnan(g) ? 1000 : std::clamp(g, 0.0, 1000.0);
    return true;
}

bool constrained(lua_State*, const InstanceRef& self, Variant& value) {
    double& v = std::get<double>(value);
    v = std::min(std::max(v, number(*self, "MinValue")), number(*self, "MaxValue"));
    return true;
}

void getReleasedThreshold(lua_State* L, const InstanceRef& binding) {
    lua_pushnumber(L, std::min(number(*binding, "ReleasedThreshold"), number(*binding, "PressedThreshold")));
}

bool desiredAngle(lua_State*, const InstanceRef& motor, Variant& value) {
    return !dt::math::fuzzyEq(float(number(*motor, "DesiredAngle")), float(std::get<double>(value)), 0.0375f);
}

template <bool Steer>
bool seatInput(lua_State* L, const InstanceRef& seat, Variant& value) {
    const char* name = Steer ? "SteerFloat" : "ThrottleFloat";
    const bool sameWhole = std::round(number(*seat, name)) == std::round(std::get<double>(value));
    if (storeProperty(L, seat, name, value))
        tellChanges(L, seat, sameWhole ? name : Steer ? "SteerFloat Steer" : "ThrottleFloat Throttle");
    return false;
}

void binType(lua_State* L, const InstanceRef& bin, const Variant& value) {
    if (!is(value, {"Script"}))
        setProperty(L, bin, "TextureContent", Content{1, std::string("rbxasset://Textures/") + std::get<EnumValue>(value).item->name + ".png"});
}

bool alignType(lua_State* L, const InstanceRef& align, Variant& value) {
    if (is(value, {"Parallel", "Perpendicular"}) != is(getProperty(*align, "AlignType"), {"Parallel", "Perpendicular"}))
        tellChanges(L, align, "PrimaryAxis");
    return true;
}

// LeakD Env Logger
bool primaryAxisOnly(lua_State* L, const InstanceRef& align, Variant& value) {
    if (std::get<bool>(value) && !flag(*align, "PrimaryAxisOnly"))
        setProperty(L, align, "AlignType", enumValue("AlignType", "Parallel"));
    return true;
}

bool tiltAndRoll(lua_State* L, const InstanceRef& camera, Variant& value) {
    if (std::get<bool>(value) && !flag(*camera, "VRTiltAndRollEnabled") && !camera->properties.count("CFrame"))
        tellChanges(L, camera, "CFrame CoordinateFrame");
    return true;
}

bool forceRelativeTo(lua_State* L, const InstanceRef& align, Variant& value) {
    const bool second = is(value, {"Attachment1"}) || is(getProperty(*align, "ForceRelativeTo"), {"Attachment1"});
    if (storeProperty(L, align, "ForceRelativeTo", value))
        tellChanges(L, align, second ? "ForceRelativeTo ~Attachment1" : "ForceRelativeTo");
    return false;
}

bool screenInsets(lua_State* L, const InstanceRef& gui, Variant& value) {
    if (storeProperty(L, gui, "IgnoreGuiInset", !is(value, {"CoreUISafeInsets"})))
        tellChanges(L, gui, "IgnoreGuiInset");
    return true;
}

void ignoreGuiInset(lua_State* L, const InstanceRef& gui, const Variant& value) {
    if (storeProperty(L, gui, "ScreenInsets", enumValue("ScreenInsets", std::get<bool>(value) ? "DeviceSafeInsets" : "CoreUISafeInsets")))
        tellChanges(L, gui, "ScreenInsets");
}

bool cornerRadius(lua_State* L, const InstanceRef& corner, Variant& radius) {
    for (const char* name : {"BottomLeftRadius", "BottomRightRadius", "TopRightRadius", "TopLeftRadius"})
        setProperty(L, corner, name, radius);
    return false;
}

void getGuiState(lua_State* L, const InstanceRef& object) {
    dt::push(L, flag(*object, "Interactable") ? getProperty(*object, "GuiState") : enumValue("GuiState", "NonInteractable"));
}

struct Rule {
    const char* classes;
    const char* properties;
    PropertyRule rule;
};
const Rule kRules[] = {
    {"Camera", "OrthographicMode OrthographicSize ProjectionType ViewStretch", neverTaken},
    {"FormFactorPart", "FormFactor formFactor", neverTaken},
    {"ParticleEmitter", "FlipbookIncompatible", neverTaken},
    {"Pose", "MaskWeight", neverTaken},
    {"Humanoid", "LeftLeg RightLeg Torso", neverTaken},
    {"Camera", "CameraSubject", cameraSubject},
    {"CompressorSoundEffect", "SideChain", sideChain},
    {"BillboardGui", "PlayerToHideFrom", hiddenFrom},
    {"InputBinding", "Backward Down Forward KeyCode Left Right Up", knownItem},
    {"InputAction", "Type", knownItem},
    {"UIPageLayout", "EasingStyle", knownItem},
    {"TextBox TextButton TextLabel", "TextSize", textSize},
    {"GetTextBoundsParams", "Size", textSize},
    {"TextBox", "CursorPosition SelectionStart", cursorPosition},
    {"TextBox", "Text", textOfBox},
    {"TextBox TextButton TextLabel", "Transparency", textTransparency},
    {"UIAspectRatioConstraint", "AspectRatio", aspectRatio},
    {"UIGridLayout", "FillDirectionMaxCells", maxCells},
    {"UICorner", "CornerRadius", cornerRadius},
    {"ScreenGui", "ScreenInsets", screenInsets},
    {"LocalizationTable", "SourceLocaleId", lowerCase},
    {"BasePart", "CollisionGroup", someText},
    {"Folder", "IconTint", colorInBytes},
    {"Workspace", "Gravity", gravity},
    {"DoubleConstrainedValue IntConstrainedValue", "Value", constrained},
    {"Motor", "DesiredAngle", desiredAngle},
    {"Motor6D", "DesiredAngle", taken},
    {"VehicleSeat", "SteerFloat", seatInput<true>},
    {"VehicleSeat", "ThrottleFloat", seatInput<false>},
    {"AlignOrientation", "AlignType", alignType},
    {"AlignPosition", "ForceRelativeTo", forceRelativeTo},
    {"AlignOrientation", "PrimaryAxisOnly", primaryAxisOnly},
    {"Camera", "VRTiltAndRollEnabled", tiltAndRoll},
    {"Player StarterPlayer", "CameraMaxZoomDistance", zoomOut},
    {"Player StarterPlayer", "CameraMinZoomDistance", zoomIn},
};

// by LeakD
template <class Row, class Register>
void eachProperty(const Row& row, Register add) {
    for (const std::string& cls : words(row.classes))
        for (const std::string& property : words(row.properties))
            add(cls.c_str(), property.c_str());
}

}

std::optional<Variant> viewValue(const Instance& inst, std::string_view name) {
    const View* view = viewOf(inst, name);
    if (!view)
        return std::nullopt;
    return view->read(getProperty(inst, view->shown));
}

void openPropertyRules() {
    for (const Range& row : kRanges)
        eachProperty(row, [&](const char* cls, const char* property) { registerPropertyRange(cls, property, row.range); });
    registerContentPairs(std::make_index_sequence<std::size(kContentPairs)>{});
    for (const Events& row : kEvents)
        eachProperty(row, [&](const char* cls, const char* property) { registerPropertyEvents(cls, property, row.told, row.when); });
    for (const Rule& row : kRules)
        eachProperty(row, [&](const char* cls, const char* property) { registerPropertyRule(cls, property, row.rule); });
    registerViews(std::make_index_sequence<std::size(kViews)>{});
    registerPropertyHook("ScreenGui", "IgnoreGuiInset", ignoreGuiInset);
    registerPropertyHook("HopperBin", "BinType", binType);
    for (const char* cls : {"TextBox", "TextButton", "TextLabel"})
        registerPropertyHook(cls, "TextScaled", scaled);
    registerProperty(
        "UICorner", "CornerRadius", [](lua_State* L, const InstanceRef& s) { dt::push(L, getProperty(*s, "TopLeftRadius")); }, nullptr);
    registerProperty("GuiObject", "GuiState", getGuiState, nullptr);
    registerProperty("InputBinding", "ReleasedThreshold", getReleasedThreshold, nullptr);
    openAxes();
}

}
