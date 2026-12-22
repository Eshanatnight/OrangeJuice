include(Catch)

add_executable(orange_juice_tests
    orange_core_tests.cpp
    "${CMAKE_SOURCE_DIR}/src/gui/app_settings.cpp"
)
target_include_directories(orange_juice_tests
    PRIVATE
        "${CMAKE_SOURCE_DIR}/src/gui"
)
target_link_libraries(orange_juice_tests
    PRIVATE
        orange_juice_core
        nlohmann_json::nlohmann_json
        Catch2::Catch2WithMain
)
target_compile_definitions(orange_juice_tests
    PRIVATE
        ORANGE_TEST_RESOURCES_DIR="${CMAKE_SOURCE_DIR}/tests/resources"
)
orange_set_project_warnings(orange_juice_tests)
orange_configure_sanitizers(orange_juice_tests)
orange_configure_lto(orange_juice_tests)

catch_discover_tests(orange_juice_tests)
