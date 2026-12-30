// This file is part of the Luau programming language and is licensed under MIT License; see LICENSE.txt for details
// Precompiled header of the conformance program. The official test files are compiled as they are: they include all of this themselves.
#pragma once

#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Luau/BuiltinDefinitions.h"
#include "Luau/BytecodeBuilder.h"
#include "Luau/CodeGen.h"
#include "Luau/Compiler.h"
#include "Luau/Frontend.h"
#include "Luau/IrBuilder.h"
#include "Luau/Parser.h"
#include "Luau/TypeInfer.h"

#include "lua.h"
#include "lualib.h"

#include "doctest.h"
