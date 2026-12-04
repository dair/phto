# server/test/CMakeLists.txt — E1 smoke test: GET /health + graceful SIGTERM
#
# Mirrors the configure_file + add_test shell-test pattern from
# imagestore/CMakeLists.txt and imageradmin/CMakeLists.txt.

cmake_minimum_required(VERSION 3.28)

# Guard: skip if curl is not present (the script also guards itself at runtime).
find_program(CURL_PROGRAM curl)
if(NOT CURL_PROGRAM)
    message(STATUS "curl not found — server_health_test will self-skip at runtime")
endif()

# configure_file does NOT evaluate generator expressions, so we inject the
# binary path via the known output location (same pattern imagestore uses:
# "${CMAKE_BINARY_DIR}/imagestore/imagestore").
set(IMAGERD_BIN "${CMAKE_BINARY_DIR}/server/imagerd")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_health.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_health.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_health.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_health_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_health.sh"
)

# Allow enough time for daemon startup + poll + shutdown.
set_tests_properties(server_health_test PROPERTIES TIMEOUT 60)

# ---- server_auth_test — F1 Bearer-token auth end-to-end (shell script) ----

set(IMAGERADMIN_BIN "${CMAKE_BINARY_DIR}/imageradmin/imageradmin")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_auth.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_auth.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_auth.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_auth_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_auth.sh"
)

# Allow time for daemon startup + all auth round-trips + shutdown.
set_tests_properties(server_auth_test PROPERTIES TIMEOUT 90)

# ---- server_authz_test — F2 requireAdmin/GET /users, throttle, /auth/password ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_authz.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_authz.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_authz.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_authz_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_authz.sh"
)

# Allow time for daemon startup, 5 throttle requests, all assertion round-trips + shutdown.
set_tests_properties(server_authz_test PROPERTIES TIMEOUT 120)

# ---- server_json_tests — CPPUnit tests for server/Json.{h,cpp} (E2) --------

find_package(PkgConfig QUIET)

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
    message(STATUS "CppUnit not found — skipping server_json_tests target")
else()
    add_executable(server_json_tests "${CMAKE_CURRENT_SOURCE_DIR}/JsonTest.cpp")

    target_include_directories(server_json_tests
        PRIVATE ${CPPUNIT_INCLUDE_DIRS}
    )

    target_link_libraries(server_json_tests
        PRIVATE
            server_lib
            ${CPPUNIT_LIBRARIES}
    )

    include(CTest)
    add_test(NAME server_json_tests COMMAND server_json_tests)

    # ClientIp: trusted-proxy CIDR matching + X-Forwarded-For resolution
    add_executable(server_clientip_tests "${CMAKE_CURRENT_SOURCE_DIR}/ClientIpTest.cpp")
    target_include_directories(server_clientip_tests PRIVATE ${CPPUNIT_INCLUDE_DIRS})
    target_link_libraries(server_clientip_tests PRIVATE server_lib ${CPPUNIT_LIBRARIES})
    add_test(NAME server_clientip_tests COMMAND server_clientip_tests)
endif()

# ---- server_items_test — G1 PUT /items + GET /items/{id} (shell script) ----

set(JPEG_FIXTURE "${CMAKE_SOURCE_DIR}/validations/jpeg/test/testimg.jpg")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_items.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_items.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_items.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_items_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_items.sh"
)

set_tests_properties(server_items_test PROPERTIES TIMEOUT 90)

# ---- server_content_test — G3 GET /items/{id}/content (Range/ETag) + DELETE (shell script) ----

set(MOV_FIXTURE "${CMAKE_SOURCE_DIR}/validations/mov/test/fixtures/valid.mov")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_content.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_content.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_content.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_content_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_content.sh"
)

set_tests_properties(server_content_test PROPERTIES TIMEOUT 90)

# ---- server_list_test — G2 GET /items listing (filters, untagged, pagination) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_list.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_list.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_list.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_list_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_list.sh"
)

set_tests_properties(server_list_test PROPERTIES TIMEOUT 120)

