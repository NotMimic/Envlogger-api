# LeakD Env Logger - by Prostone - leakd.fr
add_library(rbx_model STATIC
    document.cpp binary_read.cpp binary_write.cpp xml_read.cpp xml_write.cpp attributes.cpp
    ${PROJECT_SOURCE_DIR}/src/exec/system/lz4.cpp)
target_link_libraries(rbx_model PUBLIC rbx_common rbx_api PRIVATE rbx_zstd)
