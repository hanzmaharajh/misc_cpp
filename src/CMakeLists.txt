# Boost is used by the public headers (algorithm.h), so it is a usage
# requirement of misc_lib. The project's warning and sanitizer settings are
# not: they stay private, so that they don't leak into code that links
# misc_lib.
if (MISC_ENABLE_HEADER_ONLY)
    add_library(misc_lib INTERFACE)
    target_compile_definitions(misc_lib INTERFACE MISC_HEADER_ONLY)
    target_include_directories(misc_lib INTERFACE .)
    target_compile_features(misc_lib INTERFACE cxx_std_17)
    target_link_libraries(misc_lib INTERFACE Boost::headers)
else()
    add_library(misc_lib
        misc/file.cpp
    )
    target_include_directories(misc_lib PUBLIC .)
    target_compile_features(misc_lib PUBLIC cxx_std_17)
    target_link_libraries(misc_lib
        PUBLIC
            Boost::headers
        PRIVATE
            project_options
            project_warnings
    )
endif()
