cmake_minimum_required(VERSION 3.16)
project(omnimsg C CXX)

# Release version embedded in the Windows version resources
# (product name/version metadata is required for SignPath code
# signing). release.yml passes the tag without its leading "v".
set(OMNI_VERSION "0.0.0" CACHE STRING "Release version, e.g. 0.1.5")
string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" _omni_ver "${OMNI_VERSION}")
if (CMAKE_MATCH_1)
  set(OMNI_VERSION_MAJOR "${CMAKE_MATCH_1}")
  set(OMNI_VERSION_MINOR "${CMAKE_MATCH_2}")
  set(OMNI_VERSION_PATCH "${CMAKE_MATCH_3}")
else()
  set(OMNI_VERSION "0.0.0")
  set(OMNI_VERSION_MAJOR 0)
  set(OMNI_VERSION_MINOR 0)
  set(OMNI_VERSION_PATCH 0)
endif()

# Generate a Windows version resource (packaging/windows/version.rc.in)
# for a target. The GUI variant also embeds the application icon,
# replacing the former hand-written omnimsg-gui.rc.
function(omni_add_windows_resource target file_name internal_name description icon_line)
  set(OMNI_RC_FILE_NAME "${file_name}")
  set(OMNI_RC_INTERNAL_NAME "${internal_name}")
  set(OMNI_RC_FILE_DESCRIPTION "${description}")
  set(OMNI_RC_ICON_LINE "${icon_line}")
  set(_rc "${CMAKE_CURRENT_BINARY_DIR}/${target}-version.rc")
  configure_file(packaging/windows/version.rc.in "${_rc}" @ONLY)
  target_sources(${target} PRIVATE "${_rc}")
endfunction()

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# UI-independent core, shared by every frontend.
add_library(omni_core STATIC
  src/omni_core.c
)
target_include_directories(omni_core PUBLIC src)

# Console frontend.
add_executable(omnimsg
  src/omnimsg.c
)
target_link_libraries(omnimsg omni_core)

if (WIN32)
  # iphlpapi: GetAdaptersAddresses (broadcast discovery in the core)
  target_link_libraries(omnimsg ws2_32 iphlpapi)
  target_link_libraries(omni_core ws2_32 iphlpapi)
  target_compile_definitions(omnimsg PRIVATE _CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS)
  target_compile_definitions(omni_core PRIVATE _CRT_SECURE_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS)
  omni_add_windows_resource(omnimsg "omnimsg.exe" "omnimsg"
    "Omni Messenger (console)" "")
endif()

if (APPLE)
  # iconv (UTF-8 terminal <-> Shift_JIS wire) lives in its own
  # library on macOS; on Linux it is part of the C library.
  target_link_libraries(omnimsg iconv)
  target_link_libraries(omni_core iconv)
endif()

if (MSVC)
  target_compile_options(omnimsg PRIVATE /W4)
  target_compile_options(omni_core PRIVATE /W4)
else()
  target_compile_options(omnimsg PRIVATE -Wall -Wextra -Wpedantic)
  target_compile_options(omni_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

# FLTK GUI frontend (Windows / macOS / Ubuntu / NetBSD).
# Built only when FLTK is available; the console always builds.
option(OMNI_GUI "Build the FLTK GUI frontend" ON)
if (OMNI_GUI)
  # Use FLTK's exported target for static builds so its platform libraries
  # are propagated to the GUI. Fall back to CMake's module for older installs.
  find_package(FLTK QUIET CONFIG)
  if(TARGET fltk::fltk)
    set(omni_fltk_libraries fltk::fltk)
  elseif(TARGET fltk)
    set(omni_fltk_libraries fltk)
  else()
    find_package(FLTK QUIET MODULE)
    set(omni_fltk_libraries ${FLTK_LIBRARIES})
  endif()
  if (FLTK_FOUND)
    add_executable(omnimsg-gui WIN32
      src/gui_fltk.cpp
      src/omni_demo.c
    )
    target_link_libraries(omnimsg-gui omni_core ${omni_fltk_libraries})
    target_include_directories(omnimsg-gui PRIVATE ${FLTK_INCLUDE_DIR})
    if (WIN32)
      # Embed the application icon (assets/omnimsg.ico) and the
      # version resource in the exe.
      omni_add_windows_resource(omnimsg-gui "omnimsg-gui.exe" "omnimsg-gui"
        "Omni Messenger (GUI)"
        "IDI_ICON1 ICON \"${CMAKE_CURRENT_SOURCE_DIR}/assets/omnimsg.ico\"")
      target_link_libraries(omnimsg-gui ws2_32 iphlpapi comctl32)
    endif()
    if (APPLE)
      # FLTK 1.3 does not export Cocoa in its static target.
      find_library(omni_cocoa_framework Cocoa)
      target_link_libraries(omnimsg-gui iconv ${omni_cocoa_framework})
    endif()
    if (NOT WIN32 AND NOT APPLE)
      # The GUI calls FcInit() itself (see gui_fltk.cpp) when
      # fontconfig is available at build time.
      find_path(omni_fontconfig_include fontconfig/fontconfig.h)
      find_library(omni_fontconfig_library fontconfig)
      if (omni_fontconfig_include AND omni_fontconfig_library)
        target_compile_definitions(omnimsg-gui PRIVATE OMNI_HAVE_FONTCONFIG=1)
        target_include_directories(omnimsg-gui PRIVATE ${omni_fontconfig_include})
        target_link_libraries(omnimsg-gui ${omni_fontconfig_library})
      endif()
    endif()
    message(STATUS "FLTK found: building omnimsg-gui")
  else()
    message(STATUS "FLTK not found: skipping omnimsg-gui (console only)")
  endif()
endif()
