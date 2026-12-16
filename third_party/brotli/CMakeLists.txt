# Google's Brotli decoder (MIT, https://github.com/google/brotli, v1.1.0): only c/dec, c/common and c/include.
# The MODS films are packed with it in the exe.
add_library(brotlidec STATIC
    common/constants.c
    common/context.c
    common/dictionary.c
    common/platform.c
    common/shared_dictionary.c
    common/transform.c
    dec/bit_reader.c
    dec/decode.c
    dec/huffman.c
    dec/state.c
)
target_include_directories(brotlidec PUBLIC include)
add_library(brotli::dec ALIAS brotlidec)
