cmake_minimum_required(VERSION 3.20)
project(att-osk VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

# Minimum warning baseline for GCC/Clang. Keep the tree warning-free; packagers can add more.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wpedantic -Wshadow)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)
find_package(Qt6 COMPONENTS DBus)
find_package(PkgConfig REQUIRED)
find_package(LayerShellQt QUIET)

pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
pkg_check_modules(XTST REQUIRED IMPORTED_TARGET xtst)
pkg_check_modules(XKBCOMMON REQUIRED IMPORTED_TARGET xkbcommon)

add_library(osk_layout
    src/layout/LayoutModel.cpp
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

add_library(osk_backend_x11
    src/backend/x11/X11Backend.cpp
)
target_include_directories(osk_backend_x11 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_backend_x11 PUBLIC
    Qt6::Core
    osk_layout
    PkgConfig::X11
    PkgConfig::XTST
    PkgConfig::XKBCOMMON
)

# Wayland portal backend + composite routing (DBus). Portal/DBus code stays in backend dirs only.
add_library(osk_backend_portal STATIC)
target_sources(osk_backend_portal PRIVATE
    src/backend/wayland/PortalBackend.cpp
    src/backend/CompositeBackend.cpp
)
target_include_directories(osk_backend_portal PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
if(TARGET Qt6::DBus)
  target_link_libraries(osk_backend_portal PUBLIC
      Qt6::Core
      Qt6::DBus
      osk_layout
      osk_settings
      osk_backend_x11
  )
else()
  message(FATAL_ERROR "Qt6::DBus required for Wayland portal backend (step 3b)")
endif()

add_library(osk_ui
    src/ui/KeyboardWindow.cpp
)
target_include_directories(osk_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(osk_ui PUBLIC
    Qt6::Core Qt6::Gui Qt6::Widgets
    osk_layout osk_controller osk_settings
)
if(TARGET LayerShellQt::Interface)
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
)
target_link_libraries(att-osk PRIVATE
    osk_ui
    osk_layout
    osk_controller
    osk_settings
    osk_backend_x11
    osk_backend_portal
)

include(CTest)
if(BUILD_TESTING)
  add_subdirectory(tests)
endif()

install(TARGETS att-osk RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(DIRECTORY data/ DESTINATION ${CMAKE_INSTALL_DATADIR}/att-osk)
install(FILES LICENSE README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(DIRECTORY docs/ DESTINATION ${CMAKE_INSTALL_DOCDIR}/docs)
