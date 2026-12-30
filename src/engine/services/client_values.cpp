// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/services/client_values.h"

#include "engine/services/common.h"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace rbx::services {
namespace {

constexpr const char* kCharacterValues = R"(Humanoid|AutomaticScalingEnabled|b|true
Humanoid|BreakJointsOnDeath|b|true
Humanoid/BodyTypeScale|Value|n|0
Humanoid/BodyProportionScale|Value|n|0
Humanoid/BodyWidthScale|Value|n|1
Humanoid/BodyHeightScale|Value|n|1
Humanoid/BodyDepthScale|Value|n|1
Humanoid/HeadScale|Value|n|1
Humanoid/HumanoidDescription/BodyPartDescription|BodyPart|e|BodyPart.Head
Humanoid/HumanoidDescription/BodyPartDescription|AssetId|n|10725826963
Humanoid/HumanoidDescription/BodyPartDescription|Color|c|232,185,149
Humanoid/HumanoidDescription/BodyPartDescription#2|BodyPart|e|BodyPart.LeftArm
Humanoid/HumanoidDescription/BodyPartDescription#2|AssetId|n|86500054
Humanoid/HumanoidDescription/BodyPartDescription#2|Color|c|232,185,149
Humanoid/HumanoidDescription/BodyPartDescription#3|BodyPart|e|BodyPart.RightArm
Humanoid/HumanoidDescription/BodyPartDescription#3|AssetId|n|86500036
Humanoid/HumanoidDescription/BodyPartDescription#3|Color|c|232,185,149
Humanoid/HumanoidDescription/BodyPartDescription#4|BodyPart|e|BodyPart.Torso
Humanoid/HumanoidDescription/BodyPartDescription#4|AssetId|n|86500008
Humanoid/HumanoidDescription/BodyPartDescription#4|Color|c|232,185,149
Humanoid/HumanoidDescription/BodyPartDescription#5|BodyPart|e|BodyPart.LeftLeg
Humanoid/HumanoidDescription/BodyPartDescription#5|AssetId|n|86500064
Humanoid/HumanoidDescription/BodyPartDescription#5|Color|c|232,185,149
Humanoid/HumanoidDescription/BodyPartDescription#6|BodyPart|e|BodyPart.RightLeg
Humanoid/HumanoidDescription/BodyPartDescription#6|AssetId|n|86500078
Humanoid/HumanoidDescription/BodyPartDescription#6|Color|c|232,185,149
Humanoid/HumanoidDescription/AccessoryDescription|AssetId|n|62234425
Humanoid/HumanoidDescription/AccessoryDescription|AccessoryType|e|AccessoryType.Hair
Humanoid/HumanoidDescription/AccessoryDescription|IsLayered|b|false
Humanoid/HumanoidDescription/AccessoryDescription|Order|n|13
Humanoid/HumanoidDescription/AccessoryDescription#2|AssetId|n|376526673
Humanoid/HumanoidDescription/AccessoryDescription#2|AccessoryType|e|AccessoryType.Face
Humanoid/HumanoidDescription/AccessoryDescription#2|IsLayered|b|false
Humanoid/HumanoidDescription/AccessoryDescription#2|Order|n|1
Health|Enabled|b|true
Health|RunContext|e|RunContext.Legacy
Animate|Enabled|b|true
Animate/ScaleDampeningPercent|Value|n|1
Animate/cheer|Value|s|
Animate/cheer/CheerAnim|AnimationId|s|http://www.roblox.com/asset/?id=507770677
Animate/climb|Value|s|
Animate/climb/ClimbAnim|AnimationId|s|http://www.roblox.com/asset/?id=507765644
Animate/dance|Value|s|
Animate/dance/Animation1|AnimationId|s|http://www.roblox.com/asset/?id=507771019
Animate/dance/Animation1/Weight|Value|n|10
Animate/dance/Animation2|AnimationId|s|http://www.roblox.com/asset/?id=507771955
Animate/dance/Animation2/Weight|Value|n|10
Animate/dance/Animation3|AnimationId|s|http://www.roblox.com/asset/?id=507772104
Animate/dance/Animation3/Weight|Value|n|10
Animate/dance2|Value|s|
Animate/dance2/Animation1|AnimationId|s|http://www.roblox.com/asset/?id=507776043
Animate/dance2/Animation1/Weight|Value|n|10
Animate/dance2/Animation2|AnimationId|s|http://www.roblox.com/asset/?id=507776720
Animate/dance2/Animation2/Weight|Value|n|10
Animate/dance2/Animation3|AnimationId|s|http://www.roblox.com/asset/?id=507776879
Animate/dance2/Animation3/Weight|Value|n|10
Animate/dance3|Value|s|
Animate/dance3/Animation1|AnimationId|s|http://www.roblox.com/asset/?id=507777268
Animate/dance3/Animation1/Weight|Value|n|10
Animate/dance3/Animation2|AnimationId|s|http://www.roblox.com/asset/?id=507777451
Animate/dance3/Animation2/Weight|Value|n|10
Animate/dance3/Animation3|AnimationId|s|http://www.roblox.com/asset/?id=507777623
Animate/dance3/Animation3/Weight|Value|n|10
Animate/fall|Value|s|
Animate/fall/FallAnim|AnimationId|s|http://www.roblox.com/asset/?id=507767968
Animate/idle|Value|s|
Animate/idle/Animation1|AnimationId|s|http://www.roblox.com/asset/?id=507766388
Animate/idle/Animation1/Weight|Value|n|9
Animate/idle/Animation2|AnimationId|s|http://www.roblox.com/asset/?id=507766666
Animate/idle/Animation2/Weight|Value|n|1
Animate/jump|Value|s|
Animate/jump/JumpAnim|AnimationId|s|http://www.roblox.com/asset/?id=507765000
Animate/laugh|Value|s|
Animate/laugh/LaughAnim|AnimationId|s|http://www.roblox.com/asset/?id=507770818
Animate/point|Value|s|
Animate/point/PointAnim|AnimationId|s|http://www.roblox.com/asset/?id=507770453
Animate/run|Value|s|
Animate/run/RunAnim|AnimationId|s|http://www.roblox.com/asset/?id=913376220
Animate/sit|Value|s|
Animate/sit/SitAnim|AnimationId|s|http://www.roblox.com/asset/?id=2506281703
Animate/swim|Value|s|
Animate/swim/Swim|AnimationId|s|http://www.roblox.com/asset/?id=913384386
Animate/swimidle|Value|s|
Animate/swimidle/SwimIdle|AnimationId|s|http://www.roblox.com/asset/?id=913389285
Animate/toollunge|Value|s|
Animate/toollunge/ToolLungeAnim|AnimationId|s|http://www.roblox.com/asset/?id=522638767
Animate/toolnone|Value|s|
Animate/toolnone/ToolNoneAnim|AnimationId|s|http://www.roblox.com/asset/?id=507768375
Animate/toolslash|Value|s|
Animate/toolslash/ToolSlashAnim|AnimationId|s|http://www.roblox.com/asset/?id=522635514
Animate/walk|Value|s|
Animate/walk/WalkAnim|AnimationId|s|http://www.roblox.com/asset/?id=913402848
Animate/wave|Value|s|
Animate/wave/WaveAnim|AnimationId|s|http://www.roblox.com/asset/?id=507770239
Animate/mood|Value|s|
Animate/mood/Animation1|AnimationId|s|rbxassetid://75129275006901
VarietyShades02/Handle|Size|v|1.3280999660491943,0.4484729766845703,1.008039951324463
VarietyShades02/Handle|Massless|b|false
VarietyShades02/Handle|AudioCanCollide|b|false
VarietyShades02/Handle|CanCollide|b|false
VarietyShades02/Handle|CanQuery|b|true
VarietyShades02/Handle|CanTouch|b|true
VarietyShades02/Handle|Locked|b|true
VarietyShades02/Handle|Mass|n|0
VarietyShades02/Handle|MeshSize|v|1.3280999660491943,0.4484729766845703,1.008039951324463
VarietyShades02/Handle|MeshId|s|http://www.roblox.com/asset/?id=116436358  
VarietyShades02/Handle|BrickColor|k|194
VarietyShades02/Handle|CollisionFidelity|e|CollisionFidelity.Box
VarietyShades02/Handle|Transparency|n|0
VarietyShades02/Handle/OriginalSize|Value|v|1.3280999660491943,0.4484729766845703,1.008039951324463
VarietyShades02/Handle/AccessoryRigidConstraint|Attachment0|i|VarietyShades02/Handle/FaceFrontAttachment
VarietyShades02/Handle/AccessoryRigidConstraint|Attachment1|i|Head/FaceFrontAttachment
VarietyShades02/Handle/AccessoryRigidConstraint|Enabled|b|true
VarietyShades02/Handle/FaceFrontAttachment|CFrame|a|3.935383130482251e-09,-0.1399998664855957,-0.4502722918987274,1,0,0,0,1,0,0,0,1
VarietyShades02/Handle/FaceFrontAttachment/OriginalPosition|Value|v|3.9353835745714605e-09,-0.1399998664855957,-0.4502722918987274
Hat1/Handle|Size|v|1.4947700500488281,1.3610409498214722,1.6491899490356445
Hat1/Handle|Massless|b|false
Hat1/Handle|AudioCanCollide|b|false
Hat1/Handle|CanCollide|b|false
Hat1/Handle|CanQuery|b|true
Hat1/Handle|CanTouch|b|true
Hat1/Handle|Locked|b|false
Hat1/Handle|Mass|n|0
Hat1/Handle|MeshSize|v|1.4947700500488281,1.2373099327087402,1.6491899490356445
Hat1/Handle|MeshId|s|rbxassetid://117529535472346
Hat1/Handle|BrickColor|k|194
Hat1/Handle|CollisionFidelity|e|CollisionFidelity.Default
Hat1/Handle|Transparency|n|0
Hat1/Handle/OriginalSize|Value|v|1.4947700500488281,1.3610409498214722,1.6491899490356445
Hat1/Handle/HairAttachment|CFrame|a|0.002500006230548024,0.2370533049106598,0.030297771096229553,1,0,0,0,1,0,0,0,1
Hat1/Handle/HairAttachment/OriginalPosition|Value|v|0.002500006230548024,0.2370533049106598,0.030297771096229553
Hat1/Handle/AccessoryRigidConstraint|Attachment0|i|Hat1/Handle/HairAttachment
Hat1/Handle/AccessoryRigidConstraint|Attachment1|i|Head/HairAttachment
Hat1/Handle/AccessoryRigidConstraint|Enabled|b|true
UpperTorso|Size|v|1.8390778303146362,1.9012384414672852,1.0733120441436768
UpperTorso|Massless|b|false
UpperTorso|AudioCanCollide|b|false
UpperTorso|CanCollide|b|true
UpperTorso|CanQuery|b|true
UpperTorso|CanTouch|b|true
UpperTorso|Locked|b|true
UpperTorso|Mass|n|2.6270039081573486
UpperTorso|MeshSize|v|1.8390778303146362,1.9012384414672852,1.0733120441436768
UpperTorso|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168468
UpperTorso|BrickColor|k|125
UpperTorso|CollisionFidelity|e|CollisionFidelity.Box
UpperTorso|Transparency|n|0
UpperTorso/UpperTorso|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557249
UpperTorso/LeftLowerArmNoCollision|Part0|i|UpperTorso
UpperTorso/LeftLowerArmNoCollision|Part1|i|LeftLowerArm
UpperTorso/LeftLowerArmNoCollision|Enabled|b|true
UpperTorso/Waist|Attachment0|i|LowerTorso/WaistRigAttachment
UpperTorso/Waist|Attachment1|i|UpperTorso/WaistRigAttachment
UpperTorso/Waist|Enabled|b|true
UpperTorso/Waist|IsKinematic|b|true
UpperTorso/RightLowerArmNoCollision|Part0|i|UpperTorso
UpperTorso/RightLowerArmNoCollision|Part1|i|RightLowerArm
UpperTorso/RightLowerArmNoCollision|Enabled|b|true
UpperTorso/OriginalSize|Value|v|1.8390778303146362,1.9012384414672852,1.0733120441436768
UpperTorso/RightLowerLegNoCollision|Part0|i|UpperTorso
UpperTorso/RightLowerLegNoCollision|Part1|i|RightLowerLeg
UpperTorso/RightLowerLegNoCollision|Enabled|b|true
UpperTorso/LeftCollarAttachment|CFrame|a|-0.7133379578590393,0.9192795753479004,0.019247697666287422,1,0,0,0,1,0,0,0,1
UpperTorso/LeftCollarAttachment/OriginalPosition|Value|v|-0.7133379578590393,0.9192795753479004,0.019247697666287422
UpperTorso/LeftShoulderRigAttachment|CFrame|a|-0.9160260558128357,0.6031520366668701,0.019247889518737793,1,0,0,0,1,0,0,0,1
UpperTorso/LeftShoulderRigAttachment/OriginalPosition|Value|v|-0.9160260558128357,0.6031520366668701,0.019247889518737793
UpperTorso/LeftShoulderRigAttachment/JointRotation|CFrame|a|0,0,0,-1,0,0,0,1,0,0,0,-1
UpperTorso/LeftShoulderRigAttachment/JointRotation/OriginalPosition|Value|v|-0.9160260558128357,0.6031520366668701,0.019247889518737793
UpperTorso/BodyBackAttachment|CFrame|a|1.2246434115138196e-16,-0.050381362438201904,0.5192477703094482,1,0,0,0,1,0,0,0,1
UpperTorso/BodyBackAttachment/OriginalPosition|Value|v|1.2246434115138196e-16,-0.050381362438201904,0.5192477703094482
UpperTorso/WaistBallSocket|Attachment0|i|LowerTorso/WaistRigAttachment
UpperTorso/WaistBallSocket|Attachment1|i|UpperTorso/WaistRigAttachment
UpperTorso/WaistBallSocket|Enabled|b|true
UpperTorso/RightCollarAttachment|CFrame|a|0.7133379578590393,0.9192795753479004,0.019247816875576973,1,0,0,0,1,0,0,0,1
UpperTorso/RightCollarAttachment/OriginalPosition|Value|v|0.7133379578590393,0.9192795753479004,0.019247816875576973
UpperTorso/LeftLowerLegNoCollision|Part0|i|UpperTorso
UpperTorso/LeftLowerLegNoCollision|Part1|i|LeftLowerLeg
UpperTorso/LeftLowerLegNoCollision|Enabled|b|true
UpperTorso/RightShoulderRigAttachment|CFrame|a|0.9160000085830688,0.6031519174575806,0.019247889518737793,1,0,0,0,1,0,0,0,1
UpperTorso/RightShoulderRigAttachment/JointRotation|CFrame|a|0,0,0,1,0,0,0,1,0,0,0,1
UpperTorso/RightShoulderRigAttachment/JointRotation/OriginalPosition|Value|v|0.9160000085830688,0.6031519174575806,0.019247889518737793
UpperTorso/RightShoulderRigAttachment/OriginalPosition|Value|v|0.9160000085830688,0.6031519174575806,0.019247889518737793
UpperTorso/WaistRigAttachment|CFrame|a|4.898552668754944e-17,-0.6503813862800598,0.019247889518737793,1,0,0,0,1,0,0,0,1
UpperTorso/WaistRigAttachment/OriginalPosition|Value|v|4.898552668754944e-17,-0.6503813862800598,0.019247889518737793
UpperTorso/LeftUpperLegNoCollision|Part0|i|UpperTorso
UpperTorso/LeftUpperLegNoCollision|Part1|i|LeftUpperLeg
UpperTorso/LeftUpperLegNoCollision|Enabled|b|true
UpperTorso/NeckAttachment|CFrame|a|9.018695124041187e-09,0.9496214389801025,0.019247841089963913,1,0,0,0,1,0,0,0,1
UpperTorso/NeckAttachment/OriginalPosition|Value|v|9.018695124041187e-09,0.9496214389801025,0.019247841089963913
UpperTorso/BodyFrontAttachment|CFrame|a|1.2246434115138196e-16,-0.050381362438201904,-0.4807521104812622,1,0,0,0,1,0,0,0,1
UpperTorso/BodyFrontAttachment/OriginalPosition|Value|v|1.2246434115138196e-16,-0.050381362438201904,-0.4807521104812622
)"
R"(UpperTorso/NeckRigAttachment|CFrame|a|2.4492934404725397e-16,0.9496214389801025,0.019247889518737793,1,0,0,0,1,0,0,0,1
UpperTorso/NeckRigAttachment/OriginalPosition|Value|v|2.4492934404725397e-16,0.9496214389801025,0.019247889518737793
UpperTorso/AvatarPartScaleType|Value|s|Classic
UpperTorso/RightUpperLegNoCollision|Part0|i|UpperTorso
UpperTorso/RightUpperLegNoCollision|Part1|i|RightUpperLeg
UpperTorso/RightUpperLegNoCollision|Enabled|b|true
UpperTorso/HumanoidRootPartNoCollision|Part0|i|UpperTorso
UpperTorso/HumanoidRootPartNoCollision|Part1|i|HumanoidRootPart
UpperTorso/HumanoidRootPartNoCollision|Enabled|b|true
HumanoidRootPart|Size|v|2,2,1
HumanoidRootPart|Massless|b|false
HumanoidRootPart|AudioCanCollide|b|false
HumanoidRootPart|CanCollide|b|true
HumanoidRootPart|Locked|b|false
HumanoidRootPart|Mass|n|2.799999952316284
HumanoidRootPart|BrickColor|k|194
HumanoidRootPart/RootRigAttachment|CFrame|a|0,-1,0,1,0,0,0,1,0,0,0,1
HumanoidRootPart/RootRigAttachment/OriginalPosition|Value|v|0,-0.3499999940395355,0
HumanoidRootPart/RootAttachment|CFrame|a|0,0,0,1,0,0,0,1,0,0,0,1
HumanoidRootPart/RootAttachment/OriginalPosition|Value|v|0,0,0
HumanoidRootPart/OriginalSize|Value|v|2,2,1
RightFoot|Size|v|0.7213894724845886,0.8200726509094238,1.2430260181427002
RightFoot|Massless|b|false
RightFoot|AudioCanCollide|b|false
RightFoot|CanCollide|b|false
RightFoot|CanQuery|b|true
RightFoot|CanTouch|b|true
RightFoot|Locked|b|true
RightFoot|Mass|n|0.5147547721862793
RightFoot|MeshSize|v|0.7213894724845886,0.8200726509094238,1.2430260181427002
RightFoot|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168542
RightFoot|BrickColor|k|125
RightFoot|CollisionFidelity|e|CollisionFidelity.Box
RightFoot|Transparency|n|0
RightFoot/RightAnkleBallSocket|Attachment0|i|RightLowerLeg/RightAnkleRigAttachment
RightFoot/RightAnkleBallSocket|Attachment1|i|RightFoot/RightAnkleRigAttachment
RightFoot/RightAnkleBallSocket|Enabled|b|true
RightFoot/RightAnkle|Attachment0|i|RightLowerLeg/RightAnkleRigAttachment
RightFoot/RightAnkle|Attachment1|i|RightFoot/RightAnkleRigAttachment
RightFoot/RightAnkle|Enabled|b|true
RightFoot/RightAnkle|IsKinematic|b|true
RightFoot/AvatarPartScaleType|Value|s|Classic
RightFoot/RightAnkleRigAttachment|CFrame|a|0.07992884516716003,0.061177849769592285,0.18451127409934998,1,0,0,0,1,0,0,0,1
RightFoot/RightAnkleRigAttachment/OriginalPosition|Value|v|0.07992884516716003,0.061177849769592285,0.18451127409934998
RightFoot/RightFootAttachment|CFrame|a|0.07992878556251526,-0.4120161533355713,0.18440909683704376,1,0,0,0,1,0,0,0,1
RightFoot/RightFootAttachment/OriginalPosition|Value|v|0.07992878556251526,-0.4120161533355713,0.18440909683704376
RightFoot/RightFoot|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557181
RightFoot/OriginalSize|Value|v|0.7213894724845886,0.8200726509094238,1.2430260181427002
RightLowerArm|Size|v|0.8118550777435303,1.1605454683303833,0.9022700786590576
RightLowerArm|Massless|b|false
RightLowerArm|AudioCanCollide|b|false
RightLowerArm|CanCollide|b|false
RightLowerArm|CanQuery|b|true
RightLowerArm|CanTouch|b|true
RightLowerArm|Locked|b|true
RightLowerArm|Mass|n|0.5950798988342285
RightLowerArm|MeshSize|v|0.8118550777435303,1.1605454683303833,0.9022700786590576
RightLowerArm|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168400
RightLowerArm|BrickColor|k|125
RightLowerArm|CollisionFidelity|e|CollisionFidelity.Box
RightLowerArm|Transparency|n|0
RightLowerArm/RightElbowRigAttachment|CFrame|a|-0.1397026777267456,0.29520970582962036,0.0008615255355834961,1,0,0,0,1,0,0,0,1
RightLowerArm/RightElbowRigAttachment/OriginalPosition|Value|v|-0.1397026777267456,0.29520970582962036,0.0008615255355834961
RightLowerArm/OriginalSize|Value|v|0.8118550777435303,1.1605454683303833,0.9022700786590576
RightLowerArm/RightElbowBallSocket|Attachment0|i|RightUpperArm/RightElbowRigAttachment
RightLowerArm/RightElbowBallSocket|Attachment1|i|RightLowerArm/RightElbowRigAttachment
RightLowerArm/RightElbowBallSocket|Enabled|b|true
RightLowerArm/RightWristRigAttachment|CFrame|a|0.0682973861694336,-0.45079028606414795,-0.20414185523986816,1,0,0,0,1,0,0,0,1
RightLowerArm/RightWristRigAttachment/OriginalPosition|Value|v|0.0682973861694336,-0.45079028606414795,-0.20414185523986816
RightLowerArm/RightElbow|Attachment0|i|RightUpperArm/RightElbowRigAttachment
RightLowerArm/RightElbow|Attachment1|i|RightLowerArm/RightElbowRigAttachment
RightLowerArm/RightElbow|Enabled|b|true
RightLowerArm/RightElbow|IsKinematic|b|true
RightLowerArm/RightLowerArm|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557248
RightLowerArm/AvatarPartScaleType|Value|s|Classic
Head|Size|v|1.1978399753570557,1.2024002075195312,1.2091310024261475
Head|Massless|b|false
Head|AudioCanCollide|b|false
Head|CanCollide|b|false
Head|CanQuery|b|true
Head|CanTouch|b|true
Head|Locked|b|true
Head|Mass|n|0.8616012334823608
Head|MeshSize|v|1.1978399753570557,1.2024002075195312,1.2091310024261475
Head|MeshId|s|rbxassetid://104250228361467
Head|BrickColor|k|125
Head|CollisionFidelity|e|CollisionFidelity.Default
Head|Transparency|n|0
Head/Neck|Attachment0|i|UpperTorso/NeckRigAttachment
Head/Neck|Attachment1|i|Head/NeckRigAttachment
Head/Neck|Enabled|b|true
Head/Neck|IsKinematic|b|true
Head/OriginalSize|Value|v|1.1978399753570557,1.2024002075195312,1.2091310024261475
Head/LeftUpperArmNoCollision|Part0|i|Head
Head/LeftUpperArmNoCollision|Part1|i|LeftUpperArm
Head/LeftUpperArmNoCollision|Enabled|b|true
Head/NeckRigAttachment|CFrame|a|2.3896427333489317e-16,-0.5858105421066284,0.005887538194656372,1,0,0,0,1,0,0,0,1
Head/NeckRigAttachment/OriginalPosition|Value|v|2.3896427333489317e-16,-0.5858105421066284,0.005887538194656372
Head/HatAttachment|CFrame|a|3.8502382896278694e-16,0.606856107711792,0.005887538194656372,1,0,0,0,1,0,0,0,1
Head/HatAttachment/OriginalPosition|Value|v|3.8502382896278694e-16,0.606856107711792,0.005887538194656372
Head/RightUpperArmNoCollision|Part0|i|Head
Head/RightUpperArmNoCollision|Part1|i|RightUpperArm
Head/RightUpperArmNoCollision|Enabled|b|true
Head/HeadWrapTarget|CageMeshId|s|rbxassetid://123453390277558
Head/HumanoidRootPartNoCollision|Part0|i|Head
Head/HumanoidRootPartNoCollision|Part1|i|HumanoidRootPart
Head/HumanoidRootPartNoCollision|Enabled|b|true
Head/FaceCenterAttachment|CFrame|a|2.992158973950189e-16,-0.09381890296936035,0.005887538194656372,1,0,0,0,1,0,0,0,1
Head/FaceCenterAttachment/OriginalPosition|Value|v|2.992158973950189e-16,-0.09381890296936035,0.005887538194656372
Head/AvatarPartScaleType|Value|s|Classic
Head/HairAttachment|CFrame|a|3.8502382896278694e-16,0.606856107711792,0.005887538194656372,1,0,0,0,1,0,0,0,1
Head/HairAttachment/OriginalPosition|Value|v|3.8502382896278694e-16,0.606856107711792,0.005887538194656372
Head/FaceFrontAttachment|CFrame|a|3.089527793517235e-16,-0.014311075210571289,-0.5887722969055176,1,0,0,0,1,0,0,0,1
Head/FaceFrontAttachment/OriginalPosition|Value|v|3.089527793517235e-16,-0.014311075210571289,-0.5887722969055176
Head/NeckBallSocket|Attachment0|i|UpperTorso/NeckRigAttachment
Head/NeckBallSocket|Attachment1|i|Head/NeckRigAttachment
Head/NeckBallSocket|Enabled|b|true
RightHand|Size|v|0.7531499862670898,0.8905297517776489,0.7729461193084717
RightHand|Massless|b|false
RightHand|AudioCanCollide|b|false
RightHand|CanCollide|b|false
RightHand|CanQuery|b|true
RightHand|CanTouch|b|true
RightHand|Locked|b|true
RightHand|Mass|n|0.36289182305336
RightHand|MeshSize|v|0.7531499862670898,0.8905297517776489,0.7729461193084717
RightHand|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168401
RightHand|BrickColor|k|125
RightHand|CollisionFidelity|e|CollisionFidelity.Box
RightHand|Transparency|n|0
RightHand/RightWristRigAttachment|CFrame|a|-0.04431486129760742,0.23328781127929688,0.12412619590759277,1,0,0,0,1,0,0,0,1
RightHand/RightWristRigAttachment/OriginalPosition|Value|v|-0.04431486129760742,0.23328781127929688,0.12412619590759277
RightHand/RightWrist|Attachment0|i|RightLowerArm/RightWristRigAttachment
RightHand/RightWrist|Attachment1|i|RightHand/RightWristRigAttachment
RightHand/RightWrist|Enabled|b|true
RightHand/RightWrist|IsKinematic|b|true
RightHand/OriginalSize|Value|v|0.7531499862670898,0.8905297517776489,0.7729461193084717
RightHand/RightHand|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557243
RightHand/RightGripAttachment|CFrame|a|-0.04431509971618652,-0.04171210527420044,-0.04754513502120972,1,0,0,0,0,1,0,-1,0
RightHand/RightGripAttachment/OriginalPosition|Value|v|-0.04431509971618652,-0.04171210527420044,-0.04754513502120972
RightHand/AvatarPartScaleType|Value|s|Classic
RightHand/RightWristBallSocket|Attachment0|i|RightLowerArm/RightWristRigAttachment
RightHand/RightWristBallSocket|Attachment1|i|RightHand/RightWristRigAttachment
RightHand/RightWristBallSocket|Enabled|b|true
LeftHand|Size|v|0.7531499862670898,0.8905297517776489,0.7729460000991821
LeftHand|Massless|b|false
LeftHand|AudioCanCollide|b|false
LeftHand|CanCollide|b|false
LeftHand|CanQuery|b|true
LeftHand|CanTouch|b|true
LeftHand|Locked|b|true
LeftHand|Mass|n|0.3628917336463928
LeftHand|MeshSize|v|0.7531499862670898,0.8905297517776489,0.7729460000991821
LeftHand|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168403
LeftHand|BrickColor|k|125
LeftHand|CollisionFidelity|e|CollisionFidelity.Box
LeftHand|Transparency|n|0
LeftHand/LeftWristRigAttachment|CFrame|a|0.04403650760650635,0.23360039293766022,0.1241263747215271,1,0,0,0,1,0,0,0,1
LeftHand/LeftWristRigAttachment/OriginalPosition|Value|v|0.04403650760650635,0.23360039293766022,0.1241263747215271
LeftHand/LeftGripAttachment|CFrame|a|0.04355752468109131,-0.0413995236158371,-0.04754495620727539,1,0,0,0,0,1,0,-1,0
LeftHand/LeftGripAttachment/OriginalPosition|Value|v|0.04355752468109131,-0.0413995236158371,-0.04754495620727539
LeftHand/LeftHand|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557176
LeftHand/OriginalSize|Value|v|0.7531499862670898,0.8905297517776489,0.7729460000991821
LeftHand/LeftWristBallSocket|Attachment0|i|LeftLowerArm/LeftWristRigAttachment
LeftHand/LeftWristBallSocket|Attachment1|i|LeftHand/LeftWristRigAttachment
LeftHand/LeftWristBallSocket|Enabled|b|true
LeftHand/LeftWrist|Attachment0|i|LeftLowerArm/LeftWristRigAttachment
LeftHand/LeftWrist|Attachment1|i|LeftHand/LeftWristRigAttachment
LeftHand/LeftWrist|Enabled|b|true
LeftHand/LeftWrist|IsKinematic|b|true
LeftHand/AvatarPartScaleType|Value|s|Classic
RightLowerLeg|Size|v|0.7213890552520752,1.2634086608886719,0.8536258935928345
RightLowerLeg|Massless|b|false
RightLowerLeg|AudioCanCollide|b|false
RightLowerLeg|CanCollide|b|false
RightLowerLeg|CanQuery|b|true
RightLowerLeg|CanTouch|b|true
RightLowerLeg|Locked|b|true
RightLowerLeg|Mass|n|0.5446017384529114
RightLowerLeg|MeshSize|v|0.7213890552520752,1.2634086608886719,0.8536258935928345
RightLowerLeg|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168540
RightLowerLeg|BrickColor|k|125
RightLowerLeg|CollisionFidelity|e|CollisionFidelity.Box
RightLowerLeg|Transparency|n|0
RightLowerLeg/RightKneeRigAttachment|CFrame|a|0.07992947101593018,0.2835242748260498,-0.010231594555079937,1,0,0,0,1,0,0,0,1
RightLowerLeg/RightKneeRigAttachment/OriginalPosition|Value|v|0.07992947101593018,0.2835242748260498,-0.010231594555079937
RightLowerLeg/RightKneeBallSocket|Attachment0|i|RightUpperLeg/RightKneeRigAttachment
RightLowerLeg/RightKneeBallSocket|Attachment1|i|RightLowerLeg/RightKneeRigAttachment
RightLowerLeg/RightKneeBallSocket|Enabled|b|true
RightLowerLeg/RightKnee|Attachment0|i|RightUpperLeg/RightKneeRigAttachment
RightLowerLeg/RightKnee|Attachment1|i|RightLowerLeg/RightKneeRigAttachment
RightLowerLeg/RightKnee|Enabled|b|true
RightLowerLeg/RightKnee|IsKinematic|b|true
RightLowerLeg/AvatarPartScaleType|Value|s|Classic
RightLowerLeg/RightAnkleRigAttachment|CFrame|a|0.07992953062057495,-0.2849346399307251,-0.010219660587608814,1,0,0,0,1,0,0,0,1
)"
R"(RightLowerLeg/RightAnkleRigAttachment/OriginalPosition|Value|v|0.07992953062057495,-0.2849346399307251,-0.010219660587608814
RightLowerLeg/RightLowerLeg|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557241
RightLowerLeg/OriginalSize|Value|v|0.7213890552520752,1.2634086608886719,0.8536258935928345
LeftLowerArm|Size|v|0.811855137348175,1.1605454683303833,0.9022700786590576
LeftLowerArm|Massless|b|false
LeftLowerArm|AudioCanCollide|b|false
LeftLowerArm|CanCollide|b|false
LeftLowerArm|CanQuery|b|true
LeftLowerArm|CanTouch|b|true
LeftLowerArm|Locked|b|true
LeftLowerArm|Mass|n|0.5950798988342285
LeftLowerArm|MeshSize|v|0.811855137348175,1.1605454683303833,0.9022700786590576
LeftLowerArm|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168418
LeftLowerArm|BrickColor|k|125
LeftLowerArm|CollisionFidelity|e|CollisionFidelity.Box
LeftLowerArm|Transparency|n|0
LeftLowerArm/OriginalSize|Value|v|0.811855137348175,1.1605454683303833,0.9022700786590576
LeftLowerArm/LeftElbowRigAttachment|CFrame|a|0.1392000913619995,0.2954180836677551,0.0008617639541625977,1,0,0,0,1,0,0,0,1
LeftLowerArm/LeftElbowRigAttachment/OriginalPosition|Value|v|0.1392000913619995,0.2954180836677551,0.0008617639541625977
LeftLowerArm/LeftLowerArm|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557184
LeftLowerArm/LeftWristRigAttachment|CFrame|a|-0.06857585906982422,-0.4504777789115906,-0.20414161682128906,1,0,0,0,1,0,0,0,1
LeftLowerArm/LeftWristRigAttachment/OriginalPosition|Value|v|-0.06857585906982422,-0.4504777789115906,-0.20414161682128906
LeftLowerArm/LeftElbowBallSocket|Attachment0|i|LeftUpperArm/LeftElbowRigAttachment
LeftLowerArm/LeftElbowBallSocket|Attachment1|i|LeftLowerArm/LeftElbowRigAttachment
LeftLowerArm/LeftElbowBallSocket|Enabled|b|true
LeftLowerArm/LeftElbow|Attachment0|i|LeftUpperArm/LeftElbowRigAttachment
LeftLowerArm/LeftElbow|Attachment1|i|LeftLowerArm/LeftElbowRigAttachment
LeftLowerArm/LeftElbow|Enabled|b|true
LeftLowerArm/LeftElbow|IsKinematic|b|true
LeftLowerArm/AvatarPartScaleType|Value|s|Classic
LeftLowerLeg|Size|v|0.7213889956474304,1.2634233236312866,0.8535963296890259
LeftLowerLeg|Massless|b|false
LeftLowerLeg|AudioCanCollide|b|false
LeftLowerLeg|CanCollide|b|false
LeftLowerLeg|CanQuery|b|true
LeftLowerLeg|CanTouch|b|true
LeftLowerLeg|Locked|b|true
LeftLowerLeg|Mass|n|0.5445891618728638
LeftLowerLeg|MeshSize|v|0.7213889956474304,1.2634096145629883,0.8535963296890259
LeftLowerLeg|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168545
LeftLowerLeg|BrickColor|k|125
LeftLowerLeg|CollisionFidelity|e|CollisionFidelity.Box
LeftLowerLeg|Transparency|n|0
LeftLowerLeg/OriginalSize|Value|v|0.7213889956474304,1.2634096145629883,0.8535963296890259
LeftLowerLeg/LeftAnkleRigAttachment|CFrame|a|-0.07992950081825256,-0.2849379777908325,-0.010282551869750023,1,0,0,0,1,0,0,0,1
LeftLowerLeg/LeftAnkleRigAttachment/OriginalPosition|Value|v|-0.07992950081825256,-0.2849348783493042,-0.010282551869750023
LeftLowerLeg/LeftKneeRigAttachment|CFrame|a|-0.07992950081825256,0.2833954989910126,-0.01027975045144558,1,0,0,0,1,0,0,0,1
LeftLowerLeg/LeftKneeRigAttachment/OriginalPosition|Value|v|-0.07992950081825256,0.28339242935180664,-0.01027975045144558
LeftLowerLeg/LeftLowerLeg|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557173
LeftLowerLeg/LeftKneeBallSocket|Attachment0|i|LeftUpperLeg/LeftKneeRigAttachment
LeftLowerLeg/LeftKneeBallSocket|Attachment1|i|LeftLowerLeg/LeftKneeRigAttachment
LeftLowerLeg/LeftKneeBallSocket|Enabled|b|true
LeftLowerLeg/LeftKnee|Attachment0|i|LeftUpperLeg/LeftKneeRigAttachment
LeftLowerLeg/LeftKnee|Attachment1|i|LeftLowerLeg/LeftKneeRigAttachment
LeftLowerLeg/LeftKnee|Enabled|b|true
LeftLowerLeg/LeftKnee|IsKinematic|b|true
LeftLowerLeg/AvatarPartScaleType|Value|s|Classic
RightUpperArm|Size|v|0.942632257938385,1.2126444578170776,0.7589428424835205
RightUpperArm|Massless|b|false
RightUpperArm|AudioCanCollide|b|false
RightUpperArm|CanCollide|b|false
RightUpperArm|CanQuery|b|true
RightUpperArm|CanTouch|b|true
RightUpperArm|Locked|b|true
RightUpperArm|Mass|n|0.6072714328765869
RightUpperArm|MeshSize|v|0.942632257938385,1.2126444578170776,0.7589428424835205
RightUpperArm|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168398
RightUpperArm|BrickColor|k|125
RightUpperArm|CollisionFidelity|e|CollisionFidelity.Box
RightUpperArm|Transparency|n|0
RightUpperArm/RightShoulderRigAttachment|CFrame|a|-0.23177111148834229,0.33869469165802,-0.0746389627456665,1,0,0,0,1,0,0,0,1
RightUpperArm/RightShoulderRigAttachment/OriginalPosition|Value|v|-0.23177111148834229,0.33869469165802,-0.0746389627456665
RightUpperArm/RightShoulderRigAttachment/JointRotation|CFrame|a|0,0,0,0,1,-0,-1,0,0,0,0,1
RightUpperArm/RightShoulderRigAttachment/JointRotation/OriginalPosition|Value|v|-0.23177111148834229,0.33869469165802,-0.0746389627456665
RightUpperArm/RightUpperArm|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557239
RightUpperArm/RightHandNoCollision|Part0|i|RightUpperArm
RightUpperArm/RightHandNoCollision|Part1|i|RightHand
RightUpperArm/RightHandNoCollision|Enabled|b|true
RightUpperArm/RightShoulderAttachment|CFrame|a|-0.18431830406188965,0.5096218585968018,-0.07463908195495605,1,0,0,0,1,0,0,0,1
RightUpperArm/RightShoulderAttachment/OriginalPosition|Value|v|-0.18431830406188965,0.5096218585968018,-0.07463908195495605
RightUpperArm/RightShoulderBallSocket|Attachment0|i|UpperTorso/RightShoulderRigAttachment/JointRotation
RightUpperArm/RightShoulderBallSocket|Attachment1|i|RightUpperArm/RightShoulderRigAttachment/JointRotation
RightUpperArm/RightShoulderBallSocket|Enabled|b|true
RightUpperArm/OriginalSize|Value|v|0.942632257938385,1.2126444578170776,0.7589428424835205
RightUpperArm/RightShoulder|Attachment0|i|UpperTorso/RightShoulderRigAttachment
RightUpperArm/RightShoulder|Attachment1|i|RightUpperArm/RightShoulderRigAttachment
RightUpperArm/RightShoulder|Enabled|b|true
RightUpperArm/RightShoulder|IsKinematic|b|true
RightUpperArm/AvatarPartScaleType|Value|s|Classic
RightUpperArm/RightElbowRigAttachment|CFrame|a|0.10622882843017578,-0.2393052577972412,-0.0746389627456665,1,0,0,0,1,0,0,0,1
RightUpperArm/RightElbowRigAttachment/OriginalPosition|Value|v|0.10622882843017578,-0.2393052577972412,-0.0746389627456665
LeftUpperArm|Size|v|0.9424356818199158,1.2126445770263672,0.7589428424835205
LeftUpperArm|Massless|b|false
LeftUpperArm|AudioCanCollide|b|false
LeftUpperArm|CanCollide|b|false
LeftUpperArm|CanQuery|b|true
LeftUpperArm|CanTouch|b|true
LeftUpperArm|Locked|b|true
LeftUpperArm|Mass|n|0.6071449518203735
LeftUpperArm|MeshSize|v|0.9424356818199158,1.2126445770263672,0.7589428424835205
LeftUpperArm|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168402
LeftUpperArm|BrickColor|k|125
LeftUpperArm|CollisionFidelity|e|CollisionFidelity.Box
LeftUpperArm|Transparency|n|0
LeftUpperArm/OriginalSize|Value|v|0.9424356818199158,1.2126445770263672,0.7589428424835205
LeftUpperArm/LeftShoulderAttachment|CFrame|a|0.18421971797943115,0.5096219778060913,-0.07463884353637695,1,0,0,0,1,0,0,0,1
LeftUpperArm/LeftShoulderAttachment/OriginalPosition|Value|v|0.18421971797943115,0.5096219778060913,-0.07463884353637695
LeftUpperArm/LeftUpperArm|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557172
LeftUpperArm/LeftShoulderBallSocket|Attachment0|i|UpperTorso/LeftShoulderRigAttachment/JointRotation
LeftUpperArm/LeftShoulderBallSocket|Attachment1|i|LeftUpperArm/LeftShoulderRigAttachment/JointRotation
LeftUpperArm/LeftShoulderBallSocket|Enabled|b|true
LeftUpperArm/LeftHandNoCollision|Part0|i|LeftUpperArm
LeftUpperArm/LeftHandNoCollision|Part1|i|LeftHand
LeftUpperArm/LeftHandNoCollision|Enabled|b|true
LeftUpperArm/AvatarPartScaleType|Value|s|Classic
LeftUpperArm/LeftElbowRigAttachment|CFrame|a|-0.10682964324951172,-0.2390967607498169,-0.0746387243270874,1,0,0,0,1,0,0,0,1
LeftUpperArm/LeftElbowRigAttachment/OriginalPosition|Value|v|-0.10682964324951172,-0.2390967607498169,-0.0746387243270874
LeftUpperArm/LeftShoulder|Attachment0|i|UpperTorso/LeftShoulderRigAttachment
LeftUpperArm/LeftShoulder|Attachment1|i|LeftUpperArm/LeftShoulderRigAttachment
LeftUpperArm/LeftShoulder|Enabled|b|true
LeftUpperArm/LeftShoulder|IsKinematic|b|true
LeftUpperArm/LeftShoulderRigAttachment|CFrame|a|0.23164671659469604,0.33869481086730957,-0.0746387243270874,1,0,0,0,1,0,0,0,1
LeftUpperArm/LeftShoulderRigAttachment/OriginalPosition|Value|v|0.23164671659469604,0.33869481086730957,-0.0746387243270874
LeftUpperArm/LeftShoulderRigAttachment/JointRotation|CFrame|a|0,0,0,0,-1,-0,-1,0,-0,0,0,-1
LeftUpperArm/LeftShoulderRigAttachment/JointRotation/OriginalPosition|Value|v|0.23164671659469604,0.33869481086730957,-0.0746387243270874
LeftFoot|Size|v|0.7213894128799438,0.820060670375824,1.2430022954940796
LeftFoot|Massless|b|false
LeftFoot|AudioCanCollide|b|false
LeftFoot|CanCollide|b|false
LeftFoot|CanQuery|b|true
LeftFoot|CanTouch|b|true
LeftFoot|Locked|b|true
LeftFoot|Mass|n|0.5147373676300049
LeftFoot|MeshSize|v|0.7213894128799438,0.8200517892837524,1.2430022954940796
LeftFoot|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168537
LeftFoot|BrickColor|k|125
LeftFoot|CollisionFidelity|e|CollisionFidelity.Box
LeftFoot|Transparency|n|0
LeftFoot/LeftAnkleRigAttachment|CFrame|a|-0.07992887496948242,0.06116742640733719,0.18442071974277496,1,0,0,0,1,0,0,0,1
LeftFoot/LeftAnkleRigAttachment/OriginalPosition|Value|v|-0.07992887496948242,0.06116676330566406,0.18442071974277496
LeftFoot/LeftFootAttachment|CFrame|a|-0.07992866635322571,-0.4120318293571472,0.1844228357076645,1,0,0,0,1,0,0,0,1
LeftFoot/LeftFootAttachment/OriginalPosition|Value|v|-0.07992866635322571,-0.41202735900878906,0.1844228357076645
LeftFoot/LeftFoot|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557171
LeftFoot/OriginalSize|Value|v|0.7213894128799438,0.8200517892837524,1.2430022954940796
LeftFoot/LeftAnkleBallSocket|Attachment0|i|LeftLowerLeg/LeftAnkleRigAttachment
LeftFoot/LeftAnkleBallSocket|Attachment1|i|LeftFoot/LeftAnkleRigAttachment
LeftFoot/LeftAnkleBallSocket|Enabled|b|true
LeftFoot/LeftAnkle|Attachment0|i|LeftLowerLeg/LeftAnkleRigAttachment
LeftFoot/LeftAnkle|Attachment1|i|LeftFoot/LeftAnkleRigAttachment
LeftFoot/LeftAnkle|Enabled|b|true
LeftFoot/LeftAnkle|IsKinematic|b|true
LeftFoot/AvatarPartScaleType|Value|s|Classic
RightUpperLeg|Size|v|0.7807660102844238,1.742316484451294,0.8536513447761536
RightUpperLeg|Massless|b|false
RightUpperLeg|AudioCanCollide|b|false
RightUpperLeg|CanCollide|b|false
RightUpperLeg|CanQuery|b|true
RightUpperLeg|CanTouch|b|true
RightUpperLeg|Locked|b|true
RightUpperLeg|Mass|n|0.8128801584243774
RightUpperLeg|MeshSize|v|0.7807660102844238,1.742316484451294,0.8536513447761536
RightUpperLeg|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168571
RightUpperLeg|BrickColor|k|125
RightUpperLeg|CollisionFidelity|e|CollisionFidelity.Box
RightUpperLeg|Transparency|n|0
RightUpperLeg/RightHipBallSocket|Attachment0|i|LowerTorso/RightHipRigAttachment
RightUpperLeg/RightHipBallSocket|Attachment1|i|RightUpperLeg/RightHipRigAttachment
RightUpperLeg/RightHipBallSocket|Enabled|b|true
RightUpperLeg/AvatarPartScaleType|Value|s|Classic
RightUpperLeg/RightHip|Attachment0|i|LowerTorso/RightHipRigAttachment
RightUpperLeg/RightHip|Attachment1|i|RightUpperLeg/RightHipRigAttachment
RightUpperLeg/RightHip|Enabled|b|true
RightUpperLeg/RightHip|IsKinematic|b|true
RightUpperLeg/RightKneeRigAttachment|CFrame|a|0.10961800813674927,-0.5227115154266357,-0.010273377411067486,1,0,0,0,1,0,0,0,1
RightUpperLeg/RightKneeRigAttachment/OriginalPosition|Value|v|0.10961800813674927,-0.5227115154266357,-0.010273377411067486
RightUpperLeg/RightHipRigAttachment|CFrame|a|0.10961800813674927,0.435640811920166,-0.010273355059325695,1,0,0,0,1,0,0,0,1
RightUpperLeg/RightHipRigAttachment/OriginalPosition|Value|v|0.10961800813674927,0.435640811920166,-0.010273355059325695
RightUpperLeg/RightFootNoCollision|Part0|i|RightUpperLeg
RightUpperLeg/RightFootNoCollision|Part1|i|RightFoot
)"
R"(RightUpperLeg/RightFootNoCollision|Enabled|b|true
RightUpperLeg/RightUpperLeg|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557251
RightUpperLeg/OriginalSize|Value|v|0.7807660102844238,1.742316484451294,0.8536513447761536
LowerTorso|Size|v|1.6722400188446045,0.6320915222167969,1.0374350547790527
LowerTorso|Massless|b|false
LowerTorso|AudioCanCollide|b|false
LowerTorso|CanCollide|b|true
LowerTorso|CanQuery|b|true
LowerTorso|CanTouch|b|true
LowerTorso|Locked|b|true
LowerTorso|Mass|n|0.7676045298576355
LowerTorso|MeshSize|v|1.6722400188446045,0.6320915222167969,1.0374350547790527
LowerTorso|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168573
LowerTorso|BrickColor|k|125
LowerTorso|CollisionFidelity|e|CollisionFidelity.Box
LowerTorso|Transparency|n|0
LowerTorso/RightLowerLegNoCollision|Part0|i|LowerTorso
LowerTorso/RightLowerLegNoCollision|Part1|i|RightLowerLeg
LowerTorso/RightLowerLegNoCollision|Enabled|b|true
LowerTorso/RightUpperArmNoCollision|Part0|i|LowerTorso
LowerTorso/RightUpperArmNoCollision|Part1|i|RightUpperArm
LowerTorso/RightUpperArmNoCollision|Enabled|b|true
LowerTorso/WaistBackAttachment|CFrame|a|-2.7203931551866845e-08,-0.32817357778549194,0.47987157106399536,1,0,0,0,1,0,0,0,1
LowerTorso/WaistBackAttachment/OriginalPosition|Value|v|-2.7203931551866845e-08,-0.32817357778549194,0.47987157106399536
LowerTorso/OriginalSize|Value|v|1.6722400188446045,0.6320915222167969,1.0374350547790527
LowerTorso/Root|Attachment0|i|HumanoidRootPart/RootRigAttachment
LowerTorso/Root|Attachment1|i|LowerTorso/RootRigAttachment
LowerTorso/Root|Enabled|b|true
LowerTorso/Root|IsKinematic|b|true
LowerTorso/WaistFrontAttachment|CFrame|a|-1.3010576616068192e-08,-0.32817357778549194,-0.5201285481452942,1,0,0,0,1,0,0,0,1
LowerTorso/WaistFrontAttachment/OriginalPosition|Value|v|-1.3010576616068192e-08,-0.32817357778549194,-0.5201285481452942
LowerTorso/LeftLowerLegNoCollision|Part0|i|LowerTorso
LowerTorso/LeftLowerLegNoCollision|Part1|i|LeftLowerLeg
LowerTorso/LeftLowerLegNoCollision|Enabled|b|true
LowerTorso/LowerTorso|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557175
LowerTorso/AvatarPartScaleType|Value|s|Classic
LowerTorso/RightHipRigAttachment|CFrame|a|0.5,-0.32817357778549194,-0.02014760859310627,1,0,0,0,1,0,0,0,1
LowerTorso/RightHipRigAttachment/OriginalPosition|Value|v|0.5,-0.32817357778549194,-0.02014760859310627
LowerTorso/WaistCenterAttachment|CFrame|a|-3.0279159091151087e-07,-0.32817357778549194,-0.020128488540649414,1,0,0,0,1,0,0,0,1
LowerTorso/WaistCenterAttachment/OriginalPosition|Value|v|-3.0279159091151087e-07,-0.32817357778549194,-0.020128488540649414
LowerTorso/LeftUpperArmNoCollision|Part0|i|LowerTorso
LowerTorso/LeftUpperArmNoCollision|Part1|i|LeftUpperArm
LowerTorso/LeftUpperArmNoCollision|Enabled|b|true
LowerTorso/RootRigAttachment|CFrame|a|0,-0.32817357778549194,-0.020128488540649414,1,0,0,0,1,0,0,0,1
LowerTorso/RootRigAttachment/OriginalPosition|Value|v|0,-0.32817357778549194,-0.020128488540649414
LowerTorso/WaistRigAttachment|CFrame|a|4.898552668754944e-17,0.0718235969543457,-0.020128488540649414,1,0,0,0,1,0,0,0,1
LowerTorso/WaistRigAttachment/OriginalPosition|Value|v|4.898552668754944e-17,0.0718235969543457,-0.020128488540649414
LowerTorso/LeftHipRigAttachment|CFrame|a|-0.5,-0.32817357778549194,-0.020128488540649414,1,0,0,0,1,0,0,0,1
LowerTorso/LeftHipRigAttachment/OriginalPosition|Value|v|-0.5,-0.32817357778549194,-0.020128488540649414
LeftUpperLeg|Size|v|0.7807660102844238,1.7423360347747803,0.8535981178283691
LeftUpperLeg|Massless|b|false
LeftUpperLeg|AudioCanCollide|b|false
LeftUpperLeg|CanCollide|b|false
LeftUpperLeg|CanQuery|b|true
LeftUpperLeg|CanTouch|b|true
LeftUpperLeg|Locked|b|true
LeftUpperLeg|Mass|n|0.812838613986969
LeftUpperLeg|MeshSize|v|0.7807660102844238,1.7423170804977417,0.8535981178283691
LeftUpperLeg|MeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=8650168539
LeftUpperLeg|BrickColor|k|125
LeftUpperLeg|CollisionFidelity|e|CollisionFidelity.Box
LeftUpperLeg|Transparency|n|0
LeftUpperLeg/OriginalSize|Value|v|0.7807660102844238,1.7423170804977417,0.8535981178283691
LeftUpperLeg/LeftHipRigAttachment|CFrame|a|-0.10961800813674927,0.43564537167549133,-0.010279178619384766,1,0,0,0,1,0,0,0,1
LeftUpperLeg/LeftHipRigAttachment/OriginalPosition|Value|v|-0.10961800813674927,0.4356406331062317,-0.010279178619384766
LeftUpperLeg/LeftUpperLeg|CageMeshId|s|https://assetdelivery.roblox.com/v1/asset/?id=9543557186
LeftUpperLeg/LeftKneeRigAttachment|CFrame|a|-0.10961800813674927,-0.5228488445281982,-0.010279333218932152,1,0,0,0,1,0,0,0,1
LeftUpperLeg/LeftKneeRigAttachment/OriginalPosition|Value|v|-0.10961800813674927,-0.5228431820869446,-0.010279333218932152
LeftUpperLeg/LeftFootNoCollision|Part0|i|LeftUpperLeg
LeftUpperLeg/LeftFootNoCollision|Part1|i|LeftFoot
LeftUpperLeg/LeftFootNoCollision|Enabled|b|true
LeftUpperLeg/LeftHipBallSocket|Attachment0|i|LowerTorso/LeftHipRigAttachment
LeftUpperLeg/LeftHipBallSocket|Attachment1|i|LeftUpperLeg/LeftHipRigAttachment
LeftUpperLeg/LeftHipBallSocket|Enabled|b|true
LeftUpperLeg/AvatarPartScaleType|Value|s|Classic
LeftUpperLeg/RightUpperLegNoCollision|Part0|i|LeftUpperLeg
LeftUpperLeg/RightUpperLegNoCollision|Part1|i|RightUpperLeg
LeftUpperLeg/RightUpperLegNoCollision|Enabled|b|true
LeftUpperLeg/LeftHip|Attachment0|i|LowerTorso/LeftHipRigAttachment
LeftUpperLeg/LeftHip|Attachment1|i|LeftUpperLeg/LeftHipRigAttachment
LeftUpperLeg/LeftHip|Enabled|b|true
LeftUpperLeg/LeftHip|IsKinematic|b|true
)";

