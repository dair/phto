find_path(CPPUNIT_INCLUDE_DIR cppunit/TestCase.h)
find_library(CPPUNIT_LIBRARY NAMES cppunit)

if(NOT CPPUNIT_INCLUDE_DIR OR NOT CPPUNIT_LIBRARY)
    message(STATUS "CppUnit not found — skipping test_validate_png")
    return()
endif()

find_package(PNG REQUIRED)

# Adam7Fixtures / StderrCapture are shared with imager/test/PngAdam7Test.cpp so that the blob
# and the stream validator are tested against exactly the same generated inputs.
add_executable(test_validate_png
    test_validate_png.cpp
    test_validate_png_adam7.cpp
    Adam7Fixtures.cpp
    Adam7Cases.cpp
    StderrCapture.cpp)
target_include_directories(test_validate_png PRIVATE ${CPPUNIT_INCLUDE_DIR})
target_link_libraries(test_validate_png
    PRIVATE
        png_validation
        PNG::PNG
        ${CPPUNIT_LIBRARY})

add_test(NAME test_validate_png COMMAND test_validate_png)
