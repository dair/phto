# Applies the patches in PATCH_FILES ("|"-separated, applied in order) to the fetched Crow tree. Each patch is
# idempotent as an ordered series. Later patches may refine earlier hunks;
# recognize an applied prefix by reversing it on disposable copies first.
#   cmake "-DPATCH_FILES=<a.patch>|<b.patch>" -DSOURCE_DIR=<crow-src> -P apply_patch.cmake
find_package(Git REQUIRED)

# GIT_CEILING_DIRECTORIES keeps git from discovering an enclosing repository (build/ lives inside the
# project checkout), so `git apply` acts as a plain patch tool relative to SOURCE_DIR.
get_filename_component(_parent "${SOURCE_DIR}" DIRECTORY)
set(_git ${CMAKE_COMMAND} -E env GIT_CEILING_DIRECTORIES=${_parent} ${GIT_EXECUTABLE} apply --recount)

string(REPLACE "|" ";" _patches "${PATCH_FILES}")
list(LENGTH _patches _count)
set(_affected)
foreach(_patch IN LISTS _patches)
    file(READ "${_patch}" _body)
    string(REGEX MATCHALL "\n[+][+][+] b/[^\r\n]+" _headers "${_body}")
    foreach(_header IN LISTS _headers)
        string(REGEX REPLACE "^\n[+][+][+] b/" "" _relative "${_header}")
        list(APPEND _affected "${_relative}")
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _affected)
string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef _suffix)
set(_check "${_parent}/phto-patch-check-${_suffix}")
set(_prefix 0)
if(_count GREATER 0)
    foreach(_candidate RANGE ${_count} 1 -1)
        file(REMOVE_RECURSE "${_check}")
        foreach(_relative IN LISTS _affected)
            if(EXISTS "${SOURCE_DIR}/${_relative}")
                get_filename_component(_directory "${_check}/${_relative}" DIRECTORY)
                file(MAKE_DIRECTORY "${_directory}")
                file(COPY_FILE "${SOURCE_DIR}/${_relative}" "${_check}/${_relative}")
            endif()
        endforeach()
        set(_matches TRUE)
        math(EXPR _last "${_candidate} - 1")
        foreach(_index RANGE ${_last} 0 -1)
            list(GET _patches ${_index} _patch)
            execute_process(COMMAND ${_git} --reverse "${_patch}"
                WORKING_DIRECTORY "${_check}" RESULT_VARIABLE _rc OUTPUT_QUIET ERROR_QUIET)
            if(NOT _rc EQUAL 0)
                set(_matches FALSE)
                break()
            endif()
        endforeach()
        if(_matches)
            set(_prefix ${_candidate})
            break()
        endif()
    endforeach()
endif()
file(REMOVE_RECURSE "${_check}")
set(_index 0)
foreach(_patch IN LISTS _patches)
    get_filename_component(_name "${_patch}" NAME)
    math(EXPR _index "${_index} + 1")
    if(_index LESS_EQUAL _prefix)
        message(STATUS "Crow patch ${_name} already applied")
        continue()
    endif()
    execute_process(
        COMMAND ${_git} --reverse --check "${_patch}"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE _applied
        OUTPUT_QUIET ERROR_QUIET)
    if(_applied EQUAL 0)
        message(STATUS "Crow patch ${_name} already applied")
        continue()
    endif()

    execute_process(
        COMMAND ${_git} "${_patch}"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE _rc
        ERROR_VARIABLE _err)
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Cannot apply ${_patch} to ${SOURCE_DIR}: ${_err}")
    endif()
    message(STATUS "Applied Crow patch ${_name}")
endforeach()