// LeakD Env Logger
struct Held {
    const char* path;
    const char* tree;
};
const Held kDeeper[] = {
    {"Stats/Network/ServerStatsItem/Stats", R"(StatsItem totalBytesSent
StatsItem totalBytesReceived
StatsItem totalPacketsSent
StatsItem totalPacketsReceived
StatsItem totalRxDroppedPackets
StatsItem totalNetStreamBytesSent
StatsItem totalNetStreamBytesReceived
StatsItem totalNetStreamBytesReceivedAndIgnored
StatsItem bytesInSendBuffer
StatsItem netStreamsInSendBuffer
StatsItem totalPacketsLostTx
StatsItem totalBytesLostTx
StatsItem totalPacketsSendBlocked
StatsItem totalBytesSendBlocked
StatsItem flowControlRejectedCount
StatsItem flowControlRejectedBytes
StatsItem oversizedRejectedCount
StatsItem oversizedRejectedBytes
StatsItem packetlossLastSecond
StatsItem packetlossTotal
StatsItem rxCryptoErrBytes
StatsItem rxUnknownErrBytes
StatsItem rxMalformedPackets
StatsItem networkPing
StatsItem congestion
StatsItem txBandwidth
StatsItem packetLoss
StatsItem resendQueue
StatsItem pathMtu
)"},
    {"Stats/Network/ServerStatsItem/Send kBps", R"(StatsItem MtuSize
)"},
    {"Stats/Network/ServerStatsItem/Sent Data Packets", R"(RunningAverageItemInt Size
StatsItem Throttle
StatsItem Queue Size
StatsItem Time In Queue
TotalCountTimeIntervalItem New Items Per Sec
TotalCountTimeIntervalItem Items Sent Per Sec
)"},
    {"Stats/Network/ServerStatsItem/OutPhysicsDetails", R"(TotalCountTimeIntervalItem CFrameOnly
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Mechanism
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Translation
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Rotation
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Velocity
	RunningAverageItemInt Size
)"},
    {"Stats/Network/ServerStatsItem/InPhysicsDetails", R"(TotalCountTimeIntervalItem CFrameOnly
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Mechanism
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Translation
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Rotation
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Velocity
	RunningAverageItemInt Size
)"},
    {"Stats/Network/ServerStatsItem/DataPingDetails", R"(StatsItem LQToS
StatsItem LBcsQ
StatsItem RakPing
StatsItem RRakRecvToAppPop
StatsItem RAppPopToDeserialize
StatsItem RDeserializeToPBQ
StatsItem RQToS
StatsItem RBscQ
StatsItem LRakRecvToAppPop
StatsItem LAppPopToSerialize
StatsItem LDeserializeToProcess
StatsItem EstTotal
StatsItem MeasuredTotal
StatsItem unrelLQToS
StatsItem unrelLBcsQ
StatsItem unrelRakPing
StatsItem unrelRRakRecvToAppPop
StatsItem unrelRAppPopToDeserialize
StatsItem unrelRDeserializeToPBQ
StatsItem unrelRQToS
StatsItem unrelRBscQ
StatsItem unrelLRakRecvToAppPop
StatsItem unrelLAppPopToSerialize
StatsItem unrelLDeserializeToProcess
StatsItem unrelEstTotal
StatsItem unrelMeasuredTotal
)"},
    {"Stats/Network/ServerStatsItem/Send Data Types", R"(TotalCountTimeIntervalItem InstanceNew
	RunningAverageItemInt Size
TotalCountTimeIntervalItem InstanceDelete
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Ping
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Data
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Behavior
	RunningAverageItemInt Size
TotalCountTimeIntervalItem State
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Appearance
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Team
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Video
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Control
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Events
	RunningAverageItemInt Size
TotalCountTimeIntervalItem InstanceDestroy
	RunningAverageItemInt Size
TotalCountTimeIntervalItem PureObjectDelete
	RunningAverageItemInt Size
)"},
    {"Stats/Network/ServerStatsItem/Received Data Types", R"(TotalCountTimeIntervalItem InstanceNew
	RunningAverageItemInt Size
TotalCountTimeIntervalItem InstanceDelete
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Ping
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Data
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Behavior
	RunningAverageItemInt Size
TotalCountTimeIntervalItem State
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Appearance
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Team
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Video
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Control
	RunningAverageItemInt Size
TotalCountTimeIntervalItem Events
	RunningAverageItemInt Size
TotalCountTimeIntervalItem InstanceDestroy
	RunningAverageItemInt Size
TotalCountTimeIntervalItem PureObjectDelete
	RunningAverageItemInt Size
)"},
    {"Stats/Network/ServerStatsItem/Sent Physics Packets", R"(RunningAverageItemInt Size
StatsItem Throttle
StatsItem Smoothed
RunningAverageItemInt Items Per Packet
)"},
    {"Stats/Network/ServerStatsItem/SentTouchPackets", R"(RunningAverageItemInt Size
RunningAverageItemInt WaitingTouches
)"},
    {"Stats/Network/ServerStatsItem/Received Data Packets", R"(StatsItem Queue Size
StatsItem Instance Size
StatsItem Waiting Refs
StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/Received ISR Packets", R"(StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/Received LR Packets", R"(StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/Received Physics Packets", R"(StatsItem Average Lag
StatsItem Average Buffer Seek
StatsItem Max Buffer Seek
StatsItem Wrong Order
StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/Sent ISR Packets", R"(StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/In ISR Physics Details", R"(StatsItem Mechanism
	StatsItem Size
StatsItem CFrameOnly
	StatsItem Size
StatsItem Translation
	StatsItem Size
StatsItem Rotation
	StatsItem Size
StatsItem Velocity
	StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/Out ISR Physics Details", R"(StatsItem Mechanism
	StatsItem Size
StatsItem CFrameOnly
	StatsItem Size
StatsItem Translation
	StatsItem Size
StatsItem Rotation
	StatsItem Size
StatsItem Velocity
	StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/Sent Cluster Packets", R"(RunningAverageItemInt Size
)"},
    {"Stats/Network/ServerStatsItem/Received Cluster Packets", R"(StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/Received Touch Packets", R"(StatsItem Size
)"},
    {"Stats/Network/ServerStatsItem/PropSync", R"(StatsItem ItemCount
StatsItem AckCount
)"},
    {"Stats/Network/ServerStatsItem/Received Stream Data", R"(RunningAverageItemDouble AvgReadTimePerItem
RunningAverageItemDouble AvgInstancesPerItem
RunningAverageItemInt RequestedInstanceAvg
StatsItem PendingRequestCount
StatsItem GCDistance
StatsItem NumRegions
StatsItem CurrentRadius
StatsItem NumReplicationFoci
StatsItem NumPrefetches
StatsItem PlayerPosition
	StatsItem X
	StatsItem Y
	StatsItem Z
StatsItem PlayerRegion
	StatsItem X
	StatsItem Y
	StatsItem Z
StatsItem LastKnownServerStreamCenter
	StatsItem X
	StatsItem Y
	StatsItem Z
)"},
    {"Stats/Network/ServerStatsItem/Lr Data", R"(StatsItem LrBytesRecv
StatsItem LrSegmentsRecv
StatsItem LrEstimatedRawRecv
StatsItem LrEstimatedOptimizedRecv
StatsItem LrActualPreCompressRecv
StatsItem LrActualPostCompressRecv
StatsItem LrAssetsRecv
StatsItem LrAssetsByDeltaRecv
StatsItem LrDeltasRecv
StatsItem LrCancelRecv
StatsItem LrRemoveRecv
StatsItem LrCompleteRecv
StatsItem LrInlineRecv
StatsItem LrIgnoreRecv
StatsItem LrHashFail
StatsItem LrHashCheck
StatsItem LrMemCountRecv
StatsItem LrMemEstBytesRecv
)"},
    {"CoreGui/RobloxGui/ControlFrame", R"(Frame BottomLeftControl
Frame BottomRightControl
Frame TopLeftControl
Frame DialogScriptMessage
)"},
    {"CoreGui/RobloxGui/Modules", R"(ModuleScript AbuseReportMenu
ModuleScript ActionBindingsTab
ModuleScript AggregatedData
ModuleScript ApolloClient
Folder AvatarContextMenu
ModuleScript AvatarEditorPrompts
Folder AvatarGeneration
Folder AvatarMood
ModuleScript BackpackScript
ModuleScript CaptureMaster
ModuleScript CaptureNotification
Folder Captures
ModuleScript ChannelUpdatePrompt
ModuleScript ChatSelector
ModuleScript ChatUtil
ModuleScript Chrome
Folder Common
ModuleScript ConnectionAmpUpsellOnLeave
Folder CoreScriptsRhodiumTest
ModuleScript CoreUtility
Folder DevConsole
ModuleScript DevConsoleMaster
Folder Emote
Folder EmotesMenu
ModuleScript ErrorPrompt
Folder ErrorReporting
ModuleScript ErrorTestSets
Folder ExperienceEvents
Folder Experiment
ModuleScript FTUX
Folder FacialAnimationStreaming
ModuleScript Feedback
Folder Flags
ModuleScript FriendingUtility
ModuleScript GameTranslator
Folder GamepadDisconnect
Folder Groups
ModuleScript InExperienceSideSheet
Folder InGameChat
ModuleScript InGameMenu
ModuleScript InGameMenuConstants
ModuleScript InGameMenuInit
ModuleScript InGameWhatsNew
Folder InspectAndBuy
Folder Interfaces
ModuleScript KeyboardUINavigation
ModuleScript LuobuWarningToast
ModuleScript NetworkPauseNotification
ModuleScript NewChat
ModuleScript PlayerFeedback
Folder PlayerList
ModuleScript PlayerPermissionsModule
ModuleScript PlayingSounds
ModuleScript PromptAgeCheckHandler
ModuleScript PromptCreator
Folder ProximityPromptsTests
ModuleScript PublishAssetPrompt
Folder SelfView
ModuleScript SelfieView
Folder Server
Folder ServerDrivenUi
Folder Settings
Folder Shell
ModuleScript Shimmer
ModuleScript SocialUtil
ModuleScript SpawnEffectTooltip
Folder Stats
ModuleScript StyleWidgets
ModuleScript TenFootInterface
Folder TestHelpers
ModuleScript TopBar
Folder Tracker
ModuleScript TrustAndSafety
Folder UIManager
Folder VR
Folder VoiceChat
Folder VoiceChatPrompt
ModuleScript Watermark
ModuleScript isNewInGameMenuEnabled
ModuleScript isNewTiltIconEnabled
ModuleScript shouldSaveScreenshotToAlbum
)"},
    {"CoreGui/RobloxGui/Sounds", R"(Sound VolumeChangeSound
Sound VolumeChangeSound
)"},
    {"CoreGui/RobloxGui/PopupFrame", R"(TextButton PopupAcceptButton
TextButton PopupDeclineButton
TextButton PopupOKButton
TextLabel PopupText
)"},
    {"CoreGui/RobloxGui/ErrorPrompt", R"(UIListLayout PromptLayout
UIScale PromptScale
Frame TitleFrame
Frame SplitLine
Frame MessageArea
)"},
    {"CoreGui/RobloxGui/Backpack", R"(Frame Hotbar
Frame Inventory
Frame GamepadHintsFrame
)"},
    {"CoreGui/RobloxGui/ErrorPrompt#2", R"(UIListLayout PromptLayout
UIScale PromptScale
Frame TitleFrame
Frame SplitLine
Frame MessageArea
)"},
    {"CoreGui/RobloxGui/ScreenGui", R"(StyleLink StyleSheet
Frame FoundationCursorContainer
)"},
    {"CoreGui/RobloxGui/PromptDialog", R"(Frame ContainerFrame
)"},
    {"CoreGui/RobloxGui/AvatarContextMenu", R"(ImageButton Menu
)"},
    {"CoreGui/RobloxGui/VehicleHudFrame", R"(Frame SpeedBarClippingFrame
ImageLabel HudBG
ImageLabel SpeedBG
TextLabel SpeedLabel
TextLabel SpeedText
)"},
    {"CoreGui/RobloxGui/CapturesCoreUI", R"(StyleLink StyleSheet
Frame ToastsFrame
Frame CaptureControlsView
Frame FoundationCursorContainer
)"},
    {"CoreGui/RobloxGui/ScreenshotHudFrame", R"(Frame ScreenshotHudContent
Frame FlashOverlay
)"},
    {"CoreGui/RobloxGui/SettingsClippingShield", R"(CanvasGroup CanvasGroup
ImageButton SettingsShield
ImageButton DarkenBackground
Folder InExperienceMenuReact
)"},
    {"CoreGui/RobloxGui/EventsInExperienceRoot", R"(StyleLink StyleSheet
Frame CursorContainer
Folder OnRootedListener
Frame FoundationCursorContainer
)"},
    {"CoreGui/RobloxGui/FoundationCursorContainer", R"(Frame 0 8 5 3 Color
Frame 0 0 3 3 Color
Frame 0 8 3 3 Color
)"},
    {"CoreGui/RobloxGui/SelfieConsentRoot", R"(StyleLink StyleSheet
Frame CursorContainer
Folder OnRootedListener
Frame FoundationCursorContainer
)"},
    {"CoreGui/RobloxGui/SelfieQRRoot", R"(StyleLink StyleSheet
Frame CursorContainer
Folder OnRootedListener
Frame FoundationCursorContainer
)"},
    {"CoreGui/RobloxGui/DropDownFullscreenFrame", R"(ImageLabel DropDownSelectionFrame
)"},
    {"CoreGui/RobloxGui/DropDownFullscreenFrame#2", R"(ImageLabel DropDownSelectionFrame
)"},
    {"CoreGui/RobloxGui/EmotesMenu", R"(StyleLink StyleSheet
Frame Children
Frame FoundationCursorContainer
)"},
    {"CoreGui/RobloxGui/DropDownFullscreenFrame#3", R"(ImageLabel DropDownSelectionFrame
)"},
};

// by LeakD
InstanceRef step(const InstanceRef& parent, std::string_view segment) {
    int wanted = 1;
    if (size_t hash = segment.rfind('#'); hash != std::string_view::npos && hash + 1 < segment.size() &&
                                          segment.find_first_not_of("0123456789", hash + 1) == std::string_view::npos) {
        wanted = std::atoi(std::string(segment.substr(hash + 1)).c_str());
        segment = segment.substr(0, hash);
    }
    for (const InstanceRef& child : parent->children)
        if (child->name == segment && --wanted == 0)
            return child;
    return nullptr;
}

InstanceRef find(InstanceRef at, std::string_view path) {
    while (at && !path.empty()) {
        std::string_view segment = path.substr(0, path.find('/'));
        path.remove_prefix(std::min(path.size(), segment.size() + 1));
        at = step(at, segment);
    }
    return at;
}

std::vector<float> numbers(std::string_view text) {
    std::vector<float> out;
    std::string copy(text);
    for (const char* p = copy.c_str(); *p;) {
        char* end = nullptr;
        float v = std::strtof(p, &end);
        if (end == p)
            break;
        out.push_back(v);
        p = *end == ',' ? end + 1 : end;
    }
    out.resize(12);
    return out;
}

CFrame attachmentFrame(const std::vector<float>& n) {
    CFrame cf;
    cf.position = {n[0], n[1], n[2]};
    std::copy(n.begin() + 3, n.end(), cf.r.begin());
    return cf;
}

Variant valueOf(const InstanceRef& model, char kind, std::string_view text) {
    switch (kind) {
    case 'b': return text == "true";
    case 'n': return std::strtod(std::string(text).c_str(), nullptr);
    case 's': return std::string(text);
    case 'v': {
        std::vector<float> n = numbers(text);
        return Vector3{n[0], n[1], n[2]};
    }
    case 'c': {
        std::vector<float> n = numbers(text);
        return Color3{n[0] / 255.0f, n[1] / 255.0f, n[2] / 255.0f};
    }
    case 'e': {
        std::string enumName(text.substr(0, text.find('.')));
        return enumValue(enumName.c_str(), std::string(text.substr(enumName.size() + 1)).c_str());
    }
    case 'k': return BrickColor{uint16_t(std::atoi(std::string(text).c_str()))};
    case 'i': return find(model, text);
    case 'a': return attachmentFrame(numbers(text));
    default: return {};
    }
}

// Discord: prostone_hel - leakd.fr
}

namespace {

struct CharacterValue {
    std::string_view path;
    bool again;
    std::string property;
    char kind;
    std::string_view text;
    Variant value;
};

const std::vector<CharacterValue>& characterValues() {
    static const std::vector<CharacterValue> all = [] {
        std::vector<CharacterValue> out;
        std::string_view table = kCharacterValues, before;
        while (!table.empty()) {
            std::string_view line = table.substr(0, table.find('\n'));
            table.remove_prefix(std::min(table.size(), line.size() + 1));
            auto field = [&] {
                std::string_view part = line.substr(0, line.find('|'));
                line.remove_prefix(std::min(line.size(), part.size() + 1));
                return part;
            };
            const std::string_view path = field(), property = field(), kind = field();
            if (kind.empty())
                continue;
            out.push_back({path, !out.empty() && path == before, std::string(property), kind[0], line, kind[0] == 'i' ? Variant() : valueOf(nullptr, kind[0], line)});
            before = path;
        }
        return out;
    }();
    return all;
}

}

void applyClientCharacter(const InstanceRef& model) {
    InstanceRef target;
    for (const CharacterValue& v : characterValues()) {
        if (!v.again)
            target = find(model, v.path);
        if (target)
            target->properties[v.property] = v.kind == 'i' ? valueOf(model, v.kind, v.text) : v.value;
    }
    InstanceRef head = find(model, "Head");
    for (const InstanceRef& accessory : model->children) {
        InstanceRef handle = accessory->isA("Accessory") ? find(accessory, "Handle") : nullptr;
        InstanceRef constraint = handle ? handle->findFirstChildOfClass("RigidConstraint") : nullptr;
        if (!constraint || !head)
            continue;
        InstanceRef own = link(*constraint, "Attachment0"), on = link(*constraint, "Attachment1");
        if (own && on)
            handle->properties["CFrame"] = dt::math::compose(dt::math::compose(partCFrame(*head), cframeOf(*on, "CFrame")),
                dt::math::inverse(cframeOf(*own, "CFrame")));
    }
}

// by LeakD - leakd.fr
void buildClientDeeper(Env& env) {
    for (const Held& held : kDeeper)
        if (InstanceRef parent = find(env.game, held.path))
            buildTree(env, parent, held.tree);
}

}
