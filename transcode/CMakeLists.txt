cmake_minimum_required(VERSION 3.28)

# Rendition negotiation and (later steps) pixel pipeline, codecs, cache and service for GET /items/{id}/content
# (plan 0023). Independent of Crow and libimager.
# Same system libraries as the validators; one translation unit per codec library (C enum collisions).
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_package(libheif REQUIRED)

# LibRaw does not ship CMake config files (same lookup as validations/nef): pkg-config first, then find_library.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(LibRaw QUIET IMPORTED_TARGET libraw)
endif()
if(NOT LibRaw_FOUND)
    find_library(LIBRAW_LIBRARY NAMES raw REQUIRED)
    find_path(LIBRAW_INCLUDE_DIR libraw/libraw.h REQUIRED)
    add_library(LibRaw::LibRaw UNKNOWN IMPORTED)
    set_target_properties(LibRaw::LibRaw PROPERTIES
        IMPORTED_LOCATION "${LIBRAW_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${LIBRAW_INCLUDE_DIR}"
    )
    set(LIBRAW_TARGET LibRaw::LibRaw)
else()
    set(LIBRAW_TARGET PkgConfig::LibRaw)
endif()

add_library(transcode_lib
    Accept.cpp
    Admission.cpp
    CodecException.cpp
    DerivativeCache.cpp
    Exif.cpp
    Geometry.cpp
    HeicDecoder.cpp
    Image.cpp
    JpegCodec.cpp
    MemoryEstimate.cpp
    Mime.cpp
    NefDecoder.cpp
    NegativeCache.cpp
    Pipeline.cpp
    Negotiation.cpp
    Orient.cpp
    Parse.cpp
    PngCodec.cpp
    PixelException.cpp
    Resampler.cpp
    Source.cpp
    TranscodeService.cpp
)

target_include_directories(transcode_lib
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.."
)

find_package(Threads REQUIRED)
target_link_libraries(transcode_lib PRIVATE JPEG::JPEG PNG::PNG heif ${LIBRAW_TARGET} Threads::Threads)

add_subdirectory(tools)
add_subdirectory(test)
