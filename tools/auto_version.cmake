# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0
#
# Automatic build number: every local build that produces a changed firmware
# gets the next PATCH version; set(PROJECT_VER "x.y.z") in the project's
# CMakeLists.txt is updated after the build succeeded.
#
# Use in the project's CMakeLists.txt, after set(PROJECT_VER ...) and
# before project():
#
#   set(PROJECT_VER "1.2.3")
#   ...
#   include(${ENG_DIR}/tools/auto_version.cmake)
#   include($ENV{IDF_PATH}/tools/cmake/project.cmake)
#   project(my_project)
#   eng_auto_version_finish()
#
# Rules:
# - A fingerprint covers everything that goes into the firmware: the project
#   sources (ENG_AUTO_VERSION_INPUTS, CMakeLists.txt without the version
#   line, sdkconfig) and the engine (ENG_DIR/components and boards), also an
#   engine working copy with uncommitted changes (ESP32_ENGINE_DIR).
# - Same fingerprint as the last successful build: the version stays.
#   Otherwise the build gets the next PATCH version.
# - Only a successful build writes the new version into CMakeLists.txt and
#   remembers the fingerprint (.eng_build_state, not committed). After a
#   failed build the next attempt gets the same number again.
# - A version set by hand (different from the last successful build) is
#   used as it is.
# - After every successful build the next build runs CMake again, so changed
#   sources are noticed; only changed files are compiled again.
# - Never counts in CI (GITHUB_ACTIONS or CI set) or with
#   -DENG_AUTO_VERSION=OFF: there the version from CMakeLists.txt is built.
#
# Also run as a script after the build (-P, MODE=finish).

cmake_minimum_required(VERSION 3.22)

set(_ENG_AUTO_VERSION_SCRIPT "${CMAKE_CURRENT_LIST_FILE}")

# Writes the fingerprint of all inputs to `out`.
function(_eng_auto_version_fingerprint project_dir engine_dir inputs out)
    set(files "")
    foreach(input IN LISTS inputs)
        set(path "${project_dir}/${input}")
        if(IS_DIRECTORY "${path}")
            file(GLOB_RECURSE found LIST_DIRECTORIES false "${path}/*")
            list(APPEND files ${found})
        elseif(EXISTS "${path}")
            list(APPEND files "${path}")
        else()
            file(GLOB found LIST_DIRECTORIES false "${path}")
            list(APPEND files ${found})
        endif()
    endforeach()
    foreach(dir components boards)
        if(IS_DIRECTORY "${engine_dir}/${dir}")
            file(GLOB_RECURSE found LIST_DIRECTORIES false "${engine_dir}/${dir}/*")
            list(APPEND files ${found})
        endif()
    endforeach()
    # Build output, editor and Git files inside the folders do not count.
    list(FILTER files EXCLUDE REGEX "/(build[^/]*|managed_components|\\.git|\\.vscode|__pycache__)/")
    list(FILTER files EXCLUDE REGEX "(~|\\.bak|\\.swp|\\.orig|/\\.DS_Store)$")
    list(REMOVE_DUPLICATES files)
    list(SORT files)

    set(text "")
    foreach(file IN LISTS files)
        file(RELATIVE_PATH name "${project_dir}" "${file}")
        if(file STREQUAL "${project_dir}/CMakeLists.txt")
            # Without the version line, which this script rewrites.
            file(READ "${file}" content)
            string(REGEX REPLACE "set\\(PROJECT_VER \"[^\"]*\"\\)" "" content "${content}")
            string(SHA256 hash "${content}")
        else()
            file(SHA256 "${file}" hash)
        endif()
        string(APPEND text "${name}=${hash}\n")
    endforeach()
    string(SHA256 fingerprint "${text}")
    set(${out} "${fingerprint}" PARENT_SCOPE)
endfunction()

function(_eng_auto_version_read_state state_file out_version out_fingerprint)
    set(version "")
    set(fingerprint "")
    if(EXISTS "${state_file}")
        file(STRINGS "${state_file}" lines)
        foreach(line IN LISTS lines)
            if(line MATCHES "^version=(.*)$")
                set(version "${CMAKE_MATCH_1}")
            elseif(line MATCHES "^fingerprint=(.*)$")
                set(fingerprint "${CMAKE_MATCH_1}")
            endif()
        endforeach()
    endif()
    set(${out_version} "${version}" PARENT_SCOPE)
    set(${out_fingerprint} "${fingerprint}" PARENT_SCOPE)
endfunction()

# ---- after a successful build (script mode) ---------------------------------------

