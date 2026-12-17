add_executable(roster_tests test_instance.cpp test_scorer.cpp test_delta.cpp test_search.cpp test_tabu.cpp test_replan.cpp)
target_link_libraries(roster_tests PRIVATE roster roster_options GTest::gtest_main)
target_compile_definitions(roster_tests PRIVATE ROSTER_TEST_DATA_DIR="${PROJECT_SOURCE_DIR}/tests/data")

include(GoogleTest)
gtest_discover_tests(roster_tests)
