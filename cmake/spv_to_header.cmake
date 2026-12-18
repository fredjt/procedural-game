# Turns a .spv file into a C header containing the SPIR-V as a byte array.
# Usage: cmake -DIN=<file.spv> -DOUT=<file.h> -DSYMBOL=<array_name> -P spv_to_header.cmake
if(NOT DEFINED IN OR NOT DEFINED OUT OR NOT DEFINED SYMBOL)
  message(FATAL_ERROR "spv_to_header: IN, OUT and SYMBOL are all required")
endif()

# NOTE: the HEX keyword is an OPTION — it must come after the variable name,
# otherwise CMake reads the file as raw text into a variable literally named "HEX".
file(READ ${IN} SPIRV_HEX HEX)
string(REGEX REPLACE "([0-9a-fA-F][0-9a-fA-F])" "0x\\1, " SPIRV_HEX "${SPIRV_HEX}")

file(WRITE ${OUT}
"// Auto-generated from ${IN} by spv_to_header.cmake - do not edit.
#pragma once
#include <cstddef>
alignas(4)
static const unsigned char ${SYMBOL}[] = { ${SPIRV_HEX}};
static const std::size_t ${SYMBOL}_LEN = sizeof(${SYMBOL});
")
