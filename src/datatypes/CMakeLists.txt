# LeakD Env Logger - by Prostone - leakd.fr
add_library(rbx_datatypes STATIC
    open.cpp common.cpp convert.cpp repr.cpp enums.cpp
    vector3.cpp vector2.cpp cframe.cpp cframe_math.cpp color3.cpp udim.cpp sequences.cpp
    font.cpp materials.cpp locales.cpp spatial.cpp brickcolor.cpp time.cpp random.cpp params.cpp misc.cpp curve_types.cpp sharedtable.cpp)
target_link_libraries(rbx_datatypes PUBLIC rbx_common rbx_api PRIVATE Luau.VM.Internals)
