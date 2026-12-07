set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR arm)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(ARM_COMPILER_PATH "" CACHE PATH "Directory containing the Arm GNU Toolchain executables")
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ARM_COMPILER_PATH)

if(ARM_COMPILER_PATH)
    set(arm_tool_search PATHS "${ARM_COMPILER_PATH}" NO_DEFAULT_PATH)
endif()

find_program(CMAKE_C_COMPILER arm-none-eabi-gcc ${arm_tool_search} REQUIRED)
find_program(CMAKE_CXX_COMPILER arm-none-eabi-g++ ${arm_tool_search} REQUIRED)
set(CMAKE_ASM_COMPILER "${CMAKE_C_COMPILER}")

find_program(CMAKE_OBJCOPY arm-none-eabi-objcopy ${arm_tool_search} REQUIRED)
find_program(CMAKE_SIZE arm-none-eabi-size ${arm_tool_search} REQUIRED)
