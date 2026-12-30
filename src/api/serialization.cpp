// LeakD Env Logger - by Prostone - leakd.fr
#include "api/serialization.h"

#include "api/api_tables.h"

#include <unordered_set>

namespace rbx::api {
namespace {

using Members = std::unordered_set<const Member*>;

}

bool isSaved(const Member& property) {
    static const Members unsaved(tables::unsaved, tables::unsaved + tables::unsavedCount);
    return property.kind == MemberKind::Property && !unsaved.count(&property);
}

bool isLoaded(const Member& property) {
    static const Members unloaded(tables::unloaded, tables::unloaded + tables::unloadedCount);
    return property.kind == MemberKind::Property && !unloaded.count(&property);
}

}
