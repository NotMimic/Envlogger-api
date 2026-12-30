# LeakD Env Logger - by Prostone - leakd.fr
set(FFLAGS_JSON ${PROJECT_SOURCE_DIR}/api/luau-fflags.json)
set(FFLAGS_CPP ${CMAKE_CURRENT_BINARY_DIR}/fflags.gen.cpp)
add_custom_command(
    OUTPUT ${FFLAGS_CPP}
    COMMAND ${CMAKE_COMMAND} -DINPUT=${FFLAGS_JSON} -DOUTPUT=${FFLAGS_CPP} -P ${CMAKE_CURRENT_SOURCE_DIR}/gen_fflags.cmake
    DEPENDS ${FFLAGS_JSON} ${CMAKE_CURRENT_SOURCE_DIR}/gen_fflags.cmake
    VERBATIM)

file(GLOB SERVICE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/services/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/defaults/*.cpp)

add_library(rbx_engine STATIC
    env.cpp binding.cpp instance.cpp property_table.cpp signal.cpp scheduler.cpp pace.cpp until.cpp work.cpp globals.cpp key_order.cpp run.cpp writes.cpp utf8.cpp decoded.cpp
    ${SERVICE_SOURCES} ${FFLAGS_CPP})
target_sources(rbx_engine PRIVATE library.cpp explore.cpp person.cpp cpu_time.cpp operations.cpp operations_log.cpp suppose.cpp suppose_code.cpp suppose_values.cpp suppose_modules.cpp
    suppose_places.cpp effort.cpp stuck.cpp)
target_link_libraries(rbx_engine PUBLIC rbx_common rbx_core rbx_api rbx_datatypes)
target_link_libraries(rbx_engine PRIVATE Luau.VM.Internals rbx_model rbx_zstd)
if(WIN32)
    target_link_libraries(rbx_engine PRIVATE normaliz)
endif()
