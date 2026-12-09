# zlib 1.4 writes the zconf.h it configured into its build directory, but
# unlike 1.3.1 it leaves its template zconf.h beside zlib.h in the source
# directory. zlib.h includes "zconf.h" in quotes, and a quoted include looks
# beside the including file first, so every file of ours that includes
# zlib.h was given the template instead of the configured header. The
# template leaves HAVE_UNISTD_H undefined, which the wasm builds'
# -Werror=undef rejects, and without it z_off_t falls back to long, which
# on wasm32 is narrower than the off_t the library was built with.
#
# zlibstatic lists its build directory before its source directory as
# include paths, so a copy of zlib.h in the build directory is the one
# found, and its quoted "zconf.h" is then the configured one beside it.
# zlib's own sources are compiled with ZLIB_BUILD, which makes zlib.h
# include <zconf.h> by search path, so they already use the configured one.
#
# Call after FetchContent_MakeAvailable(zlib).
function(bolo_zlib_use_configured_zconf)
    configure_file("${zlib_SOURCE_DIR}/zlib.h" "${zlib_BINARY_DIR}/zlib.h" COPYONLY)
endfunction()
