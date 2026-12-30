// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/common.h"

#include <algorithm>
#include <cstdio>
#include <random>

namespace rbx::services {
const char kPlayerScripts[] = R"(LocalScript LocalScript
ModuleScript PlayerModule
	ModuleScript CameraModule
		ModuleScript ClassicCamera
		ModuleScript CameraUtils
		ModuleScript VRBaseCamera
		ModuleScript BaseOcclusion
		ModuleScript VehicleCamera
			ModuleScript VehicleCameraCore
			ModuleScript VehicleCameraConfig
		ModuleScript CameraUI
		ModuleScript ZoomController
			ModuleScript Popper
		ModuleScript TransparencyController
		ModuleScript VRCamera
		ModuleScript Invisicam
		ModuleScript Poppercam
		ModuleScript CameraInput
		ModuleScript CameraToggleStateController
		ModuleScript VRCameraTeleportDetector
		ModuleScript VRVehicleCamera
		ModuleScript BaseCamera
		ModuleScript LegacyCamera
		ModuleScript OrbitalCamera
		ModuleScript MouseLockController
			StringValue BoundKeys
	ModuleScript ControlModule
		ModuleScript Keyboard
		ModuleScript TouchJump
		ModuleScript ClickToMoveDisplay
		ModuleScript DynamicThumbstick
		ModuleScript Gamepad
		ModuleScript BaseCharacterController
		ModuleScript TouchThumbstick
		ModuleScript VehicleController
		ModuleScript PathDisplay
		ModuleScript ClickToMoveController
		ModuleScript VRNavigation
		ModuleScript AvatarAbilitiesInterface
	Folder CommonUtils
		ModuleScript ConnectionUtil
		ModuleScript CharacterUtil
		ModuleScript FlagUtil
		ModuleScript CameraWrapper
LocalScript RbxCharacterSounds
	ModuleScript AtomicBinding
LocalScript PlayerScriptsLoader
)";
const char kTextChat[] = R"(ChatWindowConfiguration ChatWindowConfiguration
ChatInputBarConfiguration ChatInputBarConfiguration
BubbleChatConfiguration BubbleChatConfiguration
	UIGradient UIGradient
	ImageLabel ImageLabel
	UICorner UICorner
	UIPadding UIPadding
ChannelTabsConfiguration ChannelTabsConfiguration
Folder TextChannels
	TextChannel RBXSystem
		TextSource {player}
	TextChannel RBXGeneral
		TextSource {player}
Folder TextChatCommands
	TextChatCommand RBXConsoleCommand
	TextChatCommand RBXHelpCommand
	TextChatCommand RBXMuteCommand
	TextChatCommand RBXUnmuteCommand
	TextChatCommand RBXVersionCommand
	TextChatCommand RBXEmoteCommand
	TextChatCommand RBXTeamCommand
	TextChatCommand RBXWhisperCommand
	TextChatCommand RBXClearCommand
)";
const char kLighting[] = R"(Sky Sky
SunRaysEffect SunRays
Atmosphere Atmosphere
BloomEffect Bloom
DepthOfFieldEffect DepthOfField
)";
const char kStats[] = R"(StatsItem PerformanceStats
	StatsItem Memory
		StatsItem CoreMemory
		StatsItem PlaceMemory
		StatsItem UntrackedMemory
		StatsItem PlaceScriptMemory
		StatsItem CoreScriptMemory
	StatsItem MaxMemory
	StatsItem CPU
	StatsItem MaxCPU
	StatsItem GPU
	StatsItem MaxGPU
	StatsItem Ping
	StatsItem MaxPing
	StatsItem NetworkReceived
	StatsItem MaxNetworkReceived
	StatsItem NetworkSent
	StatsItem MaxNetworkSent
StatsItem RenderBreakdown
	StatsItem Undefined
	StatsItem Opaque
	StatsItem Transparent
	StatsItem Terrain
	StatsItem Grass
	StatsItem UI
	StatsItem Decal
	StatsItem Cloud
	StatsItem GenericPostProcess
	StatsItem SSAO
	StatsItem DOF
	StatsItem Particles
	StatsItem Sky
