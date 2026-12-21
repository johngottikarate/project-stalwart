cmake_minimum_required(VERSION 3.25)
project(Stalwart LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# Each track owns one source folder; the glob picks up whatever it adds.
file(GLOB_RECURSE SW_ENGINE   CONFIGURE_DEPENDS src/engine/*.cpp src/engine/*.h)
file(GLOB_RECURSE SW_GEOMETRY CONFIGURE_DEPENDS src/geometry/*.cpp src/geometry/*.h)
file(GLOB_RECURSE SW_DIRECTOR CONFIGURE_DEPENDS src/director/*.cpp src/director/*.h)
set(SW_COMMON src/config.cpp src/config.h src/interfaces.h src/shared/shader_shared.h)

# Static library with everything except the app entry point, so tools/tests can link it.
add_library(stalwart_core STATIC ${SW_COMMON} ${SW_GEOMETRY} ${SW_DIRECTOR})
# Coordinator previews only: extra sources (e.g. a stand-in for an unfinished track). Empty by default.
set(SW_EXTRA_SOURCES "" CACHE STRING "Extra source files compiled into stalwart_core (previews only)")
if(SW_EXTRA_SOURCES)
  target_sources(stalwart_core PRIVATE ${SW_EXTRA_SOURCES})
endif()
target_include_directories(stalwart_core PUBLIC src)
target_compile_definitions(stalwart_core PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_options(stalwart_core PUBLIC /W4 /permissive- /utf-8 /MP)

# STALWART_PLATFORM (win32 | gdk_desktop | gdk_xbox) picks the engine's platform back ends; engine-owned.
include(src/engine/platform.cmake)
add_executable(stalwart WIN32 ${SW_ENGINE})
target_link_libraries(stalwart PRIVATE stalwart_core d3d12 dxgi dxguid windowscodecs ${SW_PLATFORM_LIBS})
target_compile_definitions(stalwart PRIVATE ${SW_PLATFORM_DEFS})
target_include_directories(stalwart BEFORE PRIVATE ${SW_PLATFORM_INCLUDES})
# Engine track only, while geometry/director are unfinished: -DSW_DEV_STUBS=ON compiles
# src/engine/dev_stubs.cpp stand-ins. Must stay OFF for the integrated build.
option(SW_DEV_STUBS "Use engine-side stand-ins for BuildScene and Director" OFF)
if(SW_DEV_STUBS)
  target_compile_definitions(stalwart PRIVATE SW_DEV_STUBS=1)
endif()

# Console test tools: every tools/<name>.cpp becomes an executable linked to the core library.
file(GLOB SW_TOOLS CONFIGURE_DEPENDS tools/*.cpp)
foreach(tool ${SW_TOOLS})
  get_filename_component(tname ${tool} NAME_WE)
  add_executable(${tname} ${tool})
  target_link_libraries(${tname} PRIVATE stalwart_core)
  if(tname STREQUAL "bctest")
    target_sources(bctest PRIVATE src/engine/tex_cache.cpp src/engine/image_io.cpp src/engine/log.cpp)
    target_link_libraries(bctest PRIVATE windowscodecs ole32)
  endif()
  if(tname STREQUAL "assetcheck")
    # Startup's own code: the [textures]/[sky] reader, the loader and the scan encoder.
    target_sources(assetcheck PRIVATE src/engine/frame_setup.cpp src/engine/d3d_debug.cpp src/engine/tex_cache.cpp
                   src/engine/image_io.cpp src/engine/log.cpp)
    target_link_libraries(assetcheck PRIVATE d3d12 dxgi dxguid windowscodecs ole32)
  endif()
endforeach()

# ---------------- Shaders (DXC from the Windows SDK) ----------------
# Convention: a graphics shader shaders/<name>.hlsl defines VSMain and, unless it is depth-only, PSMain; they build to
# <name>.vs.cso / <name>.ps.cso. A compute shader defines one or more `void <Entry>CS(` entry points (e.g.
# reflect_plane.hlsl ProjectCS, ResolveCS); each builds at cs_6_6 to <name>.<Entry>CS.cso.
find_program(DXC dxc HINTS "$ENV{WindowsSdkVerBinPath}/x64" "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64" REQUIRED)
set(SW_SHADER_OUT ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${SW_SHADER_OUT})
file(GLOB SW_HLSL CONFIGURE_DEPENDS shaders/*.hlsl)
file(GLOB SW_HLSLI CONFIGURE_DEPENDS shaders/*.hlsli src/shared/*.h)
set(SW_CSO)
foreach(src ${SW_HLSL})
  get_filename_component(name ${src} NAME_WE)
  file(READ ${src} body)
  # Each build is "<profile>|<entry>|<output suffix>".
  set(builds)
  string(FIND "${body}" "VSMain" has_vs)
  if(NOT has_vs EQUAL -1)
    list(APPEND builds "vs_6_6|VSMain|vs")
  endif()
  string(FIND "${body}" "PSMain" has_ps)
  if(NOT has_ps EQUAL -1)
    list(APPEND builds "ps_6_6|PSMain|ps")
  endif()
  if(name STREQUAL "scene")
    list(APPEND builds "ps_6_6|PSMain|transparent.ps")
  endif()
  string(REGEX MATCHALL "void[ \t]+[A-Za-z0-9_]+CS[ \t]*\\(" cs_decls "${body}")
  foreach(decl ${cs_decls})
    string(REGEX REPLACE "void[ \t]+([A-Za-z0-9_]+CS)[ \t]*\\(" "\\1" entry "${decl}")
    list(APPEND builds "cs_6_6|${entry}|${entry}")
  endforeach()
  if(NOT builds)
    message(FATAL_ERROR "${src}: no VSMain, PSMain or <Entry>CS entry point")
  endif()
  foreach(build ${builds})
    string(REPLACE "|" ";" parts "${build}")
    list(GET parts 0 profile)
    list(GET parts 1 entry)
    list(GET parts 2 suffix)
    set(shader_args)
    if(suffix STREQUAL "transparent.ps")
      set(shader_args -D SW_TRANSPARENT_ONLY=1)
    endif()
    set(out ${SW_SHADER_OUT}/${name}.${suffix}.cso)
    add_custom_command(OUTPUT ${out}
      COMMAND ${DXC} -nologo -T ${profile} -E ${entry} -HV 2021 -O3 -Zpr ${shader_args}
              -I ${CMAKE_SOURCE_DIR}/src/shared -I ${CMAKE_SOURCE_DIR}/shaders
              -Fo ${out} ${src}
      DEPENDS ${src} ${SW_HLSLI}
      COMMENT "dxc ${name}.${suffix}")
    list(APPEND SW_CSO ${out})
  endforeach()
endforeach()
add_custom_target(shaders ALL DEPENDS ${SW_CSO})
add_dependencies(stalwart shaders)

# The app finds data/, assets/ and shaders/ relative to the executable's parent folders,
# so run it from the build folder: build/stalwart.exe looks for ../data and ./shaders.
