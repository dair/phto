cmake_minimum_required(VERSION 3.28)

add_executable(imagestore main.cpp ErrorFile.cpp ProgressReporter.cpp ResultLog.cpp SlotTracker.cpp MemoryReporter.cpp)

option(MEMORY_TRACE "Enable memory allocation tracing (OFF by default)" OFF)
if(MEMORY_TRACE)
    target_sources(imagestore PRIVATE MemoryTrace.cpp)
    target_compile_definitions(imagestore PRIVATE MEMORY_TRACE)
endif()

target_include_directories(imagestore PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(imagestore PRIVATE libimager config_lib)

# ---------------------------------------------------------------------------
# Install rules (component `imagestore`, packaged by cmake/Packaging.cmake)
# ---------------------------------------------------------------------------
include(GNUInstallDirs)
set(IMAGESTORE_DOCDIR "${CMAKE_INSTALL_DATAROOTDIR}/doc/imagestore")

install(TARGETS imagestore
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    COMPONENT imagestore)
install(FILES "${CMAKE_SOURCE_DIR}/LICENSE"
    DESTINATION "${IMAGESTORE_DOCDIR}"
    RENAME copyright
    COMPONENT imagestore)
install(FILES
        "${CMAKE_SOURCE_DIR}/docs/user/imagestore-cli.md"
        "${CMAKE_SOURCE_DIR}/docs/user/configuration.md"
    DESTINATION "${IMAGESTORE_DOCDIR}"
    COMPONENT imagestore)
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/imagestore.toml.example"
    DESTINATION "${IMAGESTORE_DOCDIR}/examples"
    RENAME imagestore.toml
    COMPONENT imagestore)

# ---------------------------------------------------------------------------
# CLI tests (shell script, no external test framework needed)
# ---------------------------------------------------------------------------
enable_testing()

set(IMAGESTORE_BIN "${CMAKE_BINARY_DIR}/imagestore/imagestore")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test/test_cli.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_cli.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_cli.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME imagestore_cli_tests
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_cli.sh"
)

# ---------------------------------------------------------------------------
# Memory regression test (Valgrind): runs if valgrind is found on PATH.
# Verifies zero definite/indirect leaks in two scenarios:
#   1. new-file import  (exercises coroutine frame paths A, B, C)
#   2. duplicate import (exercises coroutine frame path A)
# Any definite/indirect leak causes CTest to report FAIL.
# ---------------------------------------------------------------------------
find_program(VALGRIND valgrind)

if(VALGRIND)
    set(VALGRIND_BIN "${VALGRIND}")
    set(VALGRIND_SUPP "${CMAKE_CURRENT_SOURCE_DIR}/../valgrind.supp")
    set(JPEG_FIXTURE
        "${CMAKE_CURRENT_SOURCE_DIR}/../validations/jpeg/test/testimg.jpg")
    set(PNG_FIXTURE
        "${CMAKE_CURRENT_SOURCE_DIR}/../validations/png/test/testimg.png")

    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/test/test_memcheck.sh.in"
        "${CMAKE_CURRENT_BINARY_DIR}/test_memcheck.sh"
        @ONLY
    )

    file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_memcheck.sh"
        PERMISSIONS
            OWNER_READ OWNER_WRITE OWNER_EXECUTE
            GROUP_READ GROUP_EXECUTE
            WORLD_READ WORLD_EXECUTE
    )

    add_test(
        NAME imagestore_memcheck
        COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_memcheck.sh"
    )

    # Give Valgrind enough time — each scenario takes ~5 s on a dev machine.
    set_tests_properties(imagestore_memcheck PROPERTIES TIMEOUT 120)

    message(STATUS "Valgrind found (${VALGRIND}) — imagestore_memcheck test enabled")
else()
    message(STATUS "Valgrind not found — imagestore_memcheck test skipped")
endif()

# ---------------------------------------------------------------------------
# CPPUnit unit tests for SlotTracker, ResultLog, and DisplayMode components
# ---------------------------------------------------------------------------
find_library(CPPUNIT_LIB cppunit)
find_path(CPPUNIT_INCLUDE cppunit/TestFixture.h)

if(CPPUNIT_LIB AND CPPUNIT_INCLUDE)
    add_executable(imagestore_output_tests
        test/OutputTest.cpp
        SlotTracker.cpp
        ResultLog.cpp
    )

    target_include_directories(imagestore_output_tests PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/.."
        "${CPPUNIT_INCLUDE}"
    )

    target_link_libraries(imagestore_output_tests PRIVATE "${CPPUNIT_LIB}")

    add_test(
        NAME imagestore_output_tests
        COMMAND imagestore_output_tests
    )
else()
    message(STATUS "CppUnit not found — skipping imagestore_output_tests")
endif()

# ---------------------------------------------------------------------------
# Streaming-step test: --dry-run output unchanged and memory-bounded for a
# 200 MB file (peak RSS via getrusage), plus the same for a real import.
# ---------------------------------------------------------------------------
set(JPEG_FIXTURE "${CMAKE_SOURCE_DIR}/validations/jpeg/test/testimg.jpg")
set(MOV_FIXTURE "${CMAKE_SOURCE_DIR}/validations/mov/test/fixtures/valid.mov")
set(HEIC_FIXTURE "${CMAKE_SOURCE_DIR}/validations/heic/test/fixtures/valid.heic")
set(AAE_FIXTURE "${CMAKE_SOURCE_DIR}/validations/aae/test/fixtures/valid.aae")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test/test_dryrun_streaming.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_dryrun_streaming.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_dryrun_streaming.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME imagestore_dryrun_streaming_tests
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_dryrun_streaming.sh"
)

set_tests_properties(imagestore_dryrun_streaming_tests PROPERTIES TIMEOUT 300)

# Plan 0018 guard: ~40 distinct HEIC imports at --jobs 1 must stay under 400 MiB
# peak RSS (glibc malloc arena cap, imager/MallocTuning.h).
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test/test_heic_rss.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_heic_rss.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_heic_rss.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME imagestore_heic_rss_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_heic_rss.sh"
)

set_tests_properties(imagestore_heic_rss_test PROPERTIES TIMEOUT 120)

# Plan 0024: CLI journeys participate in selectable E2E regression runs.
set_tests_properties(imagestore_cli_tests imagestore_dryrun_streaming_tests
                     imagestore_heic_rss_test PROPERTIES
    SKIP_RETURN_CODE 77 LABELS "e2e;regression")
