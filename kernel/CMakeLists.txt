cmake_minimum_required(VERSION 3.20)
project(pocketnt CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

file(GLOB POCKETNT_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.S src/nt/*.cpp src/win32k/*.cpp)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$" AND NOT ANDROID)
  list(REMOVE_ITEM POCKETNT_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/trap.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/debug.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/oldcpu.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/enter.S")
  list(APPEND POCKETNT_SOURCES src/arch/x64/trap.cpp src/arch/x64/debug.cpp src/arch/x64/oldcpu.cpp src/arch/x64/enter.S)
  add_executable(pocketnt ${POCKETNT_SOURCES})
  target_include_directories(pocketnt PRIVATE src)
  target_compile_options(pocketnt PRIVATE -fPIE -fno-rtti -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
  target_link_options(pocketnt PRIVATE -static-pie -pthread -Wl,-z,noexecstack)
else()
  add_executable(pocketnt ${POCKETNT_SOURCES})
  # ARM64 x18 holds the Windows TEB while Windows code runs.
  target_compile_options(pocketnt PRIVATE -ffixed-x18 -fno-sanitize=shadow-call-stack
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -fno-rtti)
  target_link_options(pocketnt PRIVATE -static -Wl,-z,noexecstack -Wl,--image-base=0x1F00000000)
endif()

# Makes the root filesystem from an image, in the app and on a computer.
file(GLOB PNTSETUP_SOURCES CONFIGURE_DEPENDS ../setup/*.cpp)
add_executable(pntsetup ${PNTSETUP_SOURCES})
target_compile_options(pntsetup PRIVATE -O2 -Wall -Wextra)
if(ANDROID)
  target_link_options(pntsetup PRIVATE -static)
endif()

# The process with the phone's Vulkan driver: an ordinary Android program, for Android 13 (Vulkan
# 1.3) and later. On older versions it does not start, and there is only the software adapter.
if(ANDROID)
  file(GLOB PNTGPU_SOURCES CONFIGURE_DEPENDS ../driver/gpu/*.cpp)
  add_executable(pntgpu ${PNTGPU_SOURCES})
  target_compile_options(pntgpu PRIVATE --target=aarch64-linux-android33
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
  target_link_options(pntgpu PRIVATE --target=aarch64-linux-android33 -static-libstdc++)
  target_link_libraries(pntgpu PRIVATE vulkan)
  # The process with the phone's audio.
  add_executable(pntsound ../driver/sound/main.cpp)
  target_compile_options(pntsound PRIVATE -Wall -Wextra)
  target_link_options(pntsound PRIVATE -static-libstdc++)
  target_link_libraries(pntsound PRIVATE aaudio log)
endif()
