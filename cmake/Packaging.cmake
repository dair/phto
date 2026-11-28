# Debian packaging for the `imagestore` CLI (CPack DEB generator).
#
#   cmake --preset package && cmake --build --preset package
#   cpack --preset package            # -> build-package/imagestore_<ver>_<arch>.deb
#
# Only the `imagestore` install component is packaged. The FetchContent
# dependencies (toml++, Crow) carry install rules of their own in the default
# component; restricting CPack to one component keeps them out of the .deb.
# Runtime `Depends:` is computed from the binary by dpkg-shlibdeps.

include(GNUInstallDirs)

set(IMAGER_DEB_MAINTAINER "Vladimir Lebedev-Schmidthof <dair@dair.spb.ru>"
    CACHE STRING "Maintainer field of the generated .deb packages")

set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGE_NAME "imagestore")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_VENDOR "phto")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY
    "batch importer for the phto image/video collection")
set(CPACK_PACKAGE_DESCRIPTION
"imagestore reads file paths from standard input, validates each file
(JPEG, PNG, HEIC/HEIF, NEF, MOV/MP4, AAE sidecars), deduplicates by SHA256,
and stores it redundantly into every storage root and SQLite database listed
in a TOML configuration file. It supports bounded concurrency, dry runs,
an error file for resumable imports, and deletion of previously stored files.")
set(CPACK_PACKAGE_CONTACT "${IMAGER_DEB_MAINTAINER}")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(CPACK_STRIP_FILES ON)
# Debian policy wants 0755 directories regardless of the builder's umask.
set(CPACK_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE
    GROUP_READ GROUP_EXECUTE
    WORLD_READ WORLD_EXECUTE)

# Install only the imagestore component of this build tree, as one package.
set(CPACK_INSTALL_CMAKE_PROJECTS
    "${CMAKE_BINARY_DIR};${PROJECT_NAME};imagestore;/")

set(CPACK_DEBIAN_FILE_NAME "DEB-DEFAULT")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "${IMAGER_DEB_MAINTAINER}")
set(CPACK_DEBIAN_PACKAGE_SECTION "graphics")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://github.com/dair/phto")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_GENERATE_SHLIBS OFF)

include(CPack)
