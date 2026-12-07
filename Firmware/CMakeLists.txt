cmake_minimum_required(VERSION 3.21)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_CURRENT_BINARY_DIR)
    message(FATAL_ERROR "Use an out-of-source build directory, for example cmake -S Firmware -B Firmware/build.")
endif()

set(CONFIG_BOARD_VERSION "" CACHE STRING "ODrive board version, as marked on the hardware")
set(board_versions v3.1 v3.2 v3.3 v3.4-24V v3.4-48V v3.5-24V v3.5-48V v3.6-24V v3.6-56V)
set_property(CACHE CONFIG_BOARD_VERSION PROPERTY STRINGS ${board_versions})
if(NOT CONFIG_BOARD_VERSION IN_LIST board_versions)
    list(JOIN board_versions ", " supported_boards)
    message(FATAL_ERROR "Set CONFIG_BOARD_VERSION to a supported board: ${supported_boards}")
endif()
string(REGEX MATCH "^v3\\.([1-6])(-([0-9]+)V)?$" board_match "${CONFIG_BOARD_VERSION}")
set(board_minor "${CMAKE_MATCH_1}")
set(board_voltage "${CMAKE_MATCH_3}")
if(NOT board_voltage)
    set(board_voltage 24)
endif()

set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/arm-none-eabi.cmake"
    CACHE FILEPATH "Arm GNU toolchain definition")
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build configuration" FORCE)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Export the compilation database")

project(ODriveFirmware LANGUAGES C CXX ASM)

if(NOT CMAKE_CROSSCOMPILING OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "Use the Arm GNU Toolchain (arm-none-eabi) to build ODrive firmware.")
endif()
message(STATUS "Building ODrive ${CONFIG_BOARD_VERSION}")

option(CONFIG_STRICT "Treat compiler warnings as errors" OFF)
option(CONFIG_USE_LTO "Enable link-time optimization" OFF)

find_package(Python3 REQUIRED COMPONENTS Interpreter)

set(python "${Python3_EXECUTABLE}" -B)
set(generator "${CMAKE_CURRENT_SOURCE_DIR}/interface_generator_stub.py")
set(generator_impl "${CMAKE_CURRENT_SOURCE_DIR}/../tools/fibre-tools/interface_generator.py")
set(definitions "${CMAKE_CURRENT_SOURCE_DIR}/odrive-interface.yaml")
set(autogen_dir "${CMAKE_CURRENT_BINARY_DIR}/autogen")

function(generate_interface_header name)
    set(template "${CMAKE_CURRENT_SOURCE_DIR}/fibre-cpp/${name}_template.j2")
    set(output "${autogen_dir}/${name}.hpp")
    add_custom_command(
        OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${autogen_dir}"
        COMMAND ${python} "${generator}" --definitions "${definitions}"
                --template "${template}" --output "${output}" ${ARGN}
        DEPENDS "${definitions}" "${generator}" "${generator_impl}" "${template}"
        VERBATIM
    )
    set(interface_headers ${interface_headers} "${output}" PARENT_SCOPE)
endfunction()

generate_interface_header(interfaces)
generate_interface_header(function_stubs)
generate_interface_header(endpoints --generate-endpoints ODrive3)
generate_interface_header(type_info)
add_custom_target(firmware_interfaces DEPENDS ${interface_headers})

# Refresh Git version metadata at every build, while preserving the C file's
# timestamp whenever the version bytes have stayed the same.
set(version_source "${autogen_dir}/version.c")
add_custom_target(firmware_version
    BYPRODUCTS "${version_source}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${autogen_dir}"
    COMMAND ${python} "${CMAKE_CURRENT_SOURCE_DIR}/../tools/odrive/version.py"
            --output "${version_source}.tmp"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${version_source}.tmp" "${version_source}"
    COMMAND "${CMAKE_COMMAND}" -E rm -f "${version_source}.tmp"
    VERBATIM
)

include(cmake/firmware-sources.cmake)

