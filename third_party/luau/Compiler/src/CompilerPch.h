// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
#pragma once

// Precompiled header of Luau.Compiler (CMake option LUAU_PCH). Sources still include what they use.
#include "Luau/Ast.h"
#include "Luau/Bytecode.h"
#include "Luau/BytecodeBuilder.h"
#include "Luau/Compiler.h"
#include "Luau/InsertionOrderedMap.h"
#include "Luau/Lexer.h"
#include "Luau/Parser.h"
#include "Luau/SmallVector.h"
#include "Luau/StringUtils.h"
#include "Luau/TimeTrace.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <limits>
#include <vector>

#include <math.h>
#include <stdlib.h>
