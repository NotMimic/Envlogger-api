# Everything in Luau that an embedder of the VM and the compiler never links: type checker, native code generator,
# config reader, command line tools and the official test programs. They live in a directory of their own because
# CMake keeps the optimisation flags per directory, and these are not built to run fast but to be built fast.

option(LUAU_OPTIMIZE_CHECKS "Optimise Analysis, CodeGen, Config and the test programs too (about 5 times slower to compile)" OFF)

if(NOT LUAU_OPTIMIZE_CHECKS)
    foreach(lang C CXX)
        foreach(config RELEASE RELWITHDEBINFO MINSIZEREL)
            if(MSVC)
                string(REGEX REPLACE "[/-]O[12bdgistxy][0-9]?" "" CMAKE_${lang}_FLAGS_${config} "${CMAKE_${lang}_FLAGS_${config}}")
                string(APPEND CMAKE_${lang}_FLAGS_${config} " /Od")
            else()
                string(REGEX REPLACE "-O[0-9sgz]" "" CMAKE_${lang}_FLAGS_${config} "${CMAKE_${lang}_FLAGS_${config}}")
                string(APPEND CMAKE_${lang}_FLAGS_${config} " -O0")
            endif()
        endforeach()
    endforeach()
endif()

# Luau is C++17 code. A parent project may use a later standard, but the standard headers are much heavier in it.
set(CMAKE_CXX_STANDARD 17)

if(LUAU_BUILD_SHARED)
    set(LUAU_LIBRARY_TYPE SHARED)
else()
    set(LUAU_LIBRARY_TYPE STATIC)
endif()

add_library(Luau.CLI.lib ${LUAU_LIBRARY_TYPE})
add_library(Luau.Config ${LUAU_LIBRARY_TYPE})
# Luau.Analysis is the whole library. Luau.Analysis.Core is the type checker alone, without the editor tools
# (autocomplete, AST queries, JSON and dot dumps): all that the conformance program needs.
add_library(Luau.Analysis.Core ${LUAU_LIBRARY_TYPE})
add_library(Luau.Analysis ${LUAU_LIBRARY_TYPE})
add_library(Luau.CodeGen ${LUAU_LIBRARY_TYPE})
add_library(Luau.Require ${LUAU_LIBRARY_TYPE})
add_library(isocline ${LUAU_LIBRARY_TYPE})

if(LUAU_BUILD_CLI)
    add_executable(Luau.Repl.CLI)
    add_executable(Luau.Analyze.CLI)
    add_executable(Luau.Ast.CLI)
    add_executable(Luau.Reduce.CLI)
    add_executable(Luau.Compile.CLI)
    add_executable(Luau.Bytecode.CLI)

    # This also adds target `name` on Linux/macOS and `name.exe` on Windows
    set_target_properties(Luau.Repl.CLI PROPERTIES OUTPUT_NAME luau)
    set_target_properties(Luau.Analyze.CLI PROPERTIES OUTPUT_NAME luau-analyze)
    set_target_properties(Luau.Ast.CLI PROPERTIES OUTPUT_NAME luau-ast)
    set_target_properties(Luau.Reduce.CLI PROPERTIES OUTPUT_NAME luau-reduce)
    set_target_properties(Luau.Compile.CLI PROPERTIES OUTPUT_NAME luau-compile)
    set_target_properties(Luau.Bytecode.CLI PROPERTIES OUTPUT_NAME luau-bytecode)
endif()

if(LUAU_BUILD_TESTS)
    add_executable(Luau.UnitTest)
    add_executable(Luau.Conformance)
    add_executable(Luau.CLI.Test)
    add_executable(Luau.PropTest)
endif()

if(LUAU_BUILD_WEB)
    add_executable(Luau.Web)
endif()

if(NOT LUAU_OPTIMIZE_CHECKS AND LUAU_BUILD_TESTS)
    # Frames are larger without optimisation; the default reserve is 1 MB on Windows.
    foreach(program Luau.UnitTest Luau.Conformance Luau.CLI.Test Luau.PropTest)
        if(MSVC)
            target_link_options(${program} PRIVATE /STACK:16777216)
        elseif(MINGW)
            target_link_options(${program} PRIVATE -Wl,--stack,16777216)
        endif()
    endforeach()
endif()

if(LUAU_PCH)
    target_precompile_headers(Luau.Analysis.Core PRIVATE ../Analysis/src/Precompiled.h)
    target_precompile_headers(Luau.Analysis REUSE_FROM Luau.Analysis.Core)
    target_precompile_headers(Luau.CodeGen PRIVATE ../CodeGen/src/Precompiled.h)
    if(LUAU_BUILD_TESTS)
        target_precompile_headers(Luau.Conformance PRIVATE ConformancePrecompiled.h)
    endif()
endif()
