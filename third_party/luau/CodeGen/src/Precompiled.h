// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
// Precompiled header of Luau.CodeGen: the headers most of its files need. The sources still include what they use, so they
// also compile without it (LUAU_PCH=OFF).
#pragma once

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "Luau/AssemblyBuilderA64.h"
#include "Luau/AssemblyBuilderX64.h"
#include "Luau/IrBuilder.h"
#include "Luau/IrData.h"
#include "Luau/IrDump.h"
#include "Luau/IrUtils.h"
#include "Luau/IrRegAllocX64.h"
#include "Luau/LoweringStats.h"
#include "Luau/SharedCodeAllocator.h"

#include "NativeState.h"

#include "lobject.h"
#include "lstate.h"
