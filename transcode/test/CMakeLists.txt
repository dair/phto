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
    HeicNefSupport.cpp
    HeicNefDecode.cpp
    HeicTestUtil.cpp
    HeicFixtures.cpp
    NefFixtures.cpp
    HeicSelectTest.cpp
    HeicProbeTest.cpp
    HeicDecodeTest.cpp
    HeicColourTest.cpp
    HeicErrorTest.cpp
    HeicCancelTest.cpp
    NefSelectTest.cpp
    NefSelectFullTest.cpp
    NefProbeTest.cpp
    NefDecodeTest.cpp
    NefErrorTest.cpp
    NefCancelTest.cpp
    HeicNefEstimateTest.cpp
    PipelineSupport.cpp
    PipelineFixtures.cpp
    PipelineChecks.cpp
    PipelineMatrix.cpp
    PipelineHeicDamage.cpp
    PipelineMatrixTest.cpp
    PipelineHeicNefTest.cpp
    PipelineOrientationTest.cpp
    PipelinePngExactTest.cpp
    PipelineMetadataTest.cpp
    PipelineLimitsTest.cpp
    PipelineEstimateTest.cpp
    PipelineFallbackTest.cpp
    PipelineCancelTest.cpp
    PipelineErrorTest.cpp
    PipelineLeakTest.cpp
    PipelinePlanTest.cpp
    CachePathTest.cpp
    CachePublishTest.cpp
    CacheFaultTest.cpp
    CacheSweepTest.cpp
    CacheEvictTest.cpp
    CacheEntryTest.cpp
    CacheScanRaceTest.cpp
    AdmissionBasicTest.cpp
    AdmissionQueueTest.cpp
    AdmissionShutdownTest.cpp
    NegativeCacheTest.cpp
    SvcUtil.cpp
    FakeJobs.cpp
    SvcEnv.cpp
    ServiceFlightTest.cpp
    ServiceNegativeTest.cpp
    ServiceEagerTest.cpp
    ServiceWarmTest.cpp
    ServiceWarmQueueTest.cpp
    ServiceWarmCancelTest.cpp
    ServiceWarmRealTest.cpp
    ServiceWarmPriorityTest.cpp
    ServiceShutdownTest.cpp
    ServiceMetricsTest.cpp
    ServiceRealTest.cpp
    ServiceSanityTest.cpp
)

# HEIC/NEF tests build HEIC fixtures with libheif and read NEF references with LibRaw directly (same rule).
find_package(libheif REQUIRED)
find_library(TRANSCODE_TEST_LIBRAW_LIBRARY NAMES raw REQUIRED)
find_path(TRANSCODE_TEST_LIBRAW_INCLUDE_DIR libraw/libraw.h REQUIRED)

# Codec tests build fixtures and check outputs with libjpeg/libpng directly (plan 0027 §3 independence rule).
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
target_compile_definitions(transcode_tests PRIVATE
    TRANSCODE_TEST_JPEG="${CMAKE_SOURCE_DIR}/validations/jpeg/test/testimg.jpg"
    TRANSCODE_TEST_PNG="${CMAKE_SOURCE_DIR}/validations/png/test/testimg.png"
    TRANSCODE_TEST_HEIC="${CMAKE_SOURCE_DIR}/validations/heic/test/fixtures/valid.heic"
    TRANSCODE_TEST_NEF="${CMAKE_SOURCE_DIR}/validations/nef/test/fixtures/valid.nef"
)

target_include_directories(transcode_tests
    PRIVATE ${CPPUNIT_INCLUDE_DIRS} ${TRANSCODE_TEST_LIBRAW_INCLUDE_DIR}
)

target_link_libraries(transcode_tests
    PRIVATE
        transcode_lib
        JPEG::JPEG
        PNG::PNG
        heif
        ${TRANSCODE_TEST_LIBRAW_LIBRARY}
        ${CPPUNIT_LIBRARIES}
)

include(CTest)
add_test(NAME transcode_tests COMMAND transcode_tests)
set_tests_properties(transcode_tests PROPERTIES ENVIRONMENT "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp")
