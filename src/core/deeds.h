// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "core/log.h"
#include "core/repeats.h"

#include <string>
#include <string_view>

namespace rbx::log::repeats {

inline bool uiClass(std::string_view name) {
    if (name.starts_with("UI"))
        return true;
    for (std::string_view one : {"Frame", "TextLabel", "TextButton", "TextBox", "ImageLabel", "ImageButton", "ScrollingFrame", "CanvasGroup", "ViewportFrame", "VideoFrame", "VideoDisplay",
             "Path2D", "ScreenGui", "BillboardGui", "SurfaceGui", "Tween"})
        if (name == one)
            return true;
    return false;
}

inline bool counts(const Event& e) {
    const std::string& on = e.receiver.str;
    if (on == "GetTextBoundsParams" || (e.target == "Instance.new" && !e.args.empty() && e.args[0].str == "GetTextBoundsParams"))
        return false;
    switch (e.kind) {
    case Kind::Output:
    case Kind::Error:
    case Kind::Http:
    case Kind::Hook: return true;
    case Kind::Load: return !e.failed;
    case Kind::Set: return !(e.receiver.type == Value::Type::Instance && uiClass(on));
    case Kind::Connect:
        for (std::string_view own : {".Move", ".Button1Up", ".InputChanged", ".InputEnded", ".Destroying"})
            if (e.receiver.text.ends_with(own))
                return false;
        return e.receiver.text.find("[\"Changed:") == std::string::npos && e.receiver.text.find("Gui") == std::string::npos && !e.receiver.text.starts_with("Frame") && !e.receiver.text.starts_with("Text") &&
                               !e.receiver.text.starts_with("Image") && !e.receiver.text.starts_with("InputObject") && !e.receiver.text.starts_with("Tween");
    case Kind::Call:
        if (e.receiver.type == Value::Type::Instance && (uiClass(on) || on == "TweenService" || on == "UserInputService" || on == "RunService" || on == "GuiService"))
            return false;
        if (e.receiver.type == Value::Type::Signal || e.receiver.type == Value::Type::Userdata || on == "RBXScriptConnection")
            return false;
        if (onlyLooks(e.member) || onlyAsks(e.target) || looked("CALL " + e.target + "(").size())
            return false;
        if (e.target == "Instance.new" || e.member == "Clone")
            return e.results.empty() || !uiClass(e.results[0].str);
        if (e.target == "wait" || e.target == "Drawing.new" || e.target.starts_with("task.") || e.target.starts_with("Tween") || e.target.starts_with("RBXScriptConnection"))
            return false;
        return e.target.find("Http") == std::string::npos && e.target.find("request") == std::string::npos;
    default: return false;
    }
}

// by Prostone
inline bool asks(std::string_view method) {
    for (std::string_view one : {"GetFocusedTextBox", "IsKeyDown", "IsMouseButtonPressed", "GetKeysPressed", "GetMouseButtonsPressed", "GetLastInputType", "GetGuiInset"})
        if (method == one)
            return true;
    return onlyLooks(method);
}

inline bool idles(const Event& e, std::string_view rest) {
    if (!e.synthetic || e.game || e.failed)
        return false;
    if ((e.kind == Kind::Call || e.kind == Kind::Return) && (rest.find(":GetTextBoundsAsync") != std::string_view::npos || rest.find(":GetTextSize") != std::string_view::npos))
        return true;
    switch (e.kind) {
    case Kind::Get:
    case Kind::Disconnect: return true;
    case Kind::Return: return !tells(rest);
    case Kind::Connect: return !counts(e);
    case Kind::Call:
        if (e.receiver.type == Value::Type::Instance && uiClass(e.receiver.str) && (e.member == "Destroy" || e.member == "Remove"))
            return false;
        return !counts(e) && !tells(rest);
    case Kind::Set: return e.receiver.str == "GetTextBoundsParams";
    default: return false;
    }
}

}
