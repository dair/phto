cmake_minimum_required(VERSION 3.28)

# Rendition negotiation and (later steps) pixel pipeline, codecs, cache and service for GET /items/{id}/content
# (plan 0023). Independent of Crow and libimager.
# Same system libraries as the validators; one translation unit per codec library (C enum collisions).
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)

add_library(transcode_lib
    Accept.cpp
    CodecException.cpp
    Exif.cpp
    Geometry.cpp
    Image.cpp
    JpegCodec.cpp
    MemoryEstimate.cpp
    Mime.cpp
    Negotiation.cpp
    Orient.cpp
    Parse.cpp
    PngCodec.cpp
    PixelException.cpp
    Resampler.cpp
    Source.cpp
)

target_include_directories(transcode_lib
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.."
)

target_link_libraries(transcode_lib PRIVATE JPEG::JPEG PNG::PNG)

add_subdirectory(test)