if(CMAKE_SCRIPT_MODE_FILE AND MODE STREQUAL "finish")
    foreach(name PROJECT_DIR ENGINE_DIR VERSION STATE_FILE STAMP)
        if(NOT DEFINED ${name})
            message(FATAL_ERROR "auto_version.cmake: ${name} missing")
        endif()
    endforeach()
    string(REPLACE "|" ";" inputs "${INPUTS}")
    # The fingerprint of now, so changes made after a failed build are part of
    # this successful build.
    _eng_auto_version_fingerprint("${PROJECT_DIR}" "${ENGINE_DIR}" "${inputs}" fingerprint)
    set(lists "${PROJECT_DIR}/CMakeLists.txt")
    file(READ "${lists}" content)
    if(NOT content MATCHES "set\\(PROJECT_VER \"${VERSION}\"\\)")
        string(REGEX REPLACE "set\\(PROJECT_VER \"[^\"]*\"\\)" "set(PROJECT_VER \"${VERSION}\")" new "${content}")
        if(new STREQUAL content)
            message(FATAL_ERROR "auto_version.cmake: no set(PROJECT_VER \"...\") in ${lists}")
        endif()
        file(WRITE "${lists}.part" "${new}")
        file(RENAME "${lists}.part" "${lists}")
        message(STATUS "Version ${VERSION} written to CMakeLists.txt")
    endif()
    file(WRITE "${STATE_FILE}" "# Last successful build (tools/auto_version.cmake); not committed.\n"
                               "version=${VERSION}\nfingerprint=${fingerprint}\n")
    file(TOUCH "${STAMP}")
    return()
endif()

# ---- configure (include mode) ------------------------------------------------------

if(NOT DEFINED ENG_AUTO_VERSION)
    set(ENG_AUTO_VERSION ON)
endif()
if(DEFINED ENV{GITHUB_ACTIONS} OR DEFINED ENV{CI})
    set(ENG_AUTO_VERSION OFF)
endif()
if(NOT DEFINED ENG_AUTO_VERSION_INPUTS)
    set(ENG_AUTO_VERSION_INPUTS main components CMakeLists.txt sdkconfig sdkconfig.defaults
                                "partitions*.csv")
endif()
if(NOT DEFINED ENG_DIR)
    get_filename_component(ENG_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

set(_eng_auto_version_active OFF)
if(ENG_AUTO_VERSION)
    if(NOT PROJECT_VER MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)$")
        message(FATAL_ERROR "Automatic version: set(PROJECT_VER \"MAJOR.MINOR.PATCH\") first, "
                            "not '${PROJECT_VER}'.")
    endif()
    set(_eng_auto_version_major "${CMAKE_MATCH_1}")
    set(_eng_auto_version_minor "${CMAKE_MATCH_2}")
    set(_eng_auto_version_patch "${CMAKE_MATCH_3}")
    set(_eng_auto_version_state "${CMAKE_SOURCE_DIR}/.eng_build_state")
    _eng_auto_version_read_state("${_eng_auto_version_state}" _eng_last_version _eng_last_fingerprint)
    _eng_auto_version_fingerprint("${CMAKE_SOURCE_DIR}" "${ENG_DIR}" "${ENG_AUTO_VERSION_INPUTS}"
                                  _eng_fingerprint)
    if(NOT PROJECT_VER STREQUAL _eng_last_version)
        message(STATUS "Version ${PROJECT_VER} (set by hand)")
    elseif(_eng_fingerprint STREQUAL _eng_last_fingerprint)
        message(STATUS "Version ${PROJECT_VER} (no changes since the last successful build)")
    else()
        math(EXPR _eng_auto_version_patch "${_eng_auto_version_patch} + 1")
        set(PROJECT_VER "${_eng_auto_version_major}.${_eng_auto_version_minor}.${_eng_auto_version_patch}")
        message(STATUS "Version ${PROJECT_VER} (changed since ${_eng_last_version}; written to "
                       "CMakeLists.txt when the build succeeds)")
    endif()
    set(_eng_auto_version_active ON)
endif()

# Call after project(): records the version once the application is built.
function(eng_auto_version_finish)
    if(NOT _eng_auto_version_active)
        return()
    endif()
    set(stamp "${CMAKE_BINARY_DIR}/eng_auto_version.stamp")
    if(NOT EXISTS "${stamp}")
        file(TOUCH "${stamp}")
    endif()
    # A successful build touches the stamp: the next build runs CMake again.
    set_property(DIRECTORY "${CMAKE_SOURCE_DIR}" APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${stamp}")
    list(JOIN ENG_AUTO_VERSION_INPUTS "|" inputs)
    add_custom_target(eng_auto_version ALL
        COMMAND "${CMAKE_COMMAND}" -DMODE=finish "-DPROJECT_DIR=${CMAKE_SOURCE_DIR}" "-DENGINE_DIR=${ENG_DIR}"
                "-DVERSION=${PROJECT_VER}" "-DINPUTS=${inputs}"
                "-DSTATE_FILE=${_eng_auto_version_state}" "-DSTAMP=${stamp}"
                -P "${_ENG_AUTO_VERSION_SCRIPT}"
        COMMENT "Recording version ${PROJECT_VER}"
        VERBATIM)
    add_dependencies(eng_auto_version app)
endfunction()
