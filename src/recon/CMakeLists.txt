# LeakD Env Logger - by Prostone - leakd.fr
file(GLOB RECON_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
if(RECON_SOURCES)
    add_library(rbx_recon STATIC ${RECON_SOURCES})
    target_link_libraries(rbx_recon PUBLIC rbx_common rbx_api)
endif()
