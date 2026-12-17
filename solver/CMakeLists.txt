add_library(roster src/instance.cpp src/roster.cpp src/scorer.cpp src/greedy.cpp src/hill_climb.cpp src/replan.cpp src/tabu.cpp)
target_include_directories(roster PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(roster PRIVATE roster_options)

add_executable(roster_cli app/roster_cli.cpp)
set_target_properties(roster_cli PROPERTIES OUTPUT_NAME roster RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR})
target_link_libraries(roster_cli PRIVATE roster roster_options)

if(ROSTER_BUILD_TESTS)
  add_subdirectory(tests)
endif()
if(ROSTER_BUILD_BENCHMARKS)
  add_subdirectory(bench)
endif()
