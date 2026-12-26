cmake_minimum_required(VERSION 3.20)
project(fennec_cortex_cmake C ASM)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT FENNEC)
    set(FENNEC "${CMAKE_CURRENT_SOURCE_DIR}/../../fennec")
endif()
if(NOT EXISTS "${FENNEC}")
    message(FATAL_ERROR "Fennec executable not found: ${FENNEC}")
endif()

get_filename_component(FENNEC "${FENNEC}" ABSOLUTE)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
get_filename_component(APP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../cortex_m_app" ABSOLUTE)
set(GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${GEN_DIR}")

set(GATEWAY_FNC "${REPO_ROOT}/examples/modbus_gateway/gateway.fncx")
set(UPDATER_FNC "${REPO_ROOT}/examples/ota_updater/updater.fncx")

add_custom_command(
    OUTPUT "${GEN_DIR}/gateway.a" "${GEN_DIR}/gateway.c" "${GEN_DIR}/gateway.h"
    COMMAND "${FENNEC}" lib "${GATEWAY_FNC}" -o "${GEN_DIR}/gateway.a" --kernel
    WORKING_DIRECTORY "${REPO_ROOT}"
    DEPENDS "${GATEWAY_FNC}" "${FENNEC}" "${REPO_ROOT}/lib/modbus.fncx"
            "${REPO_ROOT}/lib/modbus_stream.fncx" "${REPO_ROOT}/lib/framing.fncx"
    VERBATIM
)
add_custom_command(
    OUTPUT "${GEN_DIR}/updater.a" "${GEN_DIR}/updater.c" "${GEN_DIR}/updater.h"
    COMMAND "${FENNEC}" lib "${UPDATER_FNC}" -o "${GEN_DIR}/updater.a" --kernel
    WORKING_DIRECTORY "${REPO_ROOT}"
    DEPENDS "${UPDATER_FNC}" "${FENNEC}" "${REPO_ROOT}/lib/ota.fncx"
            "${REPO_ROOT}/lib/framing.fncx"
    VERBATIM
)

add_executable(app.elf
    main.c
    src/uart_link.c
    "${GEN_DIR}/gateway.c"
    "${GEN_DIR}/updater.c"
    "${APP_ROOT}/bsp/bsp.c"
    "${APP_ROOT}/bsp/startup.S"
)
set_target_properties(app.elf PROPERTIES OUTPUT_NAME app SUFFIX ".elf" LINK_DEPENDS "${APP_ROOT}/bsp/linker.ld")
target_include_directories(app.elf PRIVATE
    include
    "${GEN_DIR}"
    "${APP_ROOT}/include"
)
target_compile_definitions(app.elf PRIVATE UART_LINK_SIMULATED_PEER=1)
target_compile_options(app.elf PRIVATE
    $<$<COMPILE_LANGUAGE:ASM>:-mthumb>
    $<$<COMPILE_LANGUAGE:ASM>:-mcpu=cortex-m3>
    $<$<COMPILE_LANGUAGE:C>:-ffreestanding>
    $<$<COMPILE_LANGUAGE:C>:-ffunction-sections>
    $<$<COMPILE_LANGUAGE:C>:-fdata-sections>
    $<$<COMPILE_LANGUAGE:C>:-mthumb>
    $<$<COMPILE_LANGUAGE:C>:-mcpu=cortex-m3>
)
target_compile_options(app.elf PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-Wall>
    $<$<COMPILE_LANGUAGE:C>:-Wextra>
    $<$<COMPILE_LANGUAGE:C>:-Werror>
    $<$<COMPILE_LANGUAGE:C>:-Wshadow>
    $<$<COMPILE_LANGUAGE:C>:-Wconversion>
    $<$<COMPILE_LANGUAGE:C>:-Wsign-conversion>
    $<$<COMPILE_LANGUAGE:C>:-Wstrict-prototypes>
    $<$<COMPILE_LANGUAGE:C>:-Wmissing-prototypes>
)
target_link_options(app.elf PRIVATE
    -mcpu=cortex-m3
    -mthumb
    -nostdlib
    -Wl,--gc-sections
    -Wl,--no-warn-rwx-segments
    "-T${APP_ROOT}/bsp/linker.ld"
)
target_link_libraries(app.elf PRIVATE gcc)

find_program(QEMU_SYSTEM_ARM qemu-system-arm)
if(QEMU_SYSTEM_ARM)
    add_custom_target(run
        COMMAND "${QEMU_SYSTEM_ARM}"
            -M lm3s6965evb
            -display none
            -serial stdio
            -monitor none
            -semihosting-config enable=on,target=native
            -kernel $<TARGET_FILE:app.elf>
        DEPENDS app.elf
        USES_TERMINAL
    )
endif()
