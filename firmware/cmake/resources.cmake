idf_build_get_property(python PYTHON)
set(resource_dir "${CMAKE_BINARY_DIR}/resources")
set(resource_inputs
        "${CMAKE_SOURCE_DIR}/components/service/web/index.html"
        "${CMAKE_SOURCE_DIR}/components/service/web/app.css"
        "${CMAKE_SOURCE_DIR}/components/service/web/app.js"
        "${CMAKE_SOURCE_DIR}/components/sound/feedback/brightness.pcm"
        "${CMAKE_SOURCE_DIR}/components/sound/feedback/volume.pcm")
set(pack "${CMAKE_SOURCE_DIR}/tools/flash-assets.py")
add_custom_command(OUTPUT "${resource_dir}/index.html.gz" "${resource_dir}/app.css.gz"
        "${resource_dir}/app.js.gz" "${resource_dir}/brightness.pcm" "${resource_dir}/volume.pcm"
        COMMAND "${python}" "${pack}" resources "${resource_dir}" ${resource_inputs}
        DEPENDS "${pack}" ${resource_inputs} VERBATIM)
add_custom_target(resource_files DEPENDS "${resource_dir}/index.html.gz" "${resource_dir}/app.css.gz"
        "${resource_dir}/app.js.gz" "${resource_dir}/brightness.pcm" "${resource_dir}/volume.pcm")
if(IDF_TARGET STREQUAL "linux")
    idf_component_get_property(service_lib service COMPONENT_LIB)
    target_compile_definitions(${service_lib} PRIVATE RESOURCE_ROOT="${resource_dir}")
    add_dependencies(${service_lib} resource_files)
else()
    fatfs_create_partition_image(resources "${resource_dir}" FLASH_IN_PROJECT)
    add_dependencies(fatfs_resources_bin resource_files)
    add_custom_command(TARGET fatfs_resources_bin POST_BUILD
            COMMAND "${python}" "${pack}" volume-id "${CMAKE_BINARY_DIR}/resources.bin" VERBATIM)
    foreach(rom seabios vgabios)
        set(image "${CMAKE_BINARY_DIR}/${rom}.bin")
        if(rom STREQUAL "seabios")
            set(input bios)
        else()
            set(input vgabios)
        endif()
        set(source "${CMAKE_BINARY_DIR}/esp-idf/main/${input}.bin")
        add_custom_command(OUTPUT "${image}" COMMAND "${python}" "${pack}" ${rom} "${image}" "${source}"
                DEPENDS "${pack}" "${source}" VERBATIM)
        add_custom_target(${rom}_image ALL DEPENDS "${image}")
        add_dependencies(${rom}_image embedded_${input})
        esp_partition_register_target(${rom} "${image}" FLASH_IN_PROJECT DEPENDS ${rom}_image)
    endforeach()
    idf_build_get_property(mt32 ESP386_MT32)
    if(mt32)
        esp386_dependency(mt32_control)
        esp386_dependency(mt32_pcm)
        set(image "${CMAKE_BINARY_DIR}/mt32.bin")
        add_custom_command(OUTPUT "${image}"
                COMMAND "${python}" "${pack}" mt32 "${image}" "${mt32_control_FILE}" "${mt32_pcm_FILE}"
                DEPENDS "${pack}" "${CMAKE_SOURCE_DIR}/tools/mt32_image.py" "${mt32_control_FILE}" "${mt32_pcm_FILE}" VERBATIM)
        add_custom_target(mt32_image ALL DEPENDS "${image}")
        esp_partition_register_target(mt32 "${image}" FLASH_IN_PROJECT DEPENDS mt32_image)
    endif()
endif()

if(NOT IDF_TARGET STREQUAL "linux")
    idf_component_get_property(system_lib esp_system COMPONENT_LIB)
    get_target_property(options ${system_lib} INTERFACE_LINK_OPTIONS)
    if(NOT "SHELL:-T sections.ld" IN_LIST options)
        message(FATAL_ERROR "ESP-IDF linker script option changed")
    endif()
    set(ld_dir "${CMAKE_BINARY_DIR}/esp-idf/esp_system/ld")
    set(layout "${ld_dir}/esp386.ld")
    set(generator "${CMAKE_SOURCE_DIR}/tools/flash-layout.py")
    add_custom_command(OUTPUT "${layout}"
            COMMAND "${python}" "${generator}" "${ld_dir}/sections.ld" "${layout}"
            DEPENDS "${ld_dir}/sections.ld" "${generator}" VERBATIM)
    add_custom_target(flash_layout DEPENDS "${layout}")
    add_dependencies(${CMAKE_PROJECT_NAME}.elf flash_layout)
    set_property(TARGET ${CMAKE_PROJECT_NAME}.elf APPEND PROPERTY LINK_DEPENDS "${layout}")
    list(TRANSFORM options REPLACE "^SHELL:-T sections.ld$" "SHELL:-T esp386.ld")
    set_property(TARGET ${system_lib} PROPERTY INTERFACE_LINK_OPTIONS "${options}")
endif()