StatsItem Workspace
	StatsItem FPS
	StatsItem Heartbeat
	StatsItem Environment Speed %
	StatsItem World
		StatsItem Primitives
		StatsItem Joints
		StatsItem Contacts
		StatsItem Non-Anchored Assemblies
		StatsItem Sleeping Assemblies
		StatsItem Sleep Checking Assemblies
		StatsItem Awake Assemblies
	StatsItem Contacts
		StatsItem CtctStageCtcts
		StatsItem SteppingCtcts
	StatsItem Kernel
		StatsItem Constraints
	StatsItem File Operations
		StatsItem Total Load Time
		StatsItem SyncHttpGet Time
		StatsItem XML Load Time
		StatsItem Join All Time
StatsItem Sound
	StatsItem CPU
		StatsItem Dsp
		StatsItem Stream
		StatsItem Geometry
		StatsItem Update
	StatsItem ChannelsPlaying
	StatsItem Current
	StatsItem Max
	StatsItem # Sounds
	StatsItem # Unused
StatsItem Luau
	StatsItem disabled
	StatsItem threads
	StatsItem AverageGcTime
StatsItem ChangeHistory
	StatsItem Data Size
	StatsItem Constrained Data Size
	StatsItem Stack Size
StatsItem FrameRateManager
	StatsItem DeviceFeatureLevel
	StatsItem DeviceShadingLanguage
	StatsItem AverageQualityLevel
	StatsItem AutoQuality
	StatsItem NumberOfSettles
	StatsItem AverageSwitches
	StatsItem FramebufferWidth
	StatsItem FramebufferHeight
	StatsItem Batches
	StatsItem Indices
	StatsItem MaterialChanges
	StatsItem VideoMemoryInMB
	StatsItem AverageFPS
	StatsItem FrameTimeVariance
	StatsItem FrameSpikeCount
	StatsItem RenderAverage
	StatsItem PrepareAverage
	StatsItem PerformAverage
	StatsItem AveragePresent
	StatsItem AverageGPU
	StatsItem RenderThreadAverage
	StatsItem TotalFrameWallAverage
	StatsItem PerformVariance
	StatsItem PresentVariance
	StatsItem GpuVariance
	StatsItem MsFrame0
	StatsItem MsFrame1
	StatsItem MsFrame2
	StatsItem MsFrame3
	StatsItem MsFrame4
	StatsItem MsFrame5
	StatsItem MsFrame6
	StatsItem MsFrame7
	StatsItem MsFrame8
	StatsItem MsFrame9
	StatsItem MsFrame10
	StatsItem MsFrame11
StatsItem Network
	StatsItem Packets Thread
		StatsItem Rate
		StatsItem Activity
		StatsItem Physics Senders
		StatsItem Send Buffer Health
	StatsItem ServerStatsItem
		StatsItem Network Ping
		RunningAverageItemInt Data Ping
		StatsItem StreamingEnabled
		StatsItem Compression
		StatsItem Stats
		StatsItem Send kBps
		StatsItem Send Buffer Health
		StatsItem BandwidthExceeded
		StatsItem CongestionControlExceeded
		StatsItem Receive kBps
		StatsItem Packet Queue
		StatsItem Sent Data Packets
		StatsItem OutPhysicsDetails
		StatsItem InPhysicsDetails
		StatsItem DataPingDetails
		StatsItem Send Data Types
		StatsItem Received Data Types
		StatsItem Sent Physics Packets
		StatsItem SentTouchPackets
		StatsItem Received Packets
		StatsItem Received Data Packets
		StatsItem Received ISR Packets
		StatsItem Received LR Packets
		StatsItem Received Physics Packets
		StatsItem Sent ISR Packets
		StatsItem In ISR Physics Details
		StatsItem Out ISR Physics Details
		StatsItem Sent Cluster Packets
		StatsItem Received Cluster Packets
		StatsItem Received Touch Packets
		StatsItem ElapsedTime
		StatsItem MaxPacketLoss
		StatsItem TotalInDataBW
		StatsItem TotalOutDataBW
		StatsItem TotalRakIn
		StatsItem TotalRakOut
		StatsItem OutBufferHealth
		StatsItem PropSync
		StatsItem Received Stream Data
		StatsItem Lr Data
)";
const char kRobloxReplicatedStorage[] = R"(RemoteEvent IntegrityCheckProcessorKey2_LocalizationTableAnalyticsSender_LocalizationService
RemoteEvent IntegrityCheckProcessorKey2_TextSafetyAnalyticsSender_LocalizationService
RemoteEvent IntegrityCheckProcessorKey2_DynamicTranslationSender_LocalizationService
RemoteEvent IntegrityCheckProcessorKey2_AutomaticAssetCaptureSender_LocalizationService
RemoteFunction GetServerVersion
RemoteFunction GetServerChannel
Folder ExperienceChat
	RemoteFunction WhisperChat
