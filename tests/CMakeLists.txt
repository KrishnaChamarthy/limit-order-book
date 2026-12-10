find_package(GTest REQUIRED)

add_executable(run_tests
    test_engine.cpp
    test_order_index.cpp
    test_differential.cpp
    test_level_bitmap.cpp
)

# Link the core library and Google Test
target_link_libraries(run_tests PRIVATE core_engine GTest::gtest_main)

# Register the tests with CTest
include(GoogleTest)
gtest_discover_tests(run_tests)

# Standalone allocation-counting check (replaces global operator new).
add_executable(alloc_test alloc_test.cpp)
target_link_libraries(alloc_test PRIVATE core_engine)
add_test(NAME NoHeapAllocationOnHotPath COMMAND alloc_test)
