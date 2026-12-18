cmake_minimum_required(VERSION 3.18)
project(dirt_pad_demo LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# ---------------------------------------------------------------------------
# Dependencies
#   Vulkan : headers + loader (FindVulkan ships with CMake)
#   GLFW   : desktop windowing. This is the ONLY platform-dependent piece;
#            on Android/iOS the PlatformWindow class gets swapped for a
#            native-activity / CAMetalLayer backend (see README.md).
# ---------------------------------------------------------------------------
find_package(Vulkan REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLFW REQUIRED glfw3)

# ---------------------------------------------------------------------------
# Shaders: GLSL -> SPIR-V (glslc) -> embedded C header, so the executable is
# self-contained (no asset paths at runtime; needed for mobile packaging).
# ---------------------------------------------------------------------------
find_program(GLSLC glslc REQUIRED)
set(GENERATED_DIR ${CMAKE_BINARY_DIR}/generated)
set(SPV_DIR ${CMAKE_BINARY_DIR}/spirv)
file(MAKE_DIRECTORY ${GENERATED_DIR})
file(MAKE_DIRECTORY ${SPV_DIR})

function(embed_shader src symbol out)
  # NAME (not NAME_WE): keeps the .vert/.frag extension so the two stages
  # never collide on the same intermediate .spv path.
  get_filename_component(name ${src} NAME)
  set(spv ${SPV_DIR}/${name}.spv)
  add_custom_command(
    OUTPUT ${out}
    COMMAND ${GLSLC} --target-env=vulkan1.1 -O -o ${spv} ${src}
    COMMAND ${CMAKE_COMMAND}
            -DIN=${spv} -DOUT=${out} -DSYMBOL=${symbol}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/spv_to_header.cmake
    DEPENDS ${src} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/spv_to_header.cmake
    COMMENT "Shader: ${name}"
    VERBATIM)
endfunction()

embed_shader(${CMAKE_CURRENT_SOURCE_DIR}/shaders/terrain.vert terrain_vert_spv ${GENERATED_DIR}/terrain_vert_spv.h)
embed_shader(${CMAKE_CURRENT_SOURCE_DIR}/shaders/terrain.frag terrain_frag_spv ${GENERATED_DIR}/terrain_frag_spv.h)

# ---------------------------------------------------------------------------
# Demo executable
# ---------------------------------------------------------------------------
add_executable(dirt_pad_demo
  src/main.cpp
  src/engine/platform_window.cpp
  src/engine/vulkan_context.cpp
  src/engine/camera.cpp
  src/engine/player.cpp
  src/terrain/heightfield.cpp
  src/terrain/chunked_terrain.cpp
  src/terrain/splatmap.cpp
  ${GENERATED_DIR}/terrain_vert_spv.h
  ${GENERATED_DIR}/terrain_frag_spv.h)

target_include_directories(dirt_pad_demo PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${GENERATED_DIR})

target_link_libraries(dirt_pad_demo PRIVATE
  Vulkan::Vulkan
  ${GLFW_LIBRARIES})

if(UNIX AND NOT APPLE)
  target_link_libraries(dirt_pad_demo PRIVATE m)
endif()

if(MSVC)
  target_compile_options(dirt_pad_demo PRIVATE /W4)
else()
  target_compile_options(dirt_pad_demo PRIVATE -Wall -Wextra)
endif()
