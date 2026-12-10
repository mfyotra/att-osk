find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test)

add_executable(test_layout
    test_layout.cpp
)
target_include_directories(test_layout PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_layout PRIVATE
    OSK_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/layouts"
)
target_link_libraries(test_layout PRIVATE Qt6::Core Qt6::Test osk_layout)
add_test(NAME layout COMMAND test_layout)

add_executable(test_rendering
    test_rendering.cpp
)
target_include_directories(test_rendering PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_rendering PRIVATE
    OSK_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/layouts"
)
target_link_libraries(test_rendering PRIVATE Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test osk_ui osk_layout osk_controller osk_settings)
add_test(NAME rendering COMMAND test_rendering)
set_tests_properties(rendering PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_backend
    test_backend.cpp
)
target_include_directories(test_backend PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_backend PRIVATE Qt6::Core Qt6::Test)
add_test(NAME backend COMMAND test_backend)

add_executable(test_controller
    test_controller.cpp
)
target_include_directories(test_controller PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_controller PRIVATE Qt6::Core Qt6::Test osk_controller)
add_test(NAME controller COMMAND test_controller)

add_executable(test_settings
    test_settings.cpp
)
target_include_directories(test_settings PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_settings PRIVATE Qt6::Core Qt6::Test osk_settings)
add_test(NAME settings COMMAND test_settings)

add_executable(test_selfcheck
    test_selfcheck.cpp
)
target_include_directories(test_selfcheck PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_selfcheck PRIVATE
    OSK_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/layouts"
)
target_link_libraries(test_selfcheck PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test
    osk_ui osk_layout osk_controller osk_settings
)
add_test(NAME selfcheck COMMAND test_selfcheck)
set_tests_properties(selfcheck PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable(test_modepolicy
    test_modepolicy.cpp
)
target_include_directories(test_modepolicy PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_modepolicy PRIVATE Qt6::Core Qt6::Test osk_backend_interface)
add_test(NAME modepolicy COMMAND test_modepolicy)

add_executable(test_random_layouts
    test_random_layouts.cpp
)
target_include_directories(test_random_layouts PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_link_libraries(test_random_layouts PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test
    osk_ui osk_layout osk_controller osk_settings
)
add_test(NAME randomlayouts COMMAND test_random_layouts)
set_tests_properties(randomlayouts PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# Integration test: opt-in through tools/portal-check.sh because it needs a private
# session bus (dbus-run-session).
add_executable(test_portal
    test_portal.cpp
)
target_include_directories(test_portal PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_portal PRIVATE
    OSK_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/.."
)
target_link_libraries(test_portal PRIVATE
    Qt6::Core Qt6::Test Qt6::DBus
    osk_backend_portal osk_settings
)

if(OSK_WITH_X11)
add_executable(test_x11
    test_x11.cpp
)
target_include_directories(test_x11 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
target_compile_definitions(test_x11 PRIVATE
    OSK_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/layouts"
)
target_link_libraries(test_x11 PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Test
    osk_ui osk_layout osk_controller osk_settings
    osk_backend_portal osk_backend_x11
)
# Integration test: opt-in through tools/x11-check.sh so the default ctest stays
# headless and never needs a display server.
endif()