RemoteFunction GetServerType
RemoteEvent CanChatWith
RemoteEvent SetPlayerBlockList
RemoteEvent UpdatePlayerBlockList
RemoteEvent NewPlayerGroupDetails
RemoteEvent NewPlayerCanManageDetails
RemoteEvent SendPlayerBlockList
RemoteEvent UpdateLocalPlayerBlockList
RemoteEvent SendPlayerProfileSettings
RemoteEvent RequestPlayerProfileSettings
RemoteEvent UpdatePlayerProfileSettings
RemoteEvent ShowPlayerJoinedFriendsToast
RemoteEvent ShowFriendJoinedPlayerToast
RemoteEvent CreateOrJoinParty
RemoteEvent ModerateChatSettingUpdated
RemoteEvent ExpChatFeatureValueChanged
StringValue LeaderstatsOrder
StringValue DeathType
RemoteEvent ServerSideBulkPurchaseEvent
RemoteEvent SetDialogInUse
RemoteEvent BuildExperiencePlaytestTeleport
RemoteEvent TeleportToPurchasedVIPServer
RemoteEvent RequestDeviceCameraOrientationCapability
RemoteEvent ReferredPlayerJoin
RemoteEvent PlatformLeaderboardPush
RemoteEvent PlatformLeaderboardTabOpened
RemoteEvent PlatformLeaderboardTabClosed
)";
const char kCoreGui[] = R"(ScreenGui RobloxGui
	Frame ControlFrame
	Folder Modules
	CoreScript CoreScripts/CoreScriptErrorReporter
	CoreScript CoreScripts/AppChatMain
	Folder SoundManager_Sounds
	Folder SoundManager_SoundGroups
	Folder Sounds
	CoreScript CoreScripts/NotificationScript2
	BindableEvent SendNotificationInfo
	Frame NotificationFrame
	Frame PopupFrame
	Frame ErrorPrompt
	Frame Backpack
	CoreScript CoreScripts/MainBotChatScript2
	CoreScript CoreScripts/ProximityPrompt
	CoreScript CoreScripts/ScreenTimeInGame
	Frame ErrorPrompt
	CoreScript CoreScripts/PerformanceStatsManagerScript
	CoreScript CoreScripts/PlayerRagdoll
	CoreScript CoreScripts/PlayerBillboards
	ScreenGui ScreenGui
	CoreScript CoreScripts/BlockPlayerPrompt
	Frame PromptDialog
	CoreScript CoreScripts/FriendPlayerPrompt
	CoreScript CoreScripts/AvatarContextMenu
	Frame AvatarContextMenu
	CoreScript CoreScripts/VehicleHud
	Frame VehicleHudFrame
	CoreScript CoreScripts/InviteToGamePrompt
	CoreScript CoreScripts/InspectAndBuy
	CoreScript CoreScripts/NetworkPause
	CoreScript CoreScripts/GameplayPopOverlay
	Folder CapturesCoreUI
	Sound ShutterSound
	Sound ShutterSound
	CoreScript CoreScripts/ScreenshotHud
	Frame ScreenshotHudFrame
	CoreScript CoreScripts/MicrophoneDevicePermissionsLoggingInitializer
	CoreScript CoreScripts/VoiceDefaultChannel
	CoreScript CoreScripts/ExperienceChatMain
	CoreScript CoreScripts/PortalTeleportGUI
	CoreScript CoreScripts/SocialContextToast
	CoreScript CoreScripts/SpawnEffectTooltip
	CoreScript CoreScripts/BulkPurchaseApp
	CoreScript CoreScripts/InExperienceTransferApp
	CoreScript CoreScripts/ExperienceAudioFocusBinder
	CoreScript CoreScripts/CancelSubscriptionApp
	CoreScript CoreScripts/CommercePurchaseApp
	CoreScript CoreScripts/SystemScrim
	CoreScript CoreScripts/CoreGuiEnableAnalytics
	CoreScript CoreScripts/OpenShareSheetWithLink
	CoreScript CoreScripts/UniversalShareSheetScreenGui
	CoreScript CoreScripts/InExperienceDetailsPrompt
	Frame SettingsClippingShield
	Folder EventsInExperienceRoot
	StyleLink StyleSheet
	Frame CursorContainer
	Folder OnRootedListener
	Frame FoundationCursorContainer
	Folder SelfieConsentRoot
	Folder SelfieQRRoot
	ImageButton DropDownFullscreenFrame
	ImageButton DropDownFullscreenFrame
	Folder EmotesMenu
	ImageButton DropDownFullscreenFrame
