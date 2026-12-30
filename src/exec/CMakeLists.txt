# LeakD Env Logger - by Prostone - leakd.fr
file(GLOB EXEC_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*/*.cpp)
list(FILTER EXEC_SOURCES EXCLUDE REGEX "/system/lz4\\.cpp$")
add_library(rbx_exec OBJECT ${EXEC_SOURCES})
target_link_libraries(rbx_exec PUBLIC rbx_common Luau.VM.Internals rbx_core rbx_engine rbx_model rbx_zstd)
if(WIN32)
    target_link_libraries(rbx_exec PUBLIC winhttp bcrypt)
endif()
