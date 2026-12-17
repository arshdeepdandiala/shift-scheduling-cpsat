add_executable(roster_bench bench_moves.cpp)
target_link_libraries(roster_bench PRIVATE roster roster_options benchmark::benchmark_main)