LocalizationTable CoreScriptLocalization
Folder FoundationStyleSheets{guid}
	StyleSheet Default-Dark-Desktop-1
	StyleSheet Default-Dark-Console-1
LocalizationTable FoundationLocalization{guid}
ScreenGui FoundationOverlay
	StyleLink FoundationStyleLink
	Frame SafeAreaFrame
ScreenGui FoundationOverlay
	StyleLink FoundationStyleLink
	Frame SafeAreaFrame
ScreenGui RobloxPromptGui
	Frame promptOverlay
ScreenGui ScreenshotsCarousel
	StyleLink StyleSheet
	Frame FoundationCursorContainer
ScreenGui CaptureManager
	StyleLink StyleSheet
	Frame FoundationCursorContainer
ScreenGui CaptureOverlay
	StyleLink StyleSheet
	Frame CaptureOverlay
	Frame FoundationCursorContainer
ScreenGui MomentsCreationFlow
Folder InExperienceCloudPlay
	StyleLink StyleSheet
	ScreenGui TransientUIOverlay
	Frame FoundationCursorContainer
ScreenGui InExperienceOverlay
	StyleLink StyleSheet
	Frame Popups
	Frame FoundationCursorContainer
ScreenGui CursorContainer
	ImageLabel ImageLabel
ScreenGui RobloxNetworkPauseNotification
Folder GameplayPopOverlay
	ScreenGui GameplayPopLatencyOverlay
ScreenGui _FullscreenTestGui
ScreenGui _DeviceTestGui
ScreenGui PlayerList
	StyleLink StyleSheet
	Frame FoundationCursorContainer
Folder ToastNotification
	StyleLink StyleSheet
	ScreenGui ToastNotificationWrapper
	Frame FoundationCursorContainer
ScreenGui TeleportEffectGui
	Frame TopFrame
	Frame TopFrame
	Frame SpinnerContainer
	TextLabel TextLabel
Folder AdGuiInteractivityControls
ScreenGui ImmersiveBrandedAds
	StyleLink StyleSheet
	Frame FoundationCursorContainer
ScreenGui RewardedVideoAdPlayer
Folder GameInvite
	StyleLink StyleSheet
	Frame FoundationCursorContainer
Folder BulkPurchaseApp
	StyleLink StyleSheet
	Frame CursorContainer
	Folder OnRootedListener
	ScreenGui BulkPurchaseApp
	Frame InvisibleContainer
	Frame FoundationCursorContainer
Folder InExperienceTransferApp
	StyleLink StyleSheet
	Frame CursorContainer
	Folder OnRootedListener
	Frame InvisibleContainer
	Frame FoundationCursorContainer
Folder CancelSubscriptionApp
	StyleLink StyleSheet
	Frame CursorContainer
	Folder OnRootedListener
	Frame InvisibleContainer
	Frame FoundationCursorContainer
Folder CommercePurchaseApp
	StyleLink StyleSheet
	Frame CursorContainer
	Folder OnRootedListener
	Frame InvisibleContainer
	Frame FoundationCursorContainer
ScreenGui SystemScrim
Folder UniversalShareSheetScreenGuiRoot
	ScreenGui UniversalShareSheetScreenGui
Folder InExperienceDetailsPromptApp
	ScreenGui InExperienceDetailsPromptOverlay
ScreenGui InExperienceInterventionApp
	StyleLink StyleSheet
	Frame StyleProvider
	Frame FoundationCursorContainer
	Frame LayerCollectorChildRef
ScreenGui PurchasePromptApp
	StyleLink StyleSheet
	Folder Children
	Frame FoundationCursorContainer
Folder PublishAssetPrompt
	StyleLink StyleSheet
	Frame FoundationCursorContainer