# ---- server_item_tags_test — H1 per-item tag routes (GET/PUT/POST/DELETE) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_item_tags.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_item_tags.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_item_tags.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_item_tags_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_item_tags.sh"
)

set_tests_properties(server_item_tags_test PROPERTIES TIMEOUT 120)

# ---- server_tags_test — H2 global tag routes (GET/POST /tags, DELETE /tags/{name}) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_tags.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_tags.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_tags.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_tags_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_tags.sh"
)

set_tests_properties(server_tags_test PROPERTIES TIMEOUT 120)

# ---- server_users_test — I1 admin user management (/users CRUD + last-admin guard) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_users.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_users.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_users.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_users_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_users.sh"
)

set_tests_properties(server_users_test PROPERTIES TIMEOUT 120)

# ---- server_hardening_test — J1 headers, /stats, validation, body cap, throttle ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_hardening.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_hardening.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_hardening.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_hardening_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_hardening.sh"
)

set_tests_properties(server_hardening_test PROPERTIES TIMEOUT 180)

# ---- server_tls_test — J2 native TLS smoke test (self-signed cert via openssl CLI) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_tls.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_tls.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_tls.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_tls_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_tls.sh"
)

# Exit 77 = openssl/curl missing → ctest reports "Skipped".
set_tests_properties(server_tls_test PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)

# ---- server_api_test — J3 full end-to-end API journey (two targets, plain HTTP) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_api.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_api.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_api.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_api_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_api.sh"
)

set_tests_properties(server_api_test PROPERTIES TIMEOUT 120)

# ---- server_fixups_test — post-0022 fix-ups: startup errors, SIGTERM drain, /auth/password throttle ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_fixups.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_fixups.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_fixups.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_fixups_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_fixups.sh"
)

set_tests_properties(server_fixups_test PROPERTIES TIMEOUT 240)

# ---- server_loose_ends_test — bounded uploads (413/spool), trusted proxies/XFF, access log, timing knobs ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_loose_ends.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_loose_ends.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_loose_ends.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_loose_ends_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_loose_ends.sh"
)

set_tests_properties(server_loose_ends_test PROPERTIES TIMEOUT 300)

# ---- server_drain_test — graceful shutdown drain: in-flight uploads finish, late requests 503, exit 0/3 (ports 19700–19719) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_drain.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_drain.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_drain.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_drain_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_drain.sh"
)

set_tests_properties(server_drain_test PROPERTIES TIMEOUT 240 SKIP_RETURN_CODE 77)

# ---- server_streaming_mem_test — bounded ingest memory in imagerd for a 200 MB upload (ports 19620–19639) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_streaming_mem.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_streaming_mem.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_streaming_mem.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_streaming_mem_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_streaming_mem.sh"
)

set_tests_properties(server_streaming_mem_test PROPERTIES TIMEOUT 300)

# ---- server_metrics_test — /stats admin sections, /metrics Prometheus exposition (ports 19640–19659) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_metrics.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_metrics.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_metrics.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_metrics_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_metrics.sh"
)

set_tests_properties(server_metrics_test PROPERTIES TIMEOUT 180)

# ---- server_access_log_json_test — JSON access log + X-Request-Id (ports 19660–19679) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_access_log_json.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_access_log_json.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_access_log_json.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_access_log_json_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_access_log_json.sh"
)

set_tests_properties(server_access_log_json_test PROPERTIES TIMEOUT 240)

# ---- server_heic_test — truncated HEIC → 400 BrokenFile, valid/duplicate HEIC (ports 19680–19699) ----

set(HEIC_FIXTURE "${CMAKE_SOURCE_DIR}/validations/heic/test/fixtures/valid.heic")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_heic.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_heic.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_heic.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_heic_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_heic.sh"
)

set_tests_properties(server_heic_test PROPERTIES TIMEOUT 120)

# ---- server_aae_sidecars_test — AAE sidecar collision fix, end to end (shell script) ----

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/test_aae_sidecars.sh.in"
    "${CMAKE_CURRENT_BINARY_DIR}/test_aae_sidecars.sh"
    @ONLY
)