add_executable(ODriveFirmware ${firmware_sources} "${version_source}")
add_dependencies(ODriveFirmware firmware_interfaces firmware_version)
set_target_properties(ODriveFirmware PROPERTIES
    SUFFIX ".elf"
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

# C and C++ includes use the same autogen/ prefix in both build systems.
target_include_directories(ODriveFirmware PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
    ${firmware_includes}
)
target_compile_definitions(ODriveFirmware PRIVATE
    HW_VERSION_MAJOR=3
    HW_VERSION_MINOR=${board_minor}
    HW_VERSION_VOLTAGE=${board_voltage}
    STM32F405xx ARM_MATH_CM4 FPU_FPV4 USE_HAL_DRIVER
    "__weak=__attribute__((weak))"
    "__packed=__attribute__((__packed__))"
    FIBRE_ENABLE_SERVER=1 FIBRE_ENABLE_CLIENT=0 FIBRE_ENABLE_EVENT_LOOP=0
    FIBRE_ALLOW_HEAP=0 FIBRE_MAX_LOG_VERBOSITY=0 FIBRE_DEFAULT_LOG_VERBOSITY=2
    FIBRE_ENABLE_LIBUSB_BACKEND=0 FIBRE_ENABLE_TCP_SERVER_BACKEND=0
    FIBRE_ENABLE_TCP_CLIENT_BACKEND=0
)

set(cpu_flags -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard)
target_compile_options(ODriveFirmware PRIVATE
    ${cpu_flags}
    -g -ffunction-sections -fdata-sections
    -Wall -Wdouble-promotion -Wfloat-conversion -Wno-psabi -Wno-nonnull
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-register>
    "$<$<CONFIG:Debug>:-Og;-gdwarf-2>"
    $<$<NOT:$<CONFIG:Debug>>:-O2>
    # The Tup release build keeps firmware assertions enabled.
    -UNDEBUG
    $<$<BOOL:${CONFIG_STRICT}>:-Werror>
    $<$<BOOL:${CONFIG_USE_LTO}>:-flto>
)

set(linker_script "${CMAKE_CURRENT_SOURCE_DIR}/Board/v3/STM32F405RGTx_FLASH.ld")
set(image_dir "${CMAKE_CURRENT_BINARY_DIR}")
if(CMAKE_CONFIGURATION_TYPES)
    string(APPEND image_dir "/$<CONFIG>")
endif()
set(firmware_map "${image_dir}/ODriveFirmware.map")
set_property(TARGET ODriveFirmware APPEND PROPERTY LINK_DEPENDS "${linker_script}")
target_link_options(ODriveFirmware PRIVATE
    ${cpu_flags}
    "--specs=nosys.specs"
    "LINKER:-T,${linker_script}"
    "LINKER:--cref,--gc-sections,--undefined=uxTopUsedPriority"
    "LINKER:--undefined=_printf_float,--undefined=_scanf_float"
    "LINKER:-Map,${firmware_map}"
    $<$<BOOL:${CONFIG_USE_LTO}>:-flto>
)
target_link_libraries(ODriveFirmware PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/CMSIS/Lib/GCC/libarm_cortexM4lf_math.a"
    c m nosys
)
add_custom_command(TARGET ODriveFirmware POST_BUILD
    BYPRODUCTS "${firmware_map}"
    COMMAND "${CMAKE_SIZE}" "$<TARGET_FILE:ODriveFirmware>"
    VERBATIM
)

set(firmware_hex "${image_dir}/ODriveFirmware.hex")
set(firmware_bin "${image_dir}/ODriveFirmware.bin")
add_custom_command(
    OUTPUT "${firmware_hex}" "${firmware_bin}"
    COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:ODriveFirmware>" "${firmware_hex}"
    COMMAND "${CMAKE_OBJCOPY}" -O binary -S "$<TARGET_FILE:ODriveFirmware>" "${firmware_bin}"
    DEPENDS ODriveFirmware
    VERBATIM
)
add_custom_target(firmware_images ALL DEPENDS "${firmware_hex}" "${firmware_bin}")
