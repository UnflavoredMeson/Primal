# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

cmake_minimum_required(VERSION 3.28)
if (POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif ()
include(FetchContent)

if (NOT DEFINED PRIMAL_TEST_ASSET_OUTPUT_DIR)
    message(FATAL_ERROR "PRIMAL_TEST_ASSET_OUTPUT_DIR must be set")
endif ()

set(_asset_marker "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/.extracted")
if (EXISTS "${_asset_marker}")
    message(STATUS "EngineTest assets are already extracted")
    return()
endif ()

FetchContent_Declare(PrimalEngineTestAssets
        URL      "https://www.dropbox.com/scl/fi/hdjgbdjo09nb76ni7ef1h/EngineTestAssets.zip?rlkey=iovobxovyosktny6t85vfkiwa&st=42q50fbx&dl=1"
        URL_HASH SHA256=5D130987004C874CA465FBD56E84DD04B95F3BAE53B97A08E64C3F11E1637D4A
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_GetProperties(PrimalEngineTestAssets)
if (NOT primalenginetestassets_POPULATED)
    FetchContent_Populate(PrimalEngineTestAssets)
endif ()

file(MAKE_DIRECTORY "${PRIMAL_TEST_ASSET_OUTPUT_DIR}")
file(GLOB _asset_entries LIST_DIRECTORIES TRUE "${primalenginetestassets_SOURCE_DIR}/*")
foreach (_asset_entry IN LISTS _asset_entries)
    get_filename_component(_asset_name "${_asset_entry}" NAME)
    if (_asset_name STREQUAL "IBL")
        file(COPY "${_asset_entry}/" DESTINATION "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl")
    else ()
        file(COPY "${_asset_entry}" DESTINATION "${PRIMAL_TEST_ASSET_OUTPUT_DIR}")
    endif ()
endforeach ()

if (NOT WIN32)
    foreach (_set IN ITEMS Set1 Set2 Set3 Set4)
        if (EXISTS "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl/${_set}")
            string(TOLOWER "${_set}" _lower_set)
            if (EXISTS "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl/${_lower_set}")
                file(COPY "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl/${_set}/"
                        DESTINATION "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl/${_lower_set}")
                file(REMOVE_RECURSE "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl/${_set}")
            else ()
                file(RENAME "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl/${_set}"
                        "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/ibl/${_lower_set}")
            endif ()
        endif ()
    endforeach ()

    file(REMOVE_RECURSE "${PRIMAL_TEST_ASSET_OUTPUT_DIR}/IBL")
endif ()
file(TOUCH "${_asset_marker}")