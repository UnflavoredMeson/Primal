# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.

function(primal_reflect target visibility)
    if (NOT TARGET "${target}")
        message(FATAL_ERROR "primal_reflect: target '${target}' does not exist")
    endif ()
    if (NOT visibility STREQUAL "PUBLIC" AND NOT visibility STREQUAL "PRIVATE")
        message(FATAL_ERROR "primal_reflect: visibility must be PUBLIC or PRIVATE")
    endif ()
    if (ARGC LESS 3)
        message(FATAL_ERROR "primal_reflect: provide at least one source file")
    endif ()

    set(_primal_reflect_files)
    set(_primal_reflect_outputs)
    set(_primal_reflect_names)
    foreach (_file IN LISTS ARGN)
        if (IS_ABSOLUTE "${_file}")
            set(_absolute_file "${_file}")
        else ()
            get_filename_component(_absolute_file "${_file}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        endif ()
        if (NOT EXISTS "${_absolute_file}")
            message(FATAL_ERROR "primal_reflect: source file '${_file}' does not exist")
        endif ()
        get_filename_component(_stem "${_absolute_file}" NAME_WE)
        set(_generated_name "${_stem}.generated.h")
        if (_generated_name IN_LIST _primal_reflect_names)
            message(FATAL_ERROR "primal_reflect: multiple inputs would write '${_generated_name}'")
        endif ()
        list(APPEND _primal_reflect_names "${_generated_name}")
        list(APPEND _primal_reflect_files "${_absolute_file}")
        list(APPEND _primal_reflect_outputs "${CMAKE_CURRENT_BINARY_DIR}/reflection/${target}/${_generated_name}")
    endforeach ()

    set(_output_dir "${CMAKE_CURRENT_BINARY_DIR}/reflection/${target}")
    set(_stamp "${_output_dir}/reflect.stamp")
    add_custom_command(
        OUTPUT "${_stamp}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_output_dir}"
        COMMAND "$<TARGET_FILE:PrimalReflectGen>" --out "${_output_dir}" ${_primal_reflect_files}
        COMMAND "${CMAKE_COMMAND}" -E touch "${_stamp}"
        DEPENDS PrimalReflectGen ${_primal_reflect_files}
        BYPRODUCTS ${_primal_reflect_outputs}
        COMMENT "Reflecting ${target}"
        VERBATIM)
    add_custom_target("${target}_reflection" DEPENDS "${_stamp}")
    add_dependencies("${target}" "${target}_reflection")
    target_include_directories("${target}" ${visibility} "${_output_dir}")
endfunction()