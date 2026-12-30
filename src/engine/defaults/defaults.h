// LeakD Env Logger - by Prostone - leakd.fr
#pragma once
#include "api/api_db.h"
#include "core/types.h"
#include <string_view>

namespace rbx {

const Variant* probedDefault(const api::Class& cls, std::string_view property);

}
