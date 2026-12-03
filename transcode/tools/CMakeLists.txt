cmake_minimum_required(VERSION 3.28)

# Measurement tooling for plan 0023 step 5 (not tests): large synthetic sources and a one-shot plan+run probe that
# reports peak RSS, wall time and thread count. Results are recorded in docs/user/DEPLOYMENT.md.
find_package(JPEG REQUIRED)
find_package(PNG REQUIRED)
find_package(libheif REQUIRED)
find_package(Threads REQUIRED)

add_executable(transcode_genfixtures GenFixtures.cpp)
target_link_libraries(transcode_genfixtures PRIVATE JPEG::JPEG PNG::PNG heif)

add_executable(transcode_measure Measure.cpp)
target_link_libraries(transcode_measure PRIVATE transcode_lib Threads::Threads)
