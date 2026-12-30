// LeakD Env Logger - by Prostone - leakd.fr
#pragma once

namespace rbx::exec::instances {

struct GameModule {
    const char* path;
    const char* parent;
    const char* source;
};
inline constexpr GameModule kGameModules[] = {
    {"PlayerModule.CameraModule.BaseCamera", nullptr, R"lua(local M, signal = ...
function M.CalculateNewLookCFrameFromArg(a, b, c) end
function M.CalculateNewLookVectorFromArg(a, b, c) end
function M.CalculateNewLookVectorVRFromArg(a, b) end
function M.Cleanup(a) end
function M.Enable(a, b) end
function M.EnterFirstPerson(a) end
function M.GamepadZoomPress(a) end
function M.GetBodyPartToFollow(a, b, c) end
function M.GetCameraHeight(a) end
function M.GetCameraLookVector(a) end
function M.GetCameraMovementMode(a) end
function M.GetCameraToSubjectDistance(a) end
function M.GetCameraType(a) end
function M.GetEnabled(a) end
function M.GetHumanoid(a) end
function M.GetHumanoidPartToFollow(a, b, c) end
function M.GetHumanoidRootPart(a) end
function M.GetIsMouseLocked(a) end
function M.GetMeasuredDistanceToFocus(a) end
function M.GetModuleName(a) end
function M.GetMouseLockOffset(a) end
function M.GetSubjectCFrame(a) end
function M.GetSubjectPosition(a) end
function M.GetSubjectRotVelocity(a) end
function M.GetSubjectVelocity(a) end
function M.InFirstPerson(a) end
function M.InputTranslationToCameraAngleChange(a, b, c) end
function M.IsInFirstPerson(a) end
function M.LeaveFirstPerson(a) end
function M.OnCharacterAdded(a, b) end
function M.OnCurrentCameraChanged(a) end
function M.OnEnabledChanged(a) end
function M.OnNewCameraSubject(a) end
function M.OnPlayerCameraPropertyChange(a) end
function M.SetCameraMovementMode(a, b) end
function M.SetCameraToSubjectDistance(a, b) end
function M.SetCameraType(a, b) end
function M.SetIsMouseLocked(a, b) end
function M.SetMouseLockOffset(a, b) end
function M.StepZoom(a) end
function M.Update(a, b) end
function M.UpdateForDistancePropertyChange(a) end
function M.UpdateMouseBehavior(a) end
M.__index = M
function M._setUpConfigurations(a) end
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.BaseOcclusion", nullptr, R"lua(local M, signal = ...
function M.CharacterAdded(a, b, c) end
function M.CharacterRemoving(a, b, c) end
function M.Enable(a, b) end
function M.GetOcclusionMode(a) end
function M.OnCameraSubjectChanged(a, b) end
function M.Update(a, b, c, d) end
M.__index = M
function M.new() end
setmetatable(M, { __call = function(_, ...) return setmetatable({}, M) end })
return M)lua"},
    {"PlayerModule.CameraModule.CameraInput", nullptr, R"lua(local M, signal = ...
function M.disableCameraToggleInput() end
function M.enableCameraToggleInput() end
M.gamepadReset = signal()
M.gamepadZoomPress = signal()
function M.getHoldPan() end
function M.getInputEnabled() end
function M.getPanning() end
function M.getRotation(a, b) end
function M.getRotationActivated() end
function M.getTogglePan() end
function M.getZoomDelta() end
function M.resetInputForFrameEnd() end
function M.setInputEnabled(a) end
function M.setTogglePan(a) end
return M)lua"},
    {"PlayerModule.CameraModule.CameraToggleStateController", nullptr, R"lua(return function(a) end)lua"},
    {"PlayerModule.CameraModule.CameraUI", nullptr, R"lua(local M, signal = ...
function M.setCameraModeToastEnabled(a) end
function M.setCameraModeToastOpen(a) end
return M)lua"},
    {"PlayerModule.CameraModule.CameraUtils", nullptr, R"lua(local M, signal = ...
function M.ConvertCameraModeEnumToStandard(a) end
function M.GamepadLinearToCurve(a) end
function M.GetAngleBetweenXZVectors(a, b) end
function M.IsFinite(a) end
function M.IsFiniteVector3(a) end
function M.RotateVectorByAngleAndRound(a, b, c) end
function M.Round(a, b) end
M.Spring = {}
function M.getLooseBoundingSphere(a) end
function M.map(a, b, c, d, e) end
function M.mapClamp(a, b, c, d, e) end
function M.restoreMouseBehavior() end
function M.restoreMouseIcon() end
function M.restoreRotationType() end
function M.sanitizeAngle(a) end
function M.setMouseBehaviorOverride(a) end
function M.setMouseIconOverride(a) end
function M.setRotationTypeOverride(a) end
return M)lua"},
    {"PlayerModule.CameraModule.ClassicCamera", "PlayerModule.CameraModule.BaseCamera", R"lua(local M, signal = ...
function M.GetCameraToggleOffset(a, b) end
function M.SetCameraMovementMode(a, b) end
function M.Update(a, b) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.Invisicam", "PlayerModule.CameraModule.BaseOcclusion", R"lua(local M, signal = ...
function M.CharacterAdded(a, b, c) end
function M.CharacterOutlineBehavior(a, b) end
function M.CheckTorsoReference(a) end
function M.CircleBehavior(a, b) end
function M.Cleanup(a) end
function M.CornerBehavior(a, b) end
function M.Enable(a, b) end
function M.GetObscuredParts(a) end
function M.GetOcclusionMode(a) end
function M.LimbBehavior(a, b) end
function M.LimbMoveBehavior(a, b) end
function M.MoveBehavior(a, b) end
function M.SetMode(a, b) end
function M.SmartCircleBehavior(a, b) end
function M.Update(a, b, c, d) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.LegacyCamera", "PlayerModule.CameraModule.BaseCamera", R"lua(local M, signal = ...
function M.GetModuleName(a) end
function M.SetCameraToSubjectDistance(a, b) end
function M.Update(a, b) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.MouseLockController", nullptr, R"lua(local M, signal = ...
function M.BindContextActions(a) end
function M.DoMouseLockSwitch(a, b, c, d) end
function M.EnableMouseLock(a, b) end
function M.GetBindableToggleEvent(a) end
function M.GetIsMouseLocked(a) end
function M.GetMouseLockOffset(a) end
function M.IsMouseLocked(a) end
function M.OnBoundKeysObjectChanged(a, b) end
function M.OnMouseLockToggled(a) end
function M.UnbindContextActions(a) end
function M.UpdateMouseLockAvailability(a) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.OrbitalCamera", "PlayerModule.CameraModule.BaseCamera", R"lua(local M, signal = ...
function M.CalculateNewLookVector(a, b, c) end
function M.GetCameraToSubjectDistance(a) end
function M.GetModuleName(a) end
function M.LoadNumberValueParameters(a) end
function M.LoadOrCreateNumberValueParameter(a, b, c, d) end
function M.SetAndBoundsCheckAzimuthValues(a) end
function M.SetAndBoundsCheckDistanceValues(a) end
function M.SetAndBoundsCheckElevationValues(a) end
function M.SetCameraToSubjectDistance(a, b) end
function M.SetInitialOrientation(a, b) end
function M.Update(a, b) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.Poppercam", "PlayerModule.CameraModule.BaseOcclusion", R"lua(local M, signal = ...
function M.CharacterAdded(a, b, c) end
function M.CharacterRemoving(a, b, c) end
function M.Enable(a, b) end
function M.GetOcclusionMode(a) end
function M.OnCameraSubjectChanged(a, b) end
function M.Update(a, b, c, d, e) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.TransparencyController", nullptr, R"lua(local M, signal = ...
function M.CachePartsRecursive(a, b) end
function M.Enable(a, b) end
function M.HasToolAncestor(a, b) end
function M.IsValidPartToModify(a, b) end
function M.SetSubject(a, b) end
function M.SetupTransparency(a, b) end
function M.TeardownTransparency(a) end
function M.Update(a, b) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.VRBaseCamera", "PlayerModule.CameraModule.BaseCamera", R"lua(local M, signal = ...
function M.GamepadReset(a) end
function M.GamepadZoomPress(a) end
function M.GetCameraHeight(a) end
function M.GetModuleName(a) end
function M.GetSubjectCFrame(a) end
function M.GetSubjectPosition(a) end
function M.GetVRFocus(a, b, c) end
function M.HandleSubjectDistance(a, b) end
function M.OnCurrentCameraChanged(a) end
function M.OnEnabledChanged(a) end
function M.OnHeadScaleChanged(a) end
function M.Reset(a) end
function M.ResetZoom(a) end
function M.StartFadeFromBlack(a) end
function M.StartVREdgeBlur(a, b, c) end
function M.UpdateEdgeBlur(a, b, c) end
function M.UpdateFadeFromBlack(a, b) end
M.__index = M
function M.getRotation(a, b) end
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.VRCamera", "PlayerModule.CameraModule.VRBaseCamera", R"lua(local M, signal = ...
function M.GetAvatarFeetWorldYValue(a) end
function M.LeaveFirstPerson(a) end
function M.OnEnabledChanged(a) end
function M.Reset(a) end
function M.Update(a, b) end
function M.UpdateFirstPersonTransform(a, b, c, d, e, f) end
function M.UpdateImmersionCamera(a, b, c, d, e, f) end
function M.UpdateThirdPersonComfortTransform(a, b, c, d, e, f) end
function M.UpdateThirdPersonFollowTransform(a, b, c, d, e, f) end
M.__index = M
function M.new() end
function M.updateImmersionAutoRotate(a) end
return M)lua"},
    {"PlayerModule.CameraModule.VRCameraTeleportDetector", nullptr, R"lua(local M, signal = ...
M.DEBOUNCE_SECONDS = 0.25
M.JUMP_STUDS = 4
M.SETTLED_STUDS = 1
function M.shouldRecenter(a, b, c, d) end
return M)lua"},
    {"PlayerModule.CameraModule.VRVehicleCamera", "PlayerModule.CameraModule.VRBaseCamera", R"lua(local M, signal = ...
function M.Reset(a) end
function M.Update(a) end
M.__index = M
function M._getFirstPersonLocalOffset(a, b) end
function M._getThirdPersonLocalOffset(a) end
function M._updateStepRotation(a, b) end
function M._vrOccludeVignette(a, b, c, d) end
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.VehicleCamera", "PlayerModule.CameraModule.BaseCamera", R"lua(local M, signal = ...
function M.ApplyVRTransform(a) end
function M.Reset(a) end
function M.Update(a) end
function M._GetFirstPersonLocalOffset(a, b) end
function M._GetThirdPersonLocalOffset(a) end
function M._StepRotation(a, b, c) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.CameraModule.VehicleCamera.VehicleCameraConfig", nullptr, R"lua(local M, signal = ...
M.autocorrectDelay = 1
M.autocorrectMaxCarSpeed = 32
M.autocorrectMinCarSpeed = 16
M.autocorrectResponse = 0.5
M.cutoffMaxAngularVelPitch = 60
M.cutoffMaxAngularVelYaw = 180
M.cutoffMinAngularVelPitch = 15
M.cutoffMinAngularVelYaw = 60
M.firstPersonResponseMul = 10
M.pitchBaseAngle = 18
M.pitchDeadzoneAngle = 12
M.pitchReponseDampingRising = 1
M.pitchResponseDampingFalling = 3
M.pitchStiffness = 0.5
M.verticalCenterOffset = 0.33
M.yawReponseDampingRising = 1
M.yawResponseDampingFalling = 3
M.yawStiffness = 2.5
return M)lua"},
    {"PlayerModule.CameraModule.VehicleCamera.VehicleCameraCore", nullptr, R"lua(local M, signal = ...
M.__index = M
function M.new(a) end
function M.setTransform(a, b) end
function M.step(a, b, c, d, e) end
return M)lua"},
    {"PlayerModule.CameraModule.ZoomController", nullptr, R"lua(local M, signal = ...
function M.GetZoomRadius() end
function M.ReleaseSpring() end
function M.SetZoomParameters(a, b) end
function M.Update(a, b, c) end
return M)lua"},
    {"PlayerModule.CameraModule.ZoomController.Popper", nullptr, R"lua(return function(a, b, c) end)lua"},
    {"PlayerModule.CommonUtils.CameraWrapper", nullptr, R"lua(local M, signal = ...
function M.Connect(a, b, c) end
function M.Disable(a) end
function M.Disconnect(a, b) end
function M.Enable(a) end
M.__index = M
function M._connectCallbacks(a) end
function M.getCamera(a) end
function M.new() end
return M)lua"},
    {"PlayerModule.CommonUtils.CharacterUtil", nullptr, R"lua(local M, signal = ...
M._boundEvents = {}
M._connectionUtil = {}
function M._getOrCreateBoundEvent(a) end
function M.getCharacter() end
function M.getChild(a, b) end
function M.getLocalPlayer() end
function M.onCharacter(a) end
function M.onChild(a, b, c) end
function M.onLocalPlayer(a) end
return M)lua"},
    {"PlayerModule.CommonUtils.ConnectionUtil", nullptr, R"lua(local M, signal = ...
M.__index = M
function M.disconnect(a, b) end
function M.disconnectAll(a) end
function M.new() end
function M.trackBoundFunction(a, b, c) end
function M.trackConnection(a, b, c) end
return M)lua"},
    {"PlayerModule.CommonUtils.FlagUtil", nullptr, R"lua(local M, signal = ...
function M.getUserFlag(a) end
return M)lua"},
    {"PlayerModule.ControlModule.AvatarAbilitiesInterface", nullptr, R"lua(local M, signal = ...
function M.GetEnabledChangedSignal() end
function M.isEnabled() end
return M)lua"},
    {"PlayerModule.ControlModule.BaseCharacterController", nullptr, R"lua(local M, signal = ...
function M.Enable(a, b) end
function M.GetIsJumping(a) end
function M.GetMoveVector(a) end
function M.IsMoveVectorCameraRelative(a) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.ControlModule.ClickToMoveController", "PlayerModule.ControlModule.Keyboard", R"lua(local M, signal = ...
function M.CleanupPath(a) end
function M.DisconnectEvents(a) end
function M.Enable(a, b, c, d) end
function M.GetAgentSizeIncreaseFactor(a) end
function M.GetEndWaypointTexture(a) end
function M.GetFailureAnimationEnabled(a) end
function M.GetIgnoredPartsTag(a) end
function M.GetShowPath(a) end
function M.GetUnreachableWaypointTimeout(a) end
function M.GetUseDirectPath(a) end
function M.GetUserJumpEnabled(a) end
function M.GetWaypointRadius(a) end
function M.GetWaypointTexture(a) end
function M.GetWaypointsAlwaysOnTop(a) end
function M.MoveTo(a, b, c, d) end
function M.OnCharacterAdded(a, b) end
function M.OnPreferredInputChanged(a) end
function M.OnRenderStepped(a, b) end
function M.OnTouchBegan(a, b, c) end
function M.OnTouchChanged(a, b, c) end
function M.OnTouchEnded(a, b, c) end
function M.SetAgentSizeIncreaseFactor(a, b) end
function M.SetEndWaypointTexture(a, b) end
function M.SetFailureAnimationEnabled(a, b) end
function M.SetIgnoredPartsTag(a, b) end
function M.SetShowPath(a, b) end
function M.SetUnreachableWaypointTimeout(a, b) end
function M.SetUseDirectPath(a, b) end
function M.SetUserJumpEnabled(a, b) end
function M.SetWaypointRadius(a, b) end
function M.SetWaypointTexture(a, b) end
function M.SetWaypointsAlwaysOnTop(a, b) end
function M.Start(a) end
function M.Stop(a) end
function M.UpdateJump(a) end
function M.UpdateMovement(a, b) end
M.__index = M
function M.new(a) end
return M)lua"},
    {"PlayerModule.ControlModule.ClickToMoveDisplay", nullptr, R"lua(local M, signal = ...
function M.CancelFailureAnimation() end
function M.CreateEndWaypoint(a) end
function M.CreatePathDisplay(a, b) end
function M.DisplayFailureWaypoint(a) end
function M.GetEndWaypointTexture() end
function M.GetWaypointRadius() end
function M.GetWaypointTexture() end
function M.GetWaypointsAlwaysOnTop() end
function M.PlayFailureAnimation() end
function M.SetEndWaypointTexture(a) end
function M.SetWaypointRadius(a) end
function M.SetWaypointTexture(a) end
function M.SetWaypointsAlwaysOnTop(a) end
return M)lua"},
    {"PlayerModule.ControlModule.DynamicThumbstick", "PlayerModule.ControlModule.BaseCharacterController", R"lua(local M, signal = ...
function M.BindContextActions(a) end
function M.Create(a, b) end
function M.DoFadeInBackground(a) end
function M.DoMove(a, b) end
function M.Enable(a, b, c) end
function M.FadeThumbstick(a, b) end
function M.FadeThumbstickFrame(a, b, c) end
function M.GetIsJumping(a) end
function M.InputInFrame(a, b) end
function M.LayoutMiddleImages(a, b, c) end
function M.MoveStick(a, b) end
function M.OnInputEnded(a) end
function M.UnbindContextActions(a) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.ControlModule.Gamepad", "PlayerModule.ControlModule.BaseCharacterController", R"lua(local M, signal = ...
function M.BindContextActions(a) end
function M.ConnectGamepadConnectionListeners(a) end
function M.DisconnectGamepadConnectionListeners(a) end
function M.Enable(a, b) end
function M.GetHighestPriorityGamepad(a) end
function M.OnCurrentGamepadDisconnected(a) end
function M.OnNewGamepadConnected(a) end
function M.UnbindContextActions(a) end
function M.UpdateMovement(a) end
M.__index = M
function M.new(a) end
return M)lua"},
    {"PlayerModule.ControlModule.Keyboard", "PlayerModule.ControlModule.BaseCharacterController", R"lua(local M, signal = ...
function M.BindContextActions(a) end
function M.ConnectFocusEventListeners(a) end
function M.Enable(a, b) end
function M.UpdateJump(a) end
function M.UpdateMovement(a, b) end
M.__index = M
function M.new(a) end
return M)lua"},
    {"PlayerModule.ControlModule.TouchJump", "PlayerModule.ControlModule.BaseCharacterController", R"lua(local M, signal = ...
function M.Create(a) end
function M.Enable(a, b, c) end
function M.EnableButton(a, b) end
function M.UpdateEnabled(a) end
M.__index = M
function M._reset(a) end
function M._setupConfigurations(a) end
function M.new() end
return M)lua"},
    {"PlayerModule.ControlModule.TouchThumbstick", "PlayerModule.ControlModule.BaseCharacterController", R"lua(local M, signal = ...
function M.Create(a, b) end
function M.Enable(a, b, c) end
function M.OnInputEnded(a) end
M.__index = M
function M.new() end
return M)lua"},
    {"PlayerModule.ControlModule.VehicleController", nullptr, R"lua(local M, signal = ...
function M.BindContextActions(a) end
function M.ComputeSteer(a, b) end
function M.ComputeThrottle(a, b) end
function M.Enable(a, b, c) end
function M.OnSteerLeft(a, b, c, d) end
function M.OnSteerRight(a, b, c, d) end
function M.OnThrottleAccel(a, b, c, d) end
function M.OnThrottleDeccel(a, b, c, d) end
function M.SetupAutoPilot(a) end
function M.Update(a, b, c, d) end
M.__index = M
function M.new(a) end
return M)lua"},
    {"RbxCharacterSounds.AtomicBinding", nullptr, R"lua(local M, signal = ...
M.__index = M
function M._startBoundFn(a, b, c) end
function M._stopBoundFn(a, b) end
function M.bindRoot(a, b) end
function M.destroy(a) end
function M.new(a, b) end
function M.unbindRoot(a, b) end
return M)lua"},
};

// LeakD Env Logger
}
