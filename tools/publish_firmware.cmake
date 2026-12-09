# SPDX-FileCopyrightText: 2026 Thomas Stoll
# SPDX-License-Identifier: Apache-2.0
#
# Publishes a built firmware for eng_ota: <project>-<version>.bin and the
# update file <project>.json, either to the update server (SFTP) or into a
# local folder.
#
#   Test channel on the server (default):
#     cmake -DBUILD_DIR=build -P <engine>/tools/publish_firmware.cmake
#   Release channel (GitHub Actions, see tools/github/firmware.yml):
#     cmake -DBUILD_DIR=build -DCHANNEL=release -P ...
#   Local folder instead of the server:
#     cmake -DBUILD_DIR=build -DDESTINATION_DIR=D:/updates -P ...
#   Build first, then publish (one command, e.g. for a VS Code button):
#     cmake -DBUILD_DIR=build -DRUN_BUILD=ON -P ...
#   Show the server folder (to check the settings):
#     cmake -DBUILD_DIR=build -DACTION=list -P ...
#
# Options: -DNOTES="text", -DCONFIG=<file> (default: ota_publish.cmake in the
# project folder), -DPREVIOUS_MANIFEST=<file> (update file of the last
# release, for the generation check; GitHub Actions passes it). Server settings come from that file; environment variables
# OTA_SFTP_HOST, OTA_SFTP_USER, OTA_SFTP_PORT, OTA_SFTP_DIR, OTA_SFTP_KEY and
# OTA_PUBLIC_URL override it (for CI secrets).
#
# Channels: "test" publishes into <dir>/test, "release" into <dir>. Devices
# use https://<server>/test/<project>.json or https://<server>/<project>.json.
# A published version is never replaced with different content: raise
# PROJECT_VER for every upload. The .json file is written last, so devices
# never see it before its firmware.
#
# Update generations (eng_ota README): the update file also carries the
# generation stored in the image, the installer page (ENG_OTA_INSTALL_URL)
# and a "layout" fingerprint of partition table and bootloader settings.
# A copy <project>-g<generation>.json stays on the server, so devices of an
# older generation still find the last firmware of their own generation.
# Publishing stops when the layout changed but the generation did not.

cmake_minimum_required(VERSION 3.22)

# ---- build information --------------------------------------------------------

if(NOT BUILD_DIR)
    message(FATAL_ERROR "Usage: cmake -DBUILD_DIR=<build folder> [-DCHANNEL=test|release] "
                        "[-DNOTES=<text>] -P publish_firmware.cmake")
endif()
get_filename_component(BUILD_DIR "${BUILD_DIR}" ABSOLUTE)

