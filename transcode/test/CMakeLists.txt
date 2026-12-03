cmake_minimum_required(VERSION 3.28)

find_package(PkgConfig QUIET)

# Try to find CppUnit via pkg-config first, then plain find_library
set(CPPUNIT_FOUND FALSE)

if(PkgConfig_FOUND)
    pkg_check_modules(CPPUNIT QUIET cppunit)
    if(CPPUNIT_FOUND)
        set(CPPUNIT_INCLUDE_DIRS ${CPPUNIT_INCLUDE_DIRS})
        set(CPPUNIT_LIBRARIES    ${CPPUNIT_LIBRARIES})
    endif()
endif()

if(NOT CPPUNIT_FOUND)
    find_library(CPPUNIT_LIB NAMES cppunit)
    find_path(CPPUNIT_INCLUDE_DIR cppunit/TestFixture.h)
    if(CPPUNIT_LIB AND CPPUNIT_INCLUDE_DIR)
        set(CPPUNIT_FOUND TRUE)
        set(CPPUNIT_LIBRARIES    ${CPPUNIT_LIB})
        set(CPPUNIT_INCLUDE_DIRS ${CPPUNIT_INCLUDE_DIR})
    endif()
endif()

if(NOT CPPUNIT_FOUND)
    message(STATUS "CppUnit not found — skipping transcode_tests target")
    return()
endif()

add_executable(transcode_tests
    Main.cpp
    Support.cpp
    DecisionTableTest.cpp
    DecisionRulesTest.cpp
    AcceptNegotiationTest.cpp
    AcceptRulingsTest.cpp
    BrowserAcceptTest.cpp
    AcceptRobustnessTest.cpp
    AcceptHostileInputTest.cpp
    ParamParsingTest.cpp
    NegotiateRequestTest.cpp
    SanityTest.cpp
    PixelSanityTest.cpp
    PixelSupport.cpp
    PixelFixtures.cpp
    TiffFixtures.cpp
    TargetSizeTest.cpp
    ResamplerSizeTest.cpp
    ResamplerQualityTest.cpp
    ResamplerAlphaTest.cpp
    ResamplerStreamingTest.cpp
    ResamplerErrorTest.cpp
    OrientationTest.cpp
    ExifTest.cpp
    ExifMalformedTest.cpp
    CodecSanityTest.cpp
    CodecSupport.cpp
    CodecFixtures.cpp
    RawJpeg.cpp
    RawPng.cpp
    RawPngSpec.cpp
    JpegScaleTest.cpp
    JpegDecodeTest.cpp
    JpegProbeTest.cpp
    JpegEncodeTest.cpp
    JpegMetadataTest.cpp
    PngDecodeTest.cpp
    PngProbeTest.cpp
    PngEncodeTest.cpp
    CodecErrorTest.cpp
    CodecCancelTest.cpp
    CodecEstimateTest.cpp
)

# Codec tests build fixtures and check outputs with libjpeg/libpng directly (plan 0027 §3 independence rule).
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
target_compile_definitions(transcode_tests PRIVATE
    TRANSCODE_TEST_JPEG="${CMAKE_SOURCE_DIR}/validations/jpeg/test/testimg.jpg"
    TRANSCODE_TEST_PNG="${CMAKE_SOURCE_DIR}/validations/png/test/testimg.png"
)

target_include_directories(transcode_tests
    PRIVATE ${CPPUNIT_INCLUDE_DIRS}
)

target_link_libraries(transcode_tests
    PRIVATE
        transcode_lib
        JPEG::JPEG
        PNG::PNG
        ${CPPUNIT_LIBRARIES}
)

include(CTest)
add_test(NAME transcode_tests COMMAND transcode_tests)
