# LeakD Env Logger - by Prostone - leakd.fr
add_library(rbx_client_crt STATIC client_crt.cpp)
target_include_directories(rbx_client_crt PUBLIC ${PROJECT_SOURCE_DIR}/src)

add_library(rbx_core STATIC json.cpp config.cpp log.cpp log_text.cpp whole_texts.cpp capture.cpp compact.cpp counted.cpp http_store.cpp outcome.cpp secrets.cpp identity.cpp own.cpp kept_files.cpp)
target_link_libraries(rbx_core PUBLIC rbx_common rbx_engine rbx_datatypes PRIVATE Luau.VM.Internals)
