# LeakD Env Logger - by Prostone - leakd.fr
if(NOT WIN32)
    return()
endif()

add_executable(rbxenv-web
    main.cpp app.cpp runs.cpp logfile.cpp folds.cpp said.cpp fetched.cpp versions.cpp keeper.cpp process.cpp walls.cpp caller.cpp asset_key.cpp util.cpp
    ${PROJECT_SOURCE_DIR}/src/core/json.cpp ${PROJECT_SOURCE_DIR}/src/core/outcome.cpp ${PROJECT_SOURCE_DIR}/src/core/identity.cpp ${PROJECT_SOURCE_DIR}/src/core/kept_files.cpp)
target_sources(rbxenv-web PRIVATE ${PROJECT_SOURCE_DIR}/src/app.rc)
target_include_directories(rbxenv-web PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_include_directories(rbxenv-web SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/cpp-httplib)
target_compile_definitions(rbxenv-web PRIVATE
    NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 UNICODE _UNICODE
    RBXENV_WEB_ASSETS="${PROJECT_SOURCE_DIR}/web")
target_link_libraries(rbxenv-web PRIVATE ws2_32 iphlpapi shell32 ntdll)
if(MSVC AND NOT RBXENV_ASAN)
    target_link_options(rbxenv-web PRIVATE /DEPENDENTLOADFLAG:0x800)
endif()
if(TARGET rbxenv)
    add_dependencies(rbxenv-web rbxenv)
endif()

if(RBXENV_VERSIONS)
    file(GLOB page CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/web/*)
    set(stamp ${CMAKE_CURRENT_BINARY_DIR}/version.stamp)
    add_custom_command(OUTPUT ${stamp}
        COMMAND ${CMAKE_COMMAND} -DDIST=${RBXENV_DIST} -DROOT=${PROJECT_SOURCE_DIR} -DENGINE=$<TARGET_FILE:rbxenv>
            -DSERVER=$<TARGET_FILE:rbxenv-web> -DPAGE=${PROJECT_SOURCE_DIR}/web -DSTAMP=${stamp}
            -P ${PROJECT_SOURCE_DIR}/cmake/publish.cmake
        DEPENDS rbxenv rbxenv-web ${page} ${PROJECT_SOURCE_DIR}/cmake/publish.cmake
        COMMENT "Placing this version for the web page"
        VERBATIM)
    add_custom_target(rbxenv_version ALL DEPENDS ${stamp})
endif()
