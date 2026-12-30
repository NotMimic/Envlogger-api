// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
#pragma once

// Precompiled header of Luau.Ast (CMake option LUAU_PCH). Sources still include what they use.
#include "Luau/Ast.h"
#include "Luau/Allocator.h"
#include "Luau/Common.h"
#include "Luau/Cst.h"
#include "Luau/Lexer.h"
#include "Luau/Parser.h"
#include "Luau/PrettyPrinter.h"
#include "Luau/StringUtils.h"
#include "Luau/TimeTrace.h"

#include <algorithm>
#include <limits>
#include <string>
#include <unordered_set>
#include <vector>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
