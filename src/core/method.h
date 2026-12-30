// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "api/api_db.h"
#include "core/log.h"

namespace rbx::log {

inline bool calledAsMethod(const Event& e) {
    if (e.receiver.type != Value::Type::Nil || e.args.empty() || e.args[0].type != Value::Type::Instance || e.target.empty())
        return false;
    const api::Class* cls = api::findClass(e.args[0].str);
    const api::Member* member = cls ? cls->findMember(e.target) : nullptr;
    if (member && member->kind == api::MemberKind::Function)
        return true;
    return e.args[0].str == "DataModel" &&
           (e.target == "HttpGet" || e.target == "HttpPost" || e.target == "HttpGetAsync" || e.target == "HttpPostAsync" ||
               e.target == "GetObjects");
}

}
