include(FetchContent)
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.17.0
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# settings_test runs everywhere; round_trip_test encodes and decodes for real,
# and skips each codec this platform can't encode (all of them, off Apple).
add_executable(campello_video_tests
    settings_test.cpp
    pixels_test.cpp
    round_trip_test.cpp
)
target_link_libraries(campello_video_tests PRIVATE campello_video GTest::gtest_main)

# Cross-compiled (Android), they run on the device: see README.md.
if(NOT CMAKE_CROSSCOMPILING)
    include(GoogleTest)
    gtest_discover_tests(campello_video_tests DISCOVERY_TIMEOUT 60)
endif()
