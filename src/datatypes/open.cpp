// LeakD Env Logger - by Prostone - leakd.fr
#include "datatypes/curve_types.h"
#include "datatypes/internal.h"

namespace rbx::dt {

void open(lua_State* L) {
    int env = lua_absindex(L, -1);
    openCharges(L);
    openEnums(L, env);
    openVector3(L, env);
    openVector2(L, env);
    openCFrame(L, env);
    openColor3(L, env);
    openUDim(L, env);
    openSequences(L, env);
    openFont(L, env);
    openSpatial(L, env);
    openBrickColor(L, env);
    openTime(L, env);
    openRandom(L, env);
    openParams(L, env);
    openMisc(L, env);
    openCurveTypes(L, env);
    openSharedTable(L, env);
}

}
