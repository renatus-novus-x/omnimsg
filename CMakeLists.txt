cmake_minimum_required(VERSION 3.16)
project(omnimsg C CXX)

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
      # Embed the application icon (assets/omnimsg.ico) as the exe icon.
      target_sources(omnimsg-gui PRIVATE omnimsg-gui.rc)
      target_link_libraries(omnimsg-gui ws2_32 iphlpapi comctl32)
    endif()
    if (APPLE)
      # FLTK 1.3 does not export Cocoa in its static target.
      find_library(omni_cocoa_framework Cocoa)
      target_link_libraries(omnimsg-gui iconv ${omni_cocoa_framework})
    endif()
    message(STATUS "FLTK found: building omnimsg-gui")
  else()
    message(STATUS "FLTK not found: skipping omnimsg-gui (console only)")
  endif()
endif()
