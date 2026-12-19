cmake_minimum_required(VERSION 3.22.1)

project(
    campello_video
    VERSION 0.5.0
    DESCRIPTION "Video files: ProRes, H.264 and HEVC through the platform's own encoders; QuickTime Animation everywhere"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(CAMPELLO_VIDEO_BUILD_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})
option(CAMPELLO_VIDEO_INSTALL "Generate install targets" ${PROJECT_IS_TOP_LEVEL})

# Apple platforms encode through AVFoundation (Objective-C++). A consumer
# that also uses Objective-C++ should enable OBJCXX in its own top-level
# project first: enabling a language inside FetchContent can fail there.
if(APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
endif()

# ── Library ──────────────────────────────────────────────────────────────────
add_library(campello_video
    src/video.cpp
    src/video_io.cpp
    # QuickTime Animation: this library's own, the same on every platform.
    src/quicktime/animation_codec.cpp
    src/quicktime/animation_io.cpp
    src/quicktime/movie.cpp
)
add_library(campello::video ALIAS campello_video)

if(APPLE)
    target_sources(campello_video PRIVATE
        src/avfoundation/video_writer.mm
        src/avfoundation/video_reader.mm
    )
    target_compile_options(campello_video PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_link_libraries(campello_video PRIVATE
        "-framework AVFoundation"
        "-framework CoreMedia"
        "-framework CoreVideo"
        "-framework Foundation"
        "-framework VideoToolbox"
    )
elseif(WIN32)
    # Media Foundation: H.264 and HEVC in MPEG-4, reading MPEG-4 and QuickTime.
    target_sources(campello_video PRIVATE
        src/mediafoundation/video_writer.cpp
        src/mediafoundation/video_reader.cpp
    )
    target_link_libraries(campello_video PRIVATE mfplat mfreadwrite mfuuid ole32)
elseif(ANDROID)
    # MediaCodec and MediaMuxer, through the NDK: H.264 and HEVC in MPEG-4.
    if(ANDROID_PLATFORM_LEVEL AND ANDROID_PLATFORM_LEVEL LESS 28)
        message(FATAL_ERROR "campello_video needs Android 9 (minSdk 28) or later")
    endif()
    target_sources(campello_video PRIVATE
        src/mediacodec/video_writer.cpp
        src/mediacodec/video_reader.cpp
    )
    target_link_libraries(campello_video PRIVATE mediandk)
else()
    target_sources(campello_video PRIVATE src/unsupported/video_unsupported.cpp)
endif()

target_include_directories(campello_video PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/inc>
    $<INSTALL_INTERFACE:include>
)
target_compile_features(campello_video PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(campello_video PRIVATE /W4 /permissive-)
else()
    target_compile_options(campello_video PRIVATE
        -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
        -Wnon-virtual-dtor -Woverloaded-virtual -Wdouble-promotion -Wimplicit-fallthrough
    )
    # C++ sources only: Objective-C++ needs C casts (__bridge). Per source, as
    # the Xcode generator applies $<COMPILE_LANGUAGE> to every file.
    set_source_files_properties(src/video.cpp src/video_io.cpp src/unsupported/video_unsupported.cpp
                                src/quicktime/animation_codec.cpp src/quicktime/animation_io.cpp
                                src/quicktime/movie.cpp
                                src/mediacodec/video_writer.cpp src/mediacodec/video_reader.cpp
                                PROPERTIES COMPILE_OPTIONS -Wold-style-cast)
endif()

# ── Tests ────────────────────────────────────────────────────────────────────
if(CAMPELLO_VIDEO_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# ── Install ──────────────────────────────────────────────────────────────────
if(CAMPELLO_VIDEO_INSTALL)
    include(GNUInstallDirs)
    install(TARGETS campello_video EXPORT campello_video-targets
            INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(DIRECTORY inc/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT campello_video-targets FILE campello_video-targets.cmake NAMESPACE campello::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/campello_video)
endif()