Folder AvatarEditorPromptsApp
	StyleLink StyleSheet
	Frame FoundationCursorContainer
StyleLink StyleSheet
Frame CursorContainer
Folder OnRootedListener
Frame FoundationCursorContainer
Folder SocialContextToast
	StyleLink StyleSheet
	ScreenGui SocialContextToastGUI
	Frame FoundationCursorContainer
Folder AppChat
	Folder InExperienceAppChatProviders
ScreenGui ExperienceChat
	StyleLink StyleSheet
	Frame FoundationCursorContainer
	ScreenGui bubbleChat
	Frame CursorContainer
	Folder OnRootedListener
	Frame appLayout
	Frame InvisibleContainer
ScreenGui InGameFullscreenTitleBarScreen
	Frame TriggerArea
	Frame Bar
ScreenGui ShortcutBar
	Frame ShortcutBarWrapper
Folder TopBarApp
	StyleLink StyleSheet
	ScreenGui TopBarScrim
	ScreenGui TopBarApp
	Frame FoundationCursorContainer
)";
static const char kGuiService[] = R"(ScreenshotHud ScreenshotHud
)";
static const char kInsertService[] = R"(StringValue InsertionHash
)";
static const char kAvatarSettings[] = R"(AvatarRules DefaultAvatarRules
	AvatarBodyRules AvatarBodyRules
	AvatarCollisionRules AvatarCollisionRules
	AvatarAbilityRules AvatarAbilityRules
	AvatarAnimationRules AvatarAnimationRules
	AvatarAccessoryRules AvatarAccessoryRules
	AvatarClothingRules AvatarClothingRules
)";
static const char kScriptContext[] = R"(CoreScript StarterScript
CoreScript CoreScripts/DefaultListenerLocation
CoreScript CoreScripts/ChatEmoteUsage
CoreScript CoreScripts/ToastNotificationGUI
CoreScript CoreScripts/FacialAnimationStreaming
CoreScript CoreScripts/AvatarMood
CoreScript CoreScripts/CharacterNameHandler
CoreScript CoreScripts/CoreScriptsGlobalEffects
CoreScript CoreScripts/GameInviteModalGUI
CoreScript CoreScripts/ExperienceNotifications
)";
static const char kMemStorageService[] = R"(MemStorageConnection MemStorageConnection
MemStorageConnection MemStorageConnection
MemStorageConnection MemStorageConnection
MemStorageConnection MemStorageConnection
MemStorageConnection MemStorageConnection
)";
static const char kControllerService[] = R"(HumanoidController Instance
)";
static const char kNetworkClient[] = R"(ClientReplicator ClientReplicator
)";
static const char kFaceAnimatorService[] = R"(TrackerLodController Instance
)";
static const char kCorePackages[] = R"(Folder Packages
Folder Workspace
)";
const ServiceContent kServiceContents[] = {{"GuiService", kGuiService}, {"InsertService", kInsertService}, {"AvatarSettings", kAvatarSettings}, {"ScriptContext", kScriptContext}, {"MemStorageService", kMemStorageService}, {"ControllerService", kControllerService}, {"NetworkClient", kNetworkClient}, {"FaceAnimatorService", kFaceAnimatorService}, {"CorePackages", kCorePackages}, {nullptr, nullptr}};
const char kCharacter[] = R"(Humanoid Humanoid
	Status Status
	Animator Animator
	NumberValue BodyTypeScale
	NumberValue BodyProportionScale
	NumberValue BodyWidthScale
	NumberValue BodyHeightScale
	NumberValue BodyDepthScale
	NumberValue HeadScale
	HumanoidDescription HumanoidDescription
		BodyPartDescription BodyPartDescription
		BodyPartDescription BodyPartDescription
		BodyPartDescription BodyPartDescription
		BodyPartDescription BodyPartDescription
		BodyPartDescription BodyPartDescription
		BodyPartDescription BodyPartDescription
		AccessoryDescription AccessoryDescription
		AccessoryDescription AccessoryDescription
