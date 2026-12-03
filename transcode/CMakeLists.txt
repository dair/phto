cmake_minimum_required(VERSION 3.28)

# Rendition negotiation and (later steps) pixel pipeline, codecs, cache and service for GET /items/{id}/content
# (plan 0023). Independent of Crow and libimager.
add_library(transcode_lib
    Accept.cpp
    Exif.cpp
    Geometry.cpp
    Image.cpp
    Mime.cpp
    Negotiation.cpp
    Orient.cpp
    Parse.cpp
    PixelException.cpp
    Resampler.cpp
    Source.cpp
)

target_include_directories(transcode_lib
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.."
)

add_subdirectory(test)
