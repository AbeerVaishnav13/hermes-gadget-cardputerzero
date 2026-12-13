# Hermes Gadget for the M5Stack CardputerZero: a native Linux port of the
# Hermes Gadget SDK's portable device core (third_party/hermes-gadget-sdk,
# pinned as a git submodule). The core is built from the submodule as it is.
# Everything under src/ is the CardputerZero port (HAL drivers, input,
# packaging glue).
#
# The program holds the app twice, once per line pitch (DESIGN.md, "Two line
# pitches"): with the core's 5x7 font and 9 px lines, and with its 12x12 font for
# Chinese and Japanese and 13 px lines. The pitch is a compile-time constant of the
# core, so each is a build of the core and of the port, linked into one relocatable
# object whose only global symbol is its entry; src/launcher.cpp starts the one the
# language needs.
cmake_minimum_required(VERSION 3.16)
project(hermes_gadget_cardputerzero VERSION 0.1.5 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(CZ_BUILD_TESTS "Build the port's unit tests" ON)
option(CZ_WITH_ALSA "ALSA microphone and speaker" ON)
option(CZ_WITH_OPUS "Opus decoding of reply audio (libopus)" ON)
option(CZ_WITH_TLS "wss:// through OpenSSL" ON)

set(HG_SDK_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/hermes-gadget-sdk CACHE PATH "Hermes Gadget SDK checkout")
if(NOT EXISTS ${HG_SDK_DIR}/firmware/core/CMakeLists.txt)
  message(FATAL_ERROR "The Hermes Gadget SDK is missing: run `git submodule update --init`")
endif()

# The SDK's portable core, unchanged: hg_core (9 px lines) and hg_core_wide (the
# 12x12 font, 13 px lines). hg_core offers Chinese and Japanese although it cannot
# draw them (HG_I18N_OFFER_ALL): choosing one restarts the app in the other build.
# Without this, GCC marks the statics of inline functions and templates "unique": a binding
# the dynamic linker merges across the whole process and objcopy does not make local, so the
# two builds below would define them twice. As weak symbols they become local like the rest.
add_compile_options(-fno-gnu-unique)

set(HG_CORE_INCLUDE ${HG_SDK_DIR}/firmware/core/include)
set(HG_CJK_FONT OFF CACHE BOOL "hg_core has the 5x7 font only; hg_core_wide is built beside it" FORCE)
add_subdirectory(${HG_SDK_DIR}/firmware/core ${CMAKE_BINARY_DIR}/hg_core)
target_compile_definitions(hg_core PRIVATE HG_I18N_OFFER_ALL=1)
hg_core_library(hg_core_wide ON)

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)

set(CZ_VERSION_OVERRIDE "" CACHE STRING "Report this version instead of the project's (update tests)")
set(CZ_VERSION ${PROJECT_VERSION})
if(CZ_VERSION_OVERRIDE)
  set(CZ_VERSION ${CZ_VERSION_OVERRIDE})
endif()
set(CZ_BOARD "cardputer-zero")

# The port, once per line pitch: cz_text, cz_port, cz_net, cz_audio, cz_periph and cz_app
# against hg_core, and the same with the suffix _wide against hg_core_wide.
set(CZ_VARIANT_OBJECTS "")
foreach(CZ_V "" "_wide")
  set(CZ_CORE hg_core${CZ_V})
  if(CZ_V)
    set(CZ_WIDE 1)
  else()
    set(CZ_WIDE 0)
  endif()
  add_subdirectory(src/text ${CMAKE_BINARY_DIR}/src/text${CZ_V})
  add_subdirectory(src/net ${CMAKE_BINARY_DIR}/src/net${CZ_V})
  add_subdirectory(src/audio ${CMAKE_BINARY_DIR}/src/audio${CZ_V})
  add_subdirectory(src/periph ${CMAKE_BINARY_DIR}/src/periph${CZ_V})
  add_subdirectory(src/port ${CMAKE_BINARY_DIR}/src/port${CZ_V})

  add_library(cz_app${CZ_V} STATIC src/main.cpp src/drivers.cpp src/setup_probe.cpp)
  target_include_directories(cz_app${CZ_V} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(cz_app${CZ_V} PUBLIC cz_port${CZ_V} cz_net${CZ_V} cz_audio${CZ_V} cz_periph${CZ_V} ${CZ_CORE} Threads::Threads)
  target_compile_options(cz_app${CZ_V} PRIVATE -Wall -Wextra)
  target_compile_definitions(cz_app${CZ_V} PRIVATE CZ_VERSION="${CZ_VERSION}" CZ_BOARD="${CZ_BOARD}" CZ_ENTRY=cz_run${CZ_V})

  # One relocatable object of the whole build. --force-group-allocation takes the
  # COMDAT groups apart: left in, the final link would keep the first build's copy
  # of each inline function and discard the section the second build's now-local
  # symbols live in. Then every symbol but the entry becomes local, so the two
  # builds of the same code cannot meet.
  set(obj ${CMAKE_BINARY_DIR}/cz_variant${CZ_V}.o)
  set(libs cz_app${CZ_V} cz_port${CZ_V} cz_net${CZ_V} cz_audio${CZ_V} cz_periph${CZ_V} cz_text${CZ_V} ${CZ_CORE})
  set(files "")
  foreach(lib IN LISTS libs)
    list(APPEND files $<TARGET_FILE:${lib}>)
  endforeach()
  add_custom_command(OUTPUT ${obj}
    COMMAND ${CMAKE_LINKER} -r --force-group-allocation --whole-archive ${files} --no-whole-archive -o ${obj}.all
    COMMAND ${CMAKE_OBJCOPY} --keep-global-symbol=cz_run${CZ_V} ${obj}.all ${obj}
    DEPENDS ${libs}
    COMMENT "One object for the app${CZ_V}"
    VERBATIM)
  set_source_files_properties(${obj} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
  list(APPEND CZ_VARIANT_OBJECTS ${obj})
endforeach()
unset(CZ_V)

# The program: the launcher and the two objects. cz_app is named for what it links
# against (libpulse, libopus, OpenSSL, zlib, threads); of its own archives nothing
# is taken, since the objects above leave no reference to them open.
add_executable(hermes-gadget src/launcher.cpp ${CZ_VARIANT_OBJECTS})
target_link_libraries(hermes-gadget PRIVATE cz_app)
target_compile_options(hermes-gadget PRIVATE -Wall -Wextra)
install(TARGETS hermes-gadget RUNTIME DESTINATION bin)
install(PROGRAMS packaging/rocky-apt packaging/rocky-apt-check-host DESTINATION lib/hermes-gadget)
install(FILES packaging/rocky-apt.sudoers.example DESTINATION share/hermes-gadget)
install(FILES
  packaging/rocky-apt-check.socket
  packaging/rocky-apt-check@.service
  DESTINATION lib/systemd/system)

if(CZ_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