Script Health
LocalScript Animate
	BindableFunction PlayEmote
	NumberValue ScaleDampeningPercent
	StringValue cheer
		Animation CheerAnim
	StringValue climb
		Animation ClimbAnim
	StringValue dance
		Animation Animation1
			NumberValue Weight
		Animation Animation2
			NumberValue Weight
		Animation Animation3
			NumberValue Weight
	StringValue dance2
		Animation Animation1
			NumberValue Weight
		Animation Animation2
			NumberValue Weight
		Animation Animation3
			NumberValue Weight
	StringValue dance3
		Animation Animation1
			NumberValue Weight
		Animation Animation2
			NumberValue Weight
		Animation Animation3
			NumberValue Weight
	StringValue fall
		Animation FallAnim
	StringValue idle
		Animation Animation1
			NumberValue Weight
		Animation Animation2
			NumberValue Weight
	StringValue jump
		Animation JumpAnim
	StringValue laugh
		Animation LaughAnim
	StringValue point
		Animation PointAnim
	StringValue run
		Animation RunAnim
	StringValue sit
		Animation SitAnim
	StringValue swim
		Animation Swim
	StringValue swimidle
		Animation SwimIdle
	StringValue toollunge
		Animation ToolLungeAnim
	StringValue toolnone
		Animation ToolNoneAnim
	StringValue toolslash
		Animation ToolSlashAnim
	StringValue walk
		Animation WalkAnim
	StringValue wave
		Animation WaveAnim
	StringValue mood
		Animation Animation1
BodyColors Body Colors
Pants Pants
ShirtGraphic Shirt Graphic
Accessory VarietyShades02
	MeshPart Handle
		Vector3Value OriginalSize
		RigidConstraint AccessoryRigidConstraint
		Attachment FaceFrontAttachment
			Vector3Value OriginalPosition
Accessory Hat1
	MeshPart Handle
		Vector3Value OriginalSize
		Attachment HairAttachment
			Vector3Value OriginalPosition
		RigidConstraint AccessoryRigidConstraint
MeshPart UpperTorso
	WrapTarget UpperTorso
	NoCollisionConstraint LeftLowerArmNoCollision
	AnimationConstraint Waist
	NoCollisionConstraint RightLowerArmNoCollision
	Vector3Value OriginalSize
	NoCollisionConstraint RightLowerLegNoCollision
	Attachment LeftCollarAttachment
		Vector3Value OriginalPosition
	Attachment LeftShoulderRigAttachment
		Vector3Value OriginalPosition
		Attachment JointRotation
			Vector3Value OriginalPosition
	Attachment BodyBackAttachment
		Vector3Value OriginalPosition
	BallSocketConstraint WaistBallSocket
	Attachment RightCollarAttachment
		Vector3Value OriginalPosition
	NoCollisionConstraint LeftLowerLegNoCollision
	Attachment RightShoulderRigAttachment
		Attachment JointRotation
			Vector3Value OriginalPosition
		Vector3Value OriginalPosition
	Attachment WaistRigAttachment
		Vector3Value OriginalPosition
	NoCollisionConstraint LeftUpperLegNoCollision
	Attachment NeckAttachment
		Vector3Value OriginalPosition
	Attachment BodyFrontAttachment
		Vector3Value OriginalPosition
	Attachment NeckRigAttachment
		Vector3Value OriginalPosition
	StringValue AvatarPartScaleType
	NoCollisionConstraint RightUpperLegNoCollision
	NoCollisionConstraint HumanoidRootPartNoCollision
Part HumanoidRootPart
	Attachment RootRigAttachment
		Vector3Value OriginalPosition
	Attachment RootAttachment
		Vector3Value OriginalPosition
	Vector3Value OriginalSize
	Sound Climbing
	Sound Died
	Sound GettingUp
	Sound Swimming
	Sound Jumping
	Sound Landing
	Sound Splash
	Sound FreeFalling
	Sound Running
MeshPart RightFoot
	BallSocketConstraint RightAnkleBallSocket
	AnimationConstraint RightAnkle
	StringValue AvatarPartScaleType
	Attachment RightAnkleRigAttachment
		Vector3Value OriginalPosition
	Attachment RightFootAttachment
		Vector3Value OriginalPosition
	WrapTarget RightFoot
	Vector3Value OriginalSize
MeshPart RightLowerArm
	Attachment RightElbowRigAttachment
		Vector3Value OriginalPosition
	Vector3Value OriginalSize
	BallSocketConstraint RightElbowBallSocket
	Attachment RightWristRigAttachment
		Vector3Value OriginalPosition
	AnimationConstraint RightElbow
	WrapTarget RightLowerArm
	StringValue AvatarPartScaleType
