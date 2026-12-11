cmake_minimum_required(VERSION 3.20)
project(att-osk VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

option(OSK_WITH_X11 "Build the X11/XTEST input backend" ON)
option(OSK_WITH_LAYERSHELL "Use LayerShellQt for the Wayland overlay when available" ON)
option(OSK_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(OSK_BUILD_FUZZERS "Build the libFuzzer layout harness (needs clang)" OFF)

# Minimum warning baseline for GCC/Clang. Keep the tree warning-free; packagers can add more.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic -Wshadow)
endif()

if(OSK_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets DBus)
find_package(PkgConfig REQUIRED)
if(OSK_WITH_LAYERSHELL)
  find_package(LayerShellQt QUIET)
  if(NOT TARGET LayerShellQt::Interface)
    message(STATUS "att-osk: LayerShellQt not found; building without the layer-shell overlay")
  endif()
endif()

if(OSK_WITH_X11)
  pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
  pkg_check_modules(XTST REQUIRED IMPORTED_TARGET xtst)
endif()

# Platform-neutral QObject events shared by backends and the UI.
add_library(osk_backend_interface
    src/backend/interface/BackendEvents.cpp
    src/backend/interface/BackendEvents.h
    src/backend/ModePolicy.cpp
    src/backend/ModePolicy.h
)
target_include_directories(osk_backend_interface PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_backend_interface PUBLIC Qt6::Core)

add_library(osk_layout
    src/layout/LayoutModel.cpp
    src/layout/KeySymbols.cpp
    src/layout/KeyResolver.cpp
)
target_include_directories(osk_layout PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_layout PUBLIC Qt6::Core)

add_library(osk_controller
    src/controller/KeyboardController.cpp
)
target_include_directories(osk_controller PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_controller PUBLIC Qt6::Core osk_layout)

add_library(osk_settings
    src/settings/SettingsManager.cpp
)
target_include_directories(osk_settings PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_settings PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets)

if(OSK_WITH_X11)
  add_library(osk_backend_x11
      src/backend/x11/X11Backend.cpp
  )
  target_include_directories(osk_backend_x11 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(osk_backend_x11 PUBLIC
      Qt6::Core
      osk_layout
      PkgConfig::X11
      PkgConfig::XTST
  )
endif()

# Wayland portal backend + composite routing (DBus). Portal/DBus code stays in backend dirs only.
add_library(osk_backend_portal STATIC)
target_sources(osk_backend_portal PRIVATE
    src/backend/wayland/PortalBackend.cpp
    src/backend/CompositeBackend.cpp
)
target_include_directories(osk_backend_portal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_backend_portal PUBLIC
    Qt6::Core
    Qt6::DBus
    osk_backend_interface
    osk_layout
    osk_settings
)
if(OSK_WITH_X11)
  target_link_libraries(osk_backend_portal PUBLIC osk_backend_x11)
  target_compile_definitions(osk_backend_portal PUBLIC OSK_WITH_X11=1)
endif()

add_library(osk_ui
    src/ui/KeyboardWindow.cpp
)
target_include_directories(osk_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_ui PUBLIC
    Qt6::Core Qt6::Gui Qt6::Widgets
    osk_backend_interface osk_layout osk_controller osk_settings
)
if(OSK_WITH_LAYERSHELL AND TARGET LayerShellQt::Interface)
  target_link_libraries(osk_ui PRIVATE LayerShellQt::Interface)
  target_compile_definitions(osk_ui PRIVATE HAVE_LAYERSHELLQT=1)
endif()

add_executable(att-osk
    src/app/main.cpp
)
target_include_directories(att-osk PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
# Installed data location (relocatable via the install prefix) and a dev-tree fallback so
# running from the build directory keeps working without relying on the current directory.
target_compile_definitions(att-osk PRIVATE
    OSK_INSTALL_DATA_DIR="${CMAKE_INSTALL_FULL_DATADIR}/att-osk"
    OSK_SOURCE_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data"
    OSK_VERSION="${PROJECT_VERSION}"
)
target_link_libraries(att-osk PRIVATE
    osk_ui
    osk_layout
    osk_controller
    osk_settings
    osk_backend_portal
)
if(OSK_WITH_X11)
  target_link_libraries(att-osk PRIVATE osk_backend_x11)
endif()

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

if(OSK_BUILD_FUZZERS)
  add_executable(fuzz_layout tests/fuzz_layout.cpp)
  target_include_directories(fuzz_layout PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(fuzz_layout PRIVATE osk_layout)
  target_compile_options(fuzz_layout PRIVATE
      -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer -g)
  target_link_options(fuzz_layout PRIVATE
      -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
endif()

install(TARGETS att-osk RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
# Only the layout data is application data; the desktop entry and the icon have their own
# locations in the XDG hierarchy.
install(DIRECTORY data/layouts/ DESTINATION ${CMAKE_INSTALL_DATADIR}/att-osk/layouts)
install(FILES data/att-osk.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/icons/hicolor/scalable/apps/att-osk.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY docs/ DESTINATION ${CMAKE_INSTALL_DOCDIR}/docs)
