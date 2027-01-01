find_package(GTest CONFIG REQUIRED)

set(MISC_TEST_CPP_FILES
    algorithm_test.cpp
    algorithm_regression_test.cpp
    algorithm_odr_test.cpp
    allocated_storages_test.cpp
    allocated_storages_regression_test.cpp
    array_of_optional_test.cpp
    array_of_optional_regression_test.cpp
    array_of_variant_regression_test.cpp
    comp_element_test.cpp
    compact_int_array_test.cpp
    compact_int_array_regression_test.cpp
    component_table_test.cpp
    component_table_regression_test.cpp
    dense_index_map_test.cpp
    dense_index_map_regression_test.cpp
    exception_safety_test.cpp
    iterator_test.cpp
    iterator_regression_test.cpp
    iterator_arrow_test.cpp
    log2_test.cpp
    minmax_heap_test.cpp
    minmax_heap_regression_test.cpp
    misc_regression_test.cpp
    pack_manipulation_test.cpp
    semaphore_test.cpp
    size_aware_cache_test.cpp
    size_aware_cache_regression_test.cpp
    strong_arithmetic_types_test.cpp
    tagged_ptr_test.cpp
    tagged_ptr_regression_test.cpp
    test.cpp
    vector_of_optional_test.cpp
    vector_of_optional_regression_test.cpp
    variant_array_test.cpp
)

if (NOT MISC_ENABLE_HEADER_ONLY)
    list(APPEND MISC_TEST_CPP_FILES
        file_test.cpp
        file_regression_test.cpp
    )
endif()

add_executable(tests ${MISC_TEST_CPP_FILES})

target_link_libraries(tests
    PRIVATE
        project_options
        project_warnings
        GTest::gtest
        GTest::gmock
        GTest::gtest_main
        misc_lib
)

add_test(NAME unit_tests COMMAND tests)

# Check that every public header compiles on its own, with nothing included
# before it. One generated source file per header.
file(GLOB MISC_HEADERS CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/src/misc/*.h)
set(MISC_HEADER_CHECK_FILES "")
foreach(header ${MISC_HEADERS})
    get_filename_component(name ${header} NAME_WE)
    set(check_file ${CMAKE_CURRENT_BINARY_DIR}/header_checks/${name}.cpp)
    set(content "#include <misc/${name}.h>\n")
    # Only rewrite when it changes, so reconfiguring doesn't force a rebuild.
    set(old_content "")
    if(EXISTS ${check_file})
        file(READ ${check_file} old_content)
    endif()
    if(NOT old_content STREQUAL content)
        file(WRITE ${check_file} "${content}")
    endif()
    list(APPEND MISC_HEADER_CHECK_FILES ${check_file})
endforeach()
add_library(header_checks OBJECT ${MISC_HEADER_CHECK_FILES})
target_link_libraries(header_checks
    PRIVATE
        project_options
        project_warnings
        misc_lib
)
add_dependencies(tests header_checks)