MeshPart Head
	AnimationConstraint Neck
	Vector3Value OriginalSize
	NoCollisionConstraint LeftUpperArmNoCollision
	Attachment NeckRigAttachment
		Vector3Value OriginalPosition
	Attachment HatAttachment
		Vector3Value OriginalPosition
	NoCollisionConstraint RightUpperArmNoCollision
	WrapTarget HeadWrapTarget
	NoCollisionConstraint HumanoidRootPartNoCollision
	Attachment FaceCenterAttachment
		Vector3Value OriginalPosition
	StringValue AvatarPartScaleType
	FaceControls FaceControls
	Attachment HairAttachment
		Vector3Value OriginalPosition
	Attachment FaceFrontAttachment
		Vector3Value OriginalPosition
	BallSocketConstraint NeckBallSocket
MeshPart RightHand
	Attachment RightWristRigAttachment
		Vector3Value OriginalPosition
	AnimationConstraint RightWrist
	Vector3Value OriginalSize
	WrapTarget RightHand
	Attachment RightGripAttachment
		Vector3Value OriginalPosition
	StringValue AvatarPartScaleType
	BallSocketConstraint RightWristBallSocket
MeshPart LeftHand
	Attachment LeftWristRigAttachment
		Vector3Value OriginalPosition
	Attachment LeftGripAttachment
		Vector3Value OriginalPosition
	WrapTarget LeftHand
	Vector3Value OriginalSize
	BallSocketConstraint LeftWristBallSocket
	AnimationConstraint LeftWrist
	StringValue AvatarPartScaleType
MeshPart RightLowerLeg
	Attachment RightKneeRigAttachment
		Vector3Value OriginalPosition
	BallSocketConstraint RightKneeBallSocket
	AnimationConstraint RightKnee
	StringValue AvatarPartScaleType
	Attachment RightAnkleRigAttachment
		Vector3Value OriginalPosition
	WrapTarget RightLowerLeg
	Vector3Value OriginalSize
MeshPart LeftLowerArm
	Vector3Value OriginalSize
	Attachment LeftElbowRigAttachment
		Vector3Value OriginalPosition
	WrapTarget LeftLowerArm
	Attachment LeftWristRigAttachment
		Vector3Value OriginalPosition
	BallSocketConstraint LeftElbowBallSocket
	AnimationConstraint LeftElbow
	StringValue AvatarPartScaleType
MeshPart LeftLowerLeg
	Vector3Value OriginalSize
	Attachment LeftAnkleRigAttachment
		Vector3Value OriginalPosition
	Attachment LeftKneeRigAttachment
		Vector3Value OriginalPosition
	WrapTarget LeftLowerLeg
	BallSocketConstraint LeftKneeBallSocket
	AnimationConstraint LeftKnee
	StringValue AvatarPartScaleType
MeshPart RightUpperArm
	Attachment RightShoulderRigAttachment
		Vector3Value OriginalPosition
		Attachment JointRotation
			Vector3Value OriginalPosition
	WrapTarget RightUpperArm
	NoCollisionConstraint RightHandNoCollision
	Attachment RightShoulderAttachment
		Vector3Value OriginalPosition
	BallSocketConstraint RightShoulderBallSocket
	Vector3Value OriginalSize
	AnimationConstraint RightShoulder
	StringValue AvatarPartScaleType
	Attachment RightElbowRigAttachment
		Vector3Value OriginalPosition
MeshPart LeftUpperArm
	Vector3Value OriginalSize
	Attachment LeftShoulderAttachment
		Vector3Value OriginalPosition
	WrapTarget LeftUpperArm
	BallSocketConstraint LeftShoulderBallSocket
	NoCollisionConstraint LeftHandNoCollision
	StringValue AvatarPartScaleType
	Attachment LeftElbowRigAttachment
		Vector3Value OriginalPosition
	AnimationConstraint LeftShoulder
	Attachment LeftShoulderRigAttachment
		Vector3Value OriginalPosition
		Attachment JointRotation
			Vector3Value OriginalPosition
