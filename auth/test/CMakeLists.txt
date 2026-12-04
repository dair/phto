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
    message(STATUS "CppUnit not found — skipping auth_tests target")
    return()
endif()

add_executable(auth_tests PasswordHashTest.cpp)

target_include_directories(auth_tests
    PRIVATE ${CPPUNIT_INCLUDE_DIRS}
)

target_link_libraries(auth_tests
    PRIVATE
        auth_lib
        ${CPPUNIT_LIBRARIES}
)

include(CTest)
add_test(NAME auth_tests COMMAND auth_tests)

# UserStore tests — separate executable (has its own main())
add_executable(auth_userstore_tests UserStoreTest.cpp)

target_include_directories(auth_userstore_tests
    PRIVATE ${CPPUNIT_INCLUDE_DIRS}
)

target_link_libraries(auth_userstore_tests
    PRIVATE
        auth_lib
        ${CPPUNIT_LIBRARIES}
)

add_test(NAME auth_userstore_tests COMMAND auth_userstore_tests)

# TokenService tests — separate executable (has its own main())
add_executable(auth_token_tests TokenServiceTest.cpp)

target_include_directories(auth_token_tests
    PRIVATE ${CPPUNIT_INCLUDE_DIRS}
)

target_link_libraries(auth_token_tests
    PRIVATE
        auth_lib
        cpp-jwt::cpp-jwt
        ${CPPUNIT_LIBRARIES}
)

add_test(NAME auth_token_tests COMMAND auth_token_tests)

# Validation tests — separate executable (has its own main())
add_executable(auth_validation_tests ValidationTest.cpp)

target_include_directories(auth_validation_tests
    PRIVATE ${CPPUNIT_INCLUDE_DIRS}
)

target_link_libraries(auth_validation_tests
    PRIVATE
        auth_lib
        ${CPPUNIT_LIBRARIES}
)

add_test(NAME auth_validation_tests COMMAND auth_validation_tests)

# MediaUrlSigner tests (plan 0023 step 9) — five fixtures in separate files; MediaUrlSignerTest.cpp has main()
add_executable(auth_media_url_tests MediaUrlSignerTest.cpp MediaUrlTamperTest.cpp MediaUrlExpiryTest.cpp MediaUrlBucketTest.cpp MediaUrlCredentialTagTest.cpp MediaUrlTestSupport.cpp)

target_include_directories(auth_media_url_tests
    PRIVATE ${CPPUNIT_INCLUDE_DIRS}
)

target_link_libraries(auth_media_url_tests
    PRIVATE
        auth_lib
        ${CPPUNIT_LIBRARIES}
)

add_test(NAME auth_media_url_tests COMMAND auth_media_url_tests)
