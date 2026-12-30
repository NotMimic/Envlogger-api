# LeakD Env Logger - by Prostone - leakd.fr
add_library(rbx_rounds STATIC rounds.cpp)
target_link_libraries(rbx_rounds PUBLIC rbx_common rbx_core rbx_engine)
