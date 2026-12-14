# Turn a binary file (like a font) into a C++ array, so the exe needs no extra files.
function(embed_file input name output)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${input})
    file(READ ${input} hex HEX)
    string(LENGTH "${hex}" len)
    math(EXPR size "${len} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    file(WRITE ${output} "#include <cstddef>\nextern const unsigned char ${name}[] = {${bytes}};\nextern const std::size_t ${name}_size = ${size};\n")
endfunction()
