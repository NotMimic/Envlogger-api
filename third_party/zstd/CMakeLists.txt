# zstd 1.5.2, library sources of the official release tarball
# (github.com/facebook/zstd/releases, SHA-256
# 7c42d56fac126929a6a85dbc73ff1db2411d04f104fae9bdea51305663a83fd0), unmodified.
# Not a newer one: the client's compressed bytes are this version's, at every level
# (docs/reference/language/client_compress_zstd.txt); 1.4.9, 1.5.5, 1.5.6 and 1.5.7 give others.
# Licence: LICENSE (BSD) or COPYING (GPLv2).
file(GLOB ZSTD_SOURCES CONFIGURE_DEPENDS lib/common/*.c lib/compress/*.c lib/decompress/*.c)
add_library(rbx_zstd STATIC ${ZSTD_SOURCES})
target_include_directories(rbx_zstd SYSTEM PUBLIC lib)
target_compile_definitions(rbx_zstd PRIVATE ZSTD_DISABLE_ASM ZSTD_LEGACY_SUPPORT=0)
