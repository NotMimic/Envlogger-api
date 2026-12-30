# LeakD Env Logger - by Prostone - leakd.fr
add_executable(rbx_apigen gen/apigen.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../core/json.cpp)
target_include_directories(rbx_apigen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
if(MINGW)
    target_link_options(rbx_apigen PRIVATE -static)
endif()

set(api_dump ${CMAKE_CURRENT_SOURCE_DIR}/../../api/Full-API-Dump.json)
set(api_version ${CMAKE_CURRENT_SOURCE_DIR}/../../api/VERSION.txt)
set(api_tables ${CMAKE_CURRENT_BINARY_DIR}/api_tables.gen.cpp)
add_custom_command(OUTPUT ${api_tables}
    COMMAND rbx_apigen ${api_dump} ${api_version} ${api_tables}
    DEPENDS rbx_apigen ${api_dump} ${api_version}
    COMMENT "Generating the Roblox API tables"
    VERBATIM)

add_library(rbx_api STATIC api_db.cpp serialization.cpp ${api_tables})
target_link_libraries(rbx_api PUBLIC rbx_common)