file(CHMOD "${CMAKE_CURRENT_BINARY_DIR}/test_aae_sidecars.sh"
    PERMISSIONS
        OWNER_READ OWNER_WRITE OWNER_EXECUTE
        GROUP_READ GROUP_EXECUTE
        WORLD_READ WORLD_EXECUTE
)

add_test(
    NAME server_aae_sidecars_test
    COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_aae_sidecars.sh"
)

set_tests_properties(server_aae_sidecars_test PROPERTIES TIMEOUT 120)

# Plan 0024: standalone process journeys; port blocks documented in each script.
set(IMAGESTORE_BIN "${CMAKE_BINARY_DIR}/imagestore/imagestore")
set(NEF_FIXTURE "${CMAKE_SOURCE_DIR}/validations/nef/test/fixtures/valid.nef")
set(PNG_FIXTURE "${CMAKE_SOURCE_DIR}/validations/png/test/testimg.png")
set(AAE_FIXTURE "${CMAKE_SOURCE_DIR}/validations/aae/test/fixtures/valid.aae")
foreach(journey storage_faults interop persistence concurrency formats lifecycle_e2e resource_soak)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/test_${journey}.sh.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/test_${journey}.sh" @ONLY)
    add_test(NAME server_${journey}_test
             COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_${journey}.sh")
    set_tests_properties(server_${journey}_test PROPERTIES
        TIMEOUT 240 SKIP_RETURN_CODE 77 LABELS "e2e;regression")
endforeach()
add_test(NAME server_resource_extended_test
         COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/test_resource_soak.sh" extended)
set_tests_properties(server_resource_extended_test PROPERTIES
    TIMEOUT 600 SKIP_RETURN_CODE 77 LABELS "e2e;extended")
# Preserve each existing test's timeout while making missing-tool skips visible.
get_property(server_tests DIRECTORY PROPERTY TESTS)
foreach(test_name IN LISTS server_tests)
    if(NOT test_name MATCHES "(json_tests|clientip_tests|resource_extended_test)$")
        set_tests_properties(${test_name} PROPERTIES
            SKIP_RETURN_CODE 77 LABELS "e2e;regression")
    endif()
endforeach()
set_property(TEST server_api_test server_interop_test server_persistence_test
             APPEND PROPERTY LABELS smoke)
set_property(TEST server_storage_faults_test APPEND PROPERTY LABELS fault)

# Hash-check the real corpus before any new process journey is launched.
find_program(E2E_PYTHON python3)
if(E2E_PYTHON)
    add_test(NAME server_fixture_manifest_test
             COMMAND "${E2E_PYTHON}" "${CMAKE_CURRENT_SOURCE_DIR}/check_e2e_fixtures.py"
                     "${CMAKE_SOURCE_DIR}")
else()
    add_test(NAME server_fixture_manifest_test
             COMMAND bash -c "echo 'SKIP: python3 missing'; exit 77")
endif()
set_tests_properties(server_fixture_manifest_test PROPERTIES
    TIMEOUT 10 SKIP_RETURN_CODE 77 LABELS "e2e;smoke;regression;extended;fault"
    FIXTURES_SETUP e2e_corpus)
foreach(journey storage_faults interop persistence concurrency formats lifecycle_e2e resource_soak resource_extended)
    set_tests_properties(server_${journey}_test PROPERTIES FIXTURES_REQUIRED e2e_corpus)
endforeach()

# Plan0025: follow-up failure windows, admission and media coverage.
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_package(libheif REQUIRED)
add_executable(e2e_media_fixtures E2eMediaFixtures.cpp)
target_link_libraries(e2e_media_fixtures PRIVATE JPEG::JPEG PNG::PNG heif)
set(MEDIA_FIXTURE_BIN "${CMAKE_CURRENT_BINARY_DIR}/e2e_media_fixtures")
add_executable(e2e_mutable_source_driver mutable_source_driver.cpp)
target_link_libraries(e2e_mutable_source_driver PRIVATE libimager)
set(MUTABLE_SOURCE_DRIVER "${CMAKE_CURRENT_BINARY_DIR}/e2e_mutable_source_driver")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_library(e2e_fault_io SHARED fault_io.c)
    target_link_libraries(e2e_fault_io PRIVATE ${CMAKE_DL_LIBS})
    set(FAULT_IO_LIB "${CMAKE_CURRENT_BINARY_DIR}/libe2e_fault_io.so")
endif()
function(phto_followup_test name source labels timeout)
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${source}"
                       "${CMAKE_CURRENT_BINARY_DIR}/${name}.sh" @ONLY)
        add_test(NAME ${name} COMMAND bash "${CMAKE_CURRENT_BINARY_DIR}/${name}.sh" ${ARGN})
        set_tests_properties(${name} PROPERTIES TIMEOUT ${timeout}
            SKIP_RETURN_CODE 77 LABELS "e2e;${labels}" FIXTURES_REQUIRED e2e_corpus)
endfunction()
phto_followup_test(server_sidecar_faults_test test_sidecar_faults.sh.in "regression;fault" 240)
phto_followup_test(server_pairing_matrix_test test_pairing_matrix.sh.in regression 180)
phto_followup_test(server_auth_admission_test test_auth_admission.sh.in regression 240)
phto_followup_test(server_transfer_failures_test test_transfer_failures.sh.in regression 300)
phto_followup_test(server_transfer_extended_test test_transfer_failures.sh.in extended 600 extended)
phto_followup_test(server_raw_protocol_test test_raw_protocol.sh.in regression 240)
phto_followup_test(server_data_recovery_test test_data_recovery.sh.in "regression;fault" 300)
phto_followup_test(server_media_limits_test test_media_followup.sh.in regression 240 limits)
phto_followup_test(server_media_corpus_test test_media_followup.sh.in "extended;media" 600 corpus)
phto_followup_test(server_large_files_test test_media_followup.sh.in large 1200 large)
if(E2E_PYTHON)
    add_test(NAME server_e2e_runner_test COMMAND "${E2E_PYTHON}"
             "${CMAKE_CURRENT_SOURCE_DIR}/test_e2e_runner.py" "${CMAKE_SOURCE_DIR}")
    set_tests_properties(server_e2e_runner_test PROPERTIES TIMEOUT 60 LABELS "e2e;regression")
endif()
phto_followup_test(server_model_journey_test test_resource_soak.sh.in extended 600 model)

phto_followup_test(server_capacity_faults_test test_capacity_faults.sh.in fault 240)
find_program(NGINX_BIN nginx HINTS /usr/sbin /sbin)
phto_followup_test(server_proxy_journey_test test_proxy_journey.sh.in proxy 240)

# Plan0026: runner delivery and new process journeys (ports20200 upward).
phto_followup_test(server_auth_lifecycle_gaps_test test_auth_lifecycle_gaps.sh.in "regression;fault" 240)
phto_followup_test(server_backup_read_gaps_test test_backup_read_gaps.sh.in "regression;fault" 180)
phto_followup_test(server_concurrent_model_test test_concurrent_model.sh.in extended 300 model)
phto_followup_test(server_scale_model_test test_concurrent_model.sh.in extended 1800 scale)
option(PHTO_ENABLE_SOAK_TESTS "Register the dedicated hour-long E2E soak" OFF)
if(PHTO_ENABLE_SOAK_TESTS)
    phto_followup_test(server_model_soak_test test_concurrent_model.sh.in soak 4500 soak)
endif()
add_executable(e2e_source_phase_driver source_phase_driver.cpp)
target_link_libraries(e2e_source_phase_driver PRIVATE libimager)
set(SOURCE_PHASE_DRIVER "${CMAKE_CURRENT_BINARY_DIR}/e2e_source_phase_driver")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_library(e2e_source_fault_io SHARED source_fault_io.c)
    target_link_libraries(e2e_source_fault_io PRIVATE ${CMAKE_DL_LIBS})
    set(SOURCE_FAULT_LIB "${CMAKE_CURRENT_BINARY_DIR}/libe2e_source_fault_io.so")
    add_library(e2e_block_write SHARED block_write.c)
    target_link_libraries(e2e_block_write PRIVATE ${CMAKE_DL_LIBS})
    set(BLOCK_WRITE_LIB "${CMAKE_CURRENT_BINARY_DIR}/libe2e_block_write.so")
endif()
phto_followup_test(server_source_gaps_test test_source_gaps.sh.in "regression;fault" 240)
phto_followup_test(server_proxy_inflight_test test_proxy_inflight.sh.in proxy 240)
phto_followup_test(server_saturation_gaps_test test_saturation_gaps.sh.in "extended;fault" 240)
phto_followup_test(server_crash_windows_test test_crash_windows.sh.in "regression;fault" 300)
phto_followup_test(server_decoder_gaps_test test_decoder_gaps.sh.in "extended;media" 600)
if(E2E_PYTHON)
    add_test(NAME server_crow_patch_delivery_test COMMAND "${E2E_PYTHON}"
        "${CMAKE_CURRENT_SOURCE_DIR}/test_crow_patches.py" "${CMAKE_SOURCE_DIR}" "${crow_SOURCE_DIR}")
    set_tests_properties(server_crow_patch_delivery_test PROPERTIES
        TIMEOUT 60 LABELS "e2e;regression")
endif()

# Plan 0023 step 7: live rendition tests (ports 20420-20439). image_probe judges the daemon's output and image_make
# creates the synthetic fixtures; both link libjpeg/libpng only and share no code with transcode/.
add_executable(image_probe image_probe.cpp)
target_link_libraries(image_probe PRIVATE JPEG::JPEG PNG::PNG)
add_executable(image_make image_make.cpp)
target_link_libraries(image_make PRIVATE JPEG::JPEG PNG::PNG)
set(PROBE_BIN "${CMAKE_CURRENT_BINARY_DIR}/image_probe")
set(MAKE_BIN "${CMAKE_CURRENT_BINARY_DIR}/image_make")
set(LIB_DIR "${CMAKE_CURRENT_BINARY_DIR}")
foreach(part lib pixels ops live)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/transcode_${part}.sh.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/server_transcode_${part}.sh" @ONLY)
endforeach()
phto_followup_test(server_transcode_test test_transcode.sh.in regression 240)

# Plan 0023 step 9: signed media URLs, live (ports 20440-20459). Uses image_make/image_probe from step 7 above.
foreach(part lib rejections lifecycle logs)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/media_urls_${part}.sh.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/server_media_${part}.sh" @ONLY)
endforeach()
phto_followup_test(server_media_url_test test_media_urls.sh.in regression 180)

# Plan 0023 step 10: library warm-up, live (ports 20460-20479). Uses image_make/image_probe from step 7 above.
# WARM_SLOW_*: the slow library of the cancel/priority/drain scenarios (N large interlaced PNGs, one decode each).
set(WARM_SLOW_N 24)
set(WARM_SLOW_W 3000)
set(WARM_SLOW_H 2000)
foreach(part lib library slow observe)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/warm_${part}.sh.in"
                   "${CMAKE_CURRENT_BINARY_DIR}/server_warm_${part}.sh" @ONLY)
endforeach()
phto_followup_test(server_warm_test test_warm.sh.in regression 240)

# Plan 0023 step 11: transcode resource soak (extended lane, ports 20480-20499). soak_make writes the photo-like
# JPEG/PNG/HEIC sources (libjpeg/libpng/libheif only, no transcode/ code); the script derives thousands of distinct
# keys from them and from the real HEIC/NEF fixtures.
add_executable(soak_make soak_make.cpp)
target_link_libraries(soak_make PRIVATE JPEG::JPEG PNG::PNG heif)
set(SOAK_MAKE_BIN "${CMAKE_CURRENT_BINARY_DIR}/soak_make")
phto_followup_test(server_transcode_soak_test test_transcode_soak.sh.in extended 600)
