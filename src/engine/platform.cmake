# src/engine/platform.cmake - picks the engine's platform back ends (engine track).
#
# Included by CMakeLists.txt after SW_ENGINE is globbed and before add_executable(stalwart).
#   in:  SW_ENGINE            every src/engine/*.cpp/.h
#   out: SW_ENGINE            minus the back ends this platform does not use
#        SW_PLATFORM_LIBS     extra link libraries for stalwart
#        SW_PLATFORM_DEFS     extra compile definitions for stalwart
#        SW_PLATFORM_INCLUDES extra include folders for stalwart (searched before the Windows SDK)
#        SW_PLATFORM_FILES    files to configure next to stalwart.exe (MicrosoftGame.config)
#
#   -DSTALWART_PLATFORM=win32        default. Win32 + DXGI + XInput: today's build, unchanged.
#   -DSTALWART_PLATFORM=gdk_desktop  the public GDK on PC (Gaming.Desktop.x64): Gaming Runtime + GameInput.
#   -DSTALWART_PLATFORM=gdk_xbox     Xbox Series X|S. Needs the GDK with Xbox extensions (GDKX); stub.
#
# Platform code stays in src/engine/ files listed here; nothing else in the engine, and nothing in the
# renderer, tests a platform macro.

set(STALWART_PLATFORM win32 CACHE STRING "Target platform: win32 | gdk_desktop | gdk_xbox")
set_property(CACHE STALWART_PLATFORM PROPERTY STRINGS win32 gdk_desktop gdk_xbox)

# Every platform-only source: the pad reader and the process runtime of each back end. Everything else in
# src/engine/ is shared by all platforms.
set(_sw_engine_dir ${CMAKE_CURRENT_LIST_DIR})
set(SW_SRC_WIN32 ${_sw_engine_dir}/pad_xinput.cpp ${_sw_engine_dir}/platform_win32.cpp)
set(SW_SRC_GDK ${_sw_engine_dir}/pad_gameinput.cpp ${_sw_engine_dir}/platform_gdk.cpp)
list(REMOVE_ITEM SW_ENGINE ${SW_SRC_WIN32} ${SW_SRC_GDK})

set(SW_PLATFORM_LIBS)
set(SW_PLATFORM_DEFS)
set(SW_PLATFORM_INCLUDES)
set(SW_PLATFORM_FILES)

if(STALWART_PLATFORM STREQUAL "win32")
  list(APPEND SW_ENGINE ${SW_SRC_WIN32})
  set(SW_PLATFORM_LIBS xinput)

elseif(STALWART_PLATFORM STREQUAL "gdk_desktop")
  # Placeholder identity for MicrosoftGame.config. Real values come from Partner Center after ID@Xbox
  # approval (Game setup > Identity details); until then these keep local runs working. Never commit real IDs
  # here: pass them with -D on the owner's machine.
  set(STALWART_GAME_IDENTITY "Stalwart.LocalDev" CACHE STRING "MicrosoftGame.config Identity Name (Partner Center: Package/Identity/Name)")
  set(STALWART_GAME_PUBLISHER "CN=StalwartPlaceholder" CACHE STRING "MicrosoftGame.config Identity Publisher (Partner Center: Package/Identity/Publisher)")
  set(STALWART_GAME_VERSION "0.1.0.0" CACHE STRING "MicrosoftGame.config Identity Version (four parts)")

  # The GDK edition folder of the new layout (October 2025 and later): <edition>/windows/{include,lib/x64}.
  # Default: the installer's registry entry (HKLM\SOFTWARE\WOW6432Node\Microsoft\GDK: GRDKInstallPath +
  # GRDKEditionVersion), else %GameDKCoreLatest% when a GDK command prompt set it. The GDK does not set
  # environment variables system-wide, so the registry comes first. Pin an edition with
  # -DSTALWART_GDK_ROOT=".../Microsoft GDK/261000".
  set(STALWART_GDK_ROOT "" CACHE PATH "GDK edition folder that contains windows/include (empty = installed edition)")
  set(_gdk ${STALWART_GDK_ROOT})
  if(NOT _gdk)
    cmake_host_system_information(RESULT _gdk_install QUERY WINDOWS_REGISTRY "HKLM/SOFTWARE/Microsoft/GDK"
                                  VALUE GRDKInstallPath VIEW 32 ERROR_VARIABLE _gdk_reg_error)
    cmake_host_system_information(RESULT _gdk_edition QUERY WINDOWS_REGISTRY "HKLM/SOFTWARE/Microsoft/GDK"
                                  VALUE GRDKEditionVersion VIEW 32 ERROR_VARIABLE _gdk_reg_error)
    if(_gdk_install AND _gdk_edition)
      file(TO_CMAKE_PATH "${_gdk_install}/${_gdk_edition}" _gdk)
    endif()
  endif()
  if(NOT _gdk AND DEFINED ENV{GameDKCoreLatest})
    file(TO_CMAKE_PATH "$ENV{GameDKCoreLatest}" _gdk)
  endif()
  string(REGEX REPLACE "/+$" "" _gdk "${_gdk}")
  if(NOT _gdk OR NOT EXISTS "${_gdk}/windows/include/XGameRuntime.h")
    message(FATAL_ERROR
      "STALWART_PLATFORM=gdk_desktop needs the Microsoft GDK (October 2025 or later layout), and none was found "
      "(looked at STALWART_GDK_ROOT, the HKLM GDK registry entry and %GameDKCoreLatest%; candidate: '${_gdk}'). "
      "Install the GDK, or pass -DSTALWART_GDK_ROOT=<.../Microsoft GDK/<edition>>, or build with "
      "-DSTALWART_PLATFORM=win32.")
  endif()
  message(STATUS "Stalwart platform gdk_desktop: GDK at ${_gdk}")
  list(APPEND SW_ENGINE ${SW_SRC_GDK})
  set(SW_PLATFORM_INCLUDES "${_gdk}/windows/include")
  set(SW_PLATFORM_LIBS "${_gdk}/windows/lib/x64/xgameruntime.lib" "${_gdk}/windows/lib/x64/GameInput.lib")
  set(SW_PLATFORM_DEFS _GAMING_DESKTOP WINAPI_FAMILY=WINAPI_FAMILY_DESKTOP_APP)
  set(SW_TARGET_DEVICE_FAMILY PC)
  set(SW_PLATFORM_FILES MicrosoftGame.config)

elseif(STALWART_PLATFORM STREQUAL "gdk_xbox")
  # Planned (docs/agent-reports/engine.md, "Console port plan"): GXDK include/lib for gen9 (Scarlett),
  # D3D12 from d3d12_xs.h with PresentX frame pipelining instead of a DXGI swap chain, PLM suspend/resume,
  # the Xbox DXC for shaders, and SW_TARGET_DEVICE_FAMILY Scarlett with XboxLockhartTitleMemory.
  message(FATAL_ERROR
    "STALWART_PLATFORM=gdk_xbox needs the GDK with Xbox extensions (GDKX), which is available only to "
    "ID@Xbox-approved developers. Use win32 or gdk_desktop until then.")

else()
  message(FATAL_ERROR "Unknown STALWART_PLATFORM '${STALWART_PLATFORM}' (use win32, gdk_desktop or gdk_xbox)")
endif()

# MicrosoftGame.config next to the exe: the Gaming Runtime reads it from there for loose (unpackaged) runs.
foreach(_f ${SW_PLATFORM_FILES})
  configure_file(${_sw_engine_dir}/${_f}.in ${CMAKE_BINARY_DIR}/${_f} @ONLY)
endforeach()
