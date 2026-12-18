add_library(acbre SHARED
        acbre_config.cpp
        acbre_engine.cpp
        acbre_process_context.cpp
        AcbreJni.cpp
)

target_include_directories(acbre PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_compile_features(acbre PUBLIC cxx_std_17)
target_compile_options(acbre PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)

find_library(acbre-log-lib log)
target_link_libraries(acbre ${acbre-log-lib})

option(ACBRE_BUILD_TESTS "Build standalone ACBRE host tests" OFF)
if (ACBRE_BUILD_TESTS AND NOT ANDROID)
    add_executable(acbre_tests tests/acbre_tests.cpp)
    target_link_libraries(acbre_tests PRIVATE acbre)
    target_compile_options(acbre_tests PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti)
endif()
