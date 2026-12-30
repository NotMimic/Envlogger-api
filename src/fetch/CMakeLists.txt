# LeakD Env Logger - by Prostone - leakd.fr
add_library(rbx_fetch STATIC names.cpp snippet.cpp hidden.cpp collector.cpp coming.cpp brief.cpp pretty.cpp fetch.cpp)
target_link_libraries(rbx_fetch PUBLIC rbx_common rbx_engine rbx_core PRIVATE Luau.VM.Internals)
