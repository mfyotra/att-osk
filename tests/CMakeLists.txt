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
