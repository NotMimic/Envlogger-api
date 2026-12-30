// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
#pragma once

// Precompiled header of Luau.BytecodeGraph (CMake option LUAU_PCH). Sources still include what they use.
#include "Luau/BytecodeBuilder.h"
#include "Luau/BytecodeGraph.h"
#include "Luau/BytecodeUtils.h"
#include "Luau/InsertionOrderedMap.h"
#include "Luau/VecDeque.h"

#include <algorithm>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

#include <math.h>