MeshPart LeftFoot
	Attachment LeftAnkleRigAttachment
		Vector3Value OriginalPosition
	Attachment LeftFootAttachment
		Vector3Value OriginalPosition
	WrapTarget LeftFoot
	Vector3Value OriginalSize
	BallSocketConstraint LeftAnkleBallSocket
	AnimationConstraint LeftAnkle
	StringValue AvatarPartScaleType
MeshPart RightUpperLeg
	BallSocketConstraint RightHipBallSocket
	StringValue AvatarPartScaleType
	AnimationConstraint RightHip
	Attachment RightKneeRigAttachment
		Vector3Value OriginalPosition
	Attachment RightHipRigAttachment
		Vector3Value OriginalPosition
	NoCollisionConstraint RightFootNoCollision
	WrapTarget RightUpperLeg
	Vector3Value OriginalSize
MeshPart LowerTorso
	NoCollisionConstraint RightLowerLegNoCollision
	NoCollisionConstraint RightUpperArmNoCollision
	Attachment WaistBackAttachment
		Vector3Value OriginalPosition
	Vector3Value OriginalSize
	AnimationConstraint Root
	Attachment WaistFrontAttachment
		Vector3Value OriginalPosition
	NoCollisionConstraint LeftLowerLegNoCollision
	WrapTarget LowerTorso
	StringValue AvatarPartScaleType
	Attachment RightHipRigAttachment
		Vector3Value OriginalPosition
	Attachment WaistCenterAttachment
		Vector3Value OriginalPosition
	NoCollisionConstraint LeftUpperArmNoCollision
	Attachment RootRigAttachment
		Vector3Value OriginalPosition
	Attachment WaistRigAttachment
		Vector3Value OriginalPosition
	Attachment LeftHipRigAttachment
		Vector3Value OriginalPosition
MeshPart LeftUpperLeg
	Vector3Value OriginalSize
	Attachment LeftHipRigAttachment
		Vector3Value OriginalPosition
	WrapTarget LeftUpperLeg
	Attachment LeftKneeRigAttachment
		Vector3Value OriginalPosition
	NoCollisionConstraint LeftFootNoCollision
	BallSocketConstraint LeftHipBallSocket
	StringValue AvatarPartScaleType
	NoCollisionConstraint RightUpperLegNoCollision
	AnimationConstraint LeftHip
)";

// made by Prostone - leakd.fr
namespace {

std::string upperGuid(std::mt19937_64& random) {
    uint64_t a = random(), b = random();
    a = (a & ~0xF000ull) | 0x4000ull;
    b = (b & ~(0xC000ull << 48)) | (0x8000ull << 48);
    char guid[40];
    std::snprintf(guid, sizeof guid, "%08X-%04X-%04X-%04X-%012llX", unsigned(a >> 32), unsigned(a >> 16) & 0xFFFF,
        unsigned(a) & 0xFFFF, unsigned(b >> 48), (unsigned long long)(b & 0xFFFFFFFFFFFFull));
    return guid;
}

void replace(std::string& name, std::string_view what, const std::string& by) {
    if (size_t at = name.find(what); at != std::string::npos)
        name.replace(at, what.size(), by);
}

}

void buildTree(Env& env, const InstanceRef& parent, std::string_view tree) {
    uint64_t seed = env.config.randomSeed;
    std::mt19937_64 random(
        seed ? seed ^ 0x436f726547756921ull : (uint64_t(std::random_device{}()) << 32 | std::random_device{}()));
    std::vector<InstanceRef> path{parent};
    while (!tree.empty()) {
        std::string_view line = tree.substr(0, tree.find('\n'));
        tree.remove_prefix(std::min(tree.size(), line.size() + 1));
        size_t depth = line.find_first_not_of('\t');
        if (depth == std::string_view::npos || depth >= path.size())
            continue;
        line.remove_prefix(depth);
        std::string_view className = line.substr(0, line.find(' '));
        std::string name(line.substr(std::min(line.size(), className.size() + 1)));
        replace(name, "{player}", env.config.player.name);
        if (name.find("{guid}") != std::string::npos)
            replace(name, "{guid}", upperGuid(random));
        InstanceRef made = make(env, path[depth], std::string(className).c_str(), name.c_str());
        if (!made)
            continue;
        if (name == "InsertionHash") {
            random.discard(64);
            made->properties["Value"] = "{" + upperGuid(random) + "}";
        }
        path.resize(depth + 1);
        path.push_back(made);
    }
}

// LeakD Env Logger
}