# -DRUN_BUILD=ON: build first (idf.py build in the current folder), so one
# command does both; used by the VS Code button (idf.customTask).
if(RUN_BUILD)
    if(NOT DEFINED ENV{IDF_PATH})
        message(FATAL_ERROR "IDF_PATH is not set. Run this in an ESP-IDF terminal.")
    endif()
    find_program(IDF_PYTHON NAMES python python3 REQUIRED)
    execute_process(COMMAND "${IDF_PYTHON}" "$ENV{IDF_PATH}/tools/idf.py" -B "${BUILD_DIR}" build
                    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Build failed; nothing published.")
    endif()
endif()

set(description_file "${BUILD_DIR}/project_description.json")
if(NOT EXISTS "${description_file}")
    message(FATAL_ERROR "${description_file} not found. Build the project first (idf.py build).")
endif()
file(READ "${description_file}" description)
string(JSON project GET "${description}" project_name)
string(JSON version GET "${description}" project_version)
string(JSON target GET "${description}" target)
string(JSON app_bin GET "${description}" app_bin)
string(JSON project_path GET "${description}" project_path)

if(NOT version MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)$")
    message(FATAL_ERROR "Version '${version}' is not MAJOR.MINOR.PATCH. Set PROJECT_VER in the "
                        "project's CMakeLists.txt, for example set(PROJECT_VER \"1.2.0\").")
endif()
if(NOT project MATCHES "^[A-Za-z0-9_.-]+$")
    message(FATAL_ERROR "Project name '${project}' cannot be used in a file name.")
endif()
set(source "${BUILD_DIR}/${app_bin}")
if(NOT EXISTS "${source}")
    message(FATAL_ERROR "Firmware not found: ${source}")
endif()

if(NOT CHANNEL)
    set(CHANNEL "test")
endif()
if(NOT CHANNEL MATCHES "^(test|release)$")
    message(FATAL_ERROR "CHANNEL must be test or release.")
endif()

# ---- update generation and layout ------------------------------------------------------

# Generation: from the image (block of eng_ota right after esp_app_desc_t at
# offset 0x20; images without it have generation 1).
file(READ "${source}" info OFFSET 288 LIMIT 16 HEX)
set(generation 1)
if(info MATCHES "^454e474f(..)(..)")
    math(EXPR generation "0x${CMAKE_MATCH_2}${CMAKE_MATCH_1}")
endif()
set(install_url "")
if(EXISTS "${BUILD_DIR}/eng_ota_publish.cmake")
    include("${BUILD_DIR}/eng_ota_publish.cmake")
    set(install_url "${ENG_OTA_INSTALL_URL}")
    if(NOT ENG_OTA_GENERATION EQUAL generation)
        message(FATAL_ERROR "The image has update generation ${generation}, the build settings "
                            "${ENG_OTA_GENERATION}. Build again.")
    endif()
endif()

# Layout: what an update cannot change. A different value needs a complete
# installation over USB and therefore a new generation.
set(layout_text "")
set(table "${BUILD_DIR}/partition_table/partition-table.bin")
if(EXISTS "${table}")
    file(SHA256 "${table}" table_hash)
    string(APPEND layout_text "table=${table_hash};")
endif()
if(EXISTS "${BUILD_DIR}/config/sdkconfig.json")
    file(READ "${BUILD_DIR}/config/sdkconfig.json" sdkconfig)
    foreach(key ESPTOOLPY_FLASHSIZE PARTITION_TABLE_OFFSET BOOTLOADER_OFFSET_IN_FLASH
                BOOTLOADER_APP_ROLLBACK_ENABLE BOOTLOADER_APP_ANTI_ROLLBACK SECURE_BOOT
                SECURE_FLASH_ENC_ENABLED)
        string(JSON value ERROR_VARIABLE missing GET "${sdkconfig}" ${key})
        if(missing)
            set(value "")
        endif()
        string(APPEND layout_text "${key}=${value};")
    endforeach()
endif()
string(SHA256 layout "${layout_text}")
string(SUBSTRING "${layout}" 0 16 layout)

# Compares with the update file of the last release (if given).
function(check_previous file what)
    if(NOT EXISTS "${file}")
        return()
    endif()
    file(READ "${file}" previous)
    string(JSON prev_project ERROR_VARIABLE bad GET "${previous}" project)
    if(bad OR NOT prev_project STREQUAL project)
        message(STATUS "Generation check: ${what} is not an update file of ${project}; skipped.")
        return()
    endif()
    string(JSON prev_version ERROR_VARIABLE bad GET "${previous}" version)
    string(JSON prev_generation ERROR_VARIABLE bad_generation GET "${previous}" generation)
    if(bad_generation)
        set(prev_generation 1)
    endif()
    string(JSON prev_layout ERROR_VARIABLE bad_layout GET "${previous}" layout)
    if(generation LESS prev_generation)
        message(FATAL_ERROR "Update generation ${generation} is lower than ${prev_generation} of "
                            "${prev_version} (${what}).")
    endif()
    if(generation EQUAL prev_generation AND NOT bad_layout AND NOT prev_layout STREQUAL layout)
        message(FATAL_ERROR "Partition table or bootloader settings differ from ${prev_version} "
                            "(${what}), but the update generation is still ${generation}. Devices "
                            "cannot install this by update: raise ENG_OTA_GENERATION in the "
                            "project's CMakeLists.txt (and set ENG_OTA_INSTALL_URL).")
    endif()
    if(generation GREATER prev_generation AND install_url STREQUAL "")
        message(WARNING "New update generation ${generation} without ENG_OTA_INSTALL_URL: devices "
                        "show the new version without a link to the installer.")
    endif()
    message(STATUS "Generation check against ${prev_version} (${what}): generation ${generation}, ok")
endfunction()
if(PREVIOUS_MANIFEST)
    check_previous("${PREVIOUS_MANIFEST}" "${PREVIOUS_MANIFEST}")
endif()

# ---- package ----------------------------------------------------------------------

file(SHA256 "${source}" hash)
file(SIZE "${source}" size)
set(image_name "${project}-${version}.bin")
set(manifest_name "${project}.json")
set(generation_manifest_name "${project}-g${generation}.json")
set(package "${BUILD_DIR}/ota_publish")
file(REMOVE_RECURSE "${package}")
file(MAKE_DIRECTORY "${package}")
file(COPY_FILE "${source}" "${package}/${image_name}")

if(NOT DEFINED NOTES)
    set(NOTES "")
endif()
string(REPLACE "\\" "\\\\" notes "${NOTES}")
string(REPLACE "\"" "\\\"" notes "${notes}")
string(REPLACE "\r" "" notes "${notes}")
string(REPLACE "\n" "\\n" notes "${notes}")
string(REPLACE "\t" " " notes "${notes}")
file(WRITE "${package}/${manifest_name}"
"{
  \"project\": \"${project}\",
  \"target\": \"${target}\",
  \"version\": \"${version}\",
  \"url\": \"${image_name}\",
  \"size\": ${size},
  \"sha256\": \"${hash}\",
  \"notes\": \"${notes}\",
  \"generation\": ${generation},
  \"install_url\": \"${install_url}\",
  \"layout\": \"${layout}\"
}
")
file(COPY_FILE "${package}/${manifest_name}" "${package}/${generation_manifest_name}")

# ---- local folder -------------------------------------------------------------------

if(DESTINATION_DIR)
    get_filename_component(DESTINATION_DIR "${DESTINATION_DIR}" ABSOLUTE)
    if(NOT IS_DIRECTORY "${DESTINATION_DIR}")
        message(FATAL_ERROR "Destination folder does not exist: ${DESTINATION_DIR}")
    endif()
    set(image "${DESTINATION_DIR}/${image_name}")
    if(EXISTS "${image}")
        file(SHA256 "${image}" existing)
        if(NOT existing STREQUAL hash)
            message(FATAL_ERROR "${image_name} is already published with different content. "
                                "Raise PROJECT_VER and build again.")
        endif()
    else()
        file(COPY_FILE "${package}/${image_name}" "${image}.part")
        file(RENAME "${image}.part" "${image}")
    endif()
    check_previous("${DESTINATION_DIR}/${manifest_name}" "${DESTINATION_DIR}")
    foreach(name ${generation_manifest_name} ${manifest_name})
        file(COPY_FILE "${package}/${name}" "${DESTINATION_DIR}/${name}.part")
        file(RENAME "${DESTINATION_DIR}/${name}.part" "${DESTINATION_DIR}/${name}")
    endforeach()
    message(STATUS "Published ${project} ${version} (${target}, generation ${generation}) to "
                   "${DESTINATION_DIR}: ${image_name}, ${generation_manifest_name}, ${manifest_name}")
    return()
endif()

# ---- server settings -------------------------------------------------------------------

if(NOT CONFIG)
    set(CONFIG "${project_path}/ota_publish.cmake")
endif()
if(EXISTS "${CONFIG}")
    include("${CONFIG}")
endif()
foreach(name OTA_SFTP_HOST OTA_SFTP_USER OTA_SFTP_PORT OTA_SFTP_DIR OTA_SFTP_KEY OTA_PUBLIC_URL)
    if(DEFINED ENV{${name}} AND NOT "$ENV{${name}}" STREQUAL "")
        set(${name} "$ENV{${name}}")
    endif()
endforeach()
foreach(name OTA_SFTP_HOST OTA_SFTP_USER OTA_SFTP_DIR)
    if(NOT ${name})
        message(FATAL_ERROR "${name} is not set. Create ${CONFIG} (see "
                            "examples/minimal/ota_publish.cmake) or set the environment variable.")
    endif()
endforeach()
if(NOT OTA_SFTP_PORT)
    set(OTA_SFTP_PORT 22)
endif()
if(NOT OTA_SFTP_HOST MATCHES "^[A-Za-z0-9.-]+$" OR NOT OTA_SFTP_USER MATCHES "^[A-Za-z0-9._-]+$" OR
   NOT OTA_SFTP_PORT MATCHES "^[0-9]+$" OR NOT OTA_SFTP_DIR MATCHES "^/?[A-Za-z0-9._/-]+$" OR
   OTA_SFTP_DIR MATCHES "(^|/)\\.\\.?(/|$)")
    message(FATAL_ERROR "Invalid server settings (host, user, port or folder).")
endif()
string(REGEX REPLACE "/+$" "" remote_root "${OTA_SFTP_DIR}")
string(REGEX REPLACE "/+$" "" public_root "${OTA_PUBLIC_URL}")
if(CHANNEL STREQUAL "test")
    set(remote "${remote_root}/test")
    set(public "${public_root}/test")
else()
    set(remote "${remote_root}")
    set(public "${public_root}")
    if(NOT DEFINED ENV{GITHUB_ACTIONS} AND NOT FORCE_RELEASE)
        message(FATAL_ERROR "Releases are published by GitHub Actions. To publish a release from "
                            "this computer anyway, add -DFORCE_RELEASE=ON.")
    endif()
endif()

find_program(SFTP sftp)
if(NOT SFTP)
    message(FATAL_ERROR "sftp not found. Windows: Settings > Apps > Optional features > OpenSSH Client.")
endif()
set(sftp_args -oBatchMode=yes -oStrictHostKeyChecking=accept-new -oConnectTimeout=20 -P ${OTA_SFTP_PORT})
if(OTA_SFTP_KEY)
    if(OTA_SFTP_KEY MATCHES "^~")
        if(DEFINED ENV{USERPROFILE})
            set(home "$ENV{USERPROFILE}")
        else()
            set(home "$ENV{HOME}")
        endif()
        string(SUBSTRING "${OTA_SFTP_KEY}" 1 -1 rest)
        set(OTA_SFTP_KEY "${home}${rest}")
    endif()
    string(REPLACE "\\" "/" OTA_SFTP_KEY "${OTA_SFTP_KEY}")
    if(NOT EXISTS "${OTA_SFTP_KEY}")
        message(FATAL_ERROR "SSH key not found: ${OTA_SFTP_KEY}")
    endif()
    list(APPEND sftp_args -i "${OTA_SFTP_KEY}")
endif()
set(login "${OTA_SFTP_USER}@${OTA_SFTP_HOST}")

# Runs an sftp batch. Fails with the server's message unless the name starts
# with "try-"; then sftp_ok tells the result.
function(run_sftp name)
    set(batch "${package}/${name}.sftp")
    list(JOIN ARGN "\n" lines)
    file(WRITE "${batch}" "${lines}\n")
    execute_process(COMMAND "${SFTP}" ${sftp_args} -b "${batch}" "${login}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT result EQUAL 0 AND NOT name MATCHES "^try-")
        message(FATAL_ERROR "SFTP ${name} failed:\n${err}${out}")
    endif()
    if(result EQUAL 0)
        set(sftp_ok TRUE PARENT_SCOPE)
    else()
        set(sftp_ok FALSE PARENT_SCOPE)
    endif()
    set(sftp_output "${out}" PARENT_SCOPE)
endfunction()

# Moves <file>.part over <file>. Servers with the OpenSSH rename extension
# replace the old file in one step; others need it removed first.
function(replace_remote file)
    run_sftp(try-rename "rename \"${remote}/${file}.part\" \"${remote}/${file}\"")
    if(NOT sftp_ok)
        run_sftp(rename "-rm \"${remote}/${file}\"" "rename \"${remote}/${file}.part\" \"${remote}/${file}\"")
    endif()
endfunction()

if(ACTION STREQUAL "list")
    run_sftp(list "pwd" "ls -l" "-ls -l \"${remote_root}\"")
    message(STATUS "Configured folder: ${remote_root} (OTA_SFTP_DIR)")
    message(STATUS "${sftp_output}")
    return()
endif()

# ---- upload ------------------------------------------------------------------------------

message(STATUS "Publishing ${project} ${version} (${target}) to ${login}:${remote} ...")
run_sftp(check "-mkdir \"${remote}\"" "-get \"${remote}/${image_name}\" \"${package}/existing.bin\""
         "-get \"${remote}/${manifest_name}\" \"${package}/previous.json\"")
check_previous("${package}/previous.json" "${CHANNEL} channel on the server")
set(put_image TRUE)
if(EXISTS "${package}/existing.bin")
    file(SHA256 "${package}/existing.bin" existing)
    if(NOT existing STREQUAL hash)
        message(FATAL_ERROR "${image_name} is already on the server with different content. "
                            "Raise PROJECT_VER and build again.")
    endif()
    set(put_image FALSE)
    message(STATUS "${image_name} is already on the server; updating ${manifest_name} only.")
endif()

if(put_image)
    run_sftp(upload-image "put \"${package}/${image_name}\" \"${remote}/${image_name}.part\"")
    replace_remote("${image_name}")
endif()
# The generation file first, the main update file last.
foreach(name ${generation_manifest_name} ${manifest_name})
    run_sftp(upload-json "put \"${package}/${name}\" \"${remote}/${name}.part\"")
    replace_remote("${name}")
endforeach()

# Read both files back and compare.
run_sftp(verify
    "get \"${remote}/${image_name}\" \"${package}/verify.bin\""
    "get \"${remote}/${manifest_name}\" \"${package}/verify.json\""
    "get \"${remote}/${generation_manifest_name}\" \"${package}/verify-g.json\"")
file(SHA256 "${package}/verify.bin" verify_bin)
file(SHA256 "${package}/verify.json" verify_json)
file(SHA256 "${package}/verify-g.json" verify_generation_json)
file(SHA256 "${package}/${manifest_name}" local_json)
if(NOT verify_bin STREQUAL hash OR NOT verify_json STREQUAL local_json OR
   NOT verify_generation_json STREQUAL local_json)
    message(FATAL_ERROR "The files on the server differ from the upload.")
endif()
message(STATUS "Uploaded ${image_name} (${size} bytes), ${generation_manifest_name} and ${manifest_name}")

# Check that the web server delivers the file under the expected address.
if(public_root)
    set(url "${public}/${manifest_name}")
    file(DOWNLOAD "${url}" "${package}/public.json" STATUS status TIMEOUT 30)
    list(GET status 0 code)
    if(code EQUAL 0)
        file(SHA256 "${package}/public.json" public_json)
    endif()
    if(code EQUAL 0 AND public_json STREQUAL local_json)
        message(STATUS "Devices find the update at ${url}")
    else()
        message(WARNING "Uploaded, but ${url} does not deliver the new file (${status}). "
                        "Check OTA_SFTP_DIR and OTA_PUBLIC_URL in ${CONFIG}; "
                        "-DACTION=list shows the server folder.")
    endif()
endif()
