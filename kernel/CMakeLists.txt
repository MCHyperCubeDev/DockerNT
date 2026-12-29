cmake_minimum_required(VERSION 3.20)
project(pocketnt CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

file(GLOB POCKETNT_SOURCES CONFIGURE_DEPENDS src/*.cpp src/nt/*.cpp src/win32k/*.cpp)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  # What works on ARM64 code: tracing it, and doing the work of instructions old processors lack.
  list(FILTER POCKETNT_SOURCES EXCLUDE REGEX "/src/(debug|oldcpu|unaligned)\\.cpp$")
  list(APPEND POCKETNT_SOURCES src/arch/x64/cpu.cpp src/arch/x64/enter_regs.S)
else()
  list(APPEND POCKETNT_SOURCES src/arch/arm64/cpu.cpp src/enter.S)
endif()
add_executable(pocketnt ${POCKETNT_SOURCES})
target_compile_options(pocketnt PRIVATE
  -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)
# Static, so the only host code the seccomp filter lets through is this binary and the vDSO.
# Far from where programs are: those that cannot be moved are for 0x400000, where static programs are too.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  # The checks glibc adds take a longjmp from a signal's stack to a thread's own for a mistake.
  target_compile_options(pocketnt PRIVATE -fPIE -U_FORTIFY_SOURCE -fno-omit-frame-pointer -g1)
  target_link_options(pocketnt PRIVATE -static-pie -Wl,-z,noexecstack)
else()
  # x18 holds the Windows TEB while Windows code runs; the kernel must never use it.
  target_compile_options(pocketnt PRIVATE -ffixed-x18 -fno-sanitize=shadow-call-stack)
  target_link_options(pocketnt PRIVATE -static -Wl,-z,noexecstack -Wl,--image-base=0x1F00000000)
endif()

# Makes the root filesystem from an image, in the app and on a computer.
file(GLOB PNTSETUP_SOURCES CONFIGURE_DEPENDS ../setup/*.cpp)
add_executable(pntsetup ${PNTSETUP_SOURCES})
target_compile_options(pntsetup PRIVATE -O2 -Wall -Wextra)
if(ANDROID)
  target_link_options(pntsetup PRIVATE -static)
endif()

# Shared Vulkan ICD bridge components (ring dispatcher, daemon control loop, portable ICD client).
add_library(pntvk_bridge STATIC
  ../driver/vulkan/server_dispatch.cpp
  ../driver/vulkan/daemon_loop.cpp
  ../driver/vulkan/icd_client.cpp)
target_compile_options(pntvk_bridge PRIVATE -Wall -Wextra -Wno-unused-parameter -fno-rtti)

# The process with the phone's Vulkan driver: an ordinary Android program, for Android 13 (Vulkan
# 1.3) and later. On older versions it does not start, and there is only the software adapter.
if(ANDROID)
  file(GLOB PNTGPU_SOURCES CONFIGURE_DEPENDS ../driver/gpu/*.cpp)
  add_executable(pntgpu ${PNTGPU_SOURCES})
  target_compile_options(pntgpu PRIVATE --target=aarch64-linux-android33
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
  target_link_options(pntgpu PRIVATE --target=aarch64-linux-android33 -static-libstdc++)
  target_link_libraries(pntgpu PRIVATE vulkan nativewindow)
  # The standalone Vulkan ICD daemon for Windows Vulkan programs (driver/vulkan).
  add_executable(pntvk ../driver/vulkan/main.cpp ../driver/vulkan/triangle.cpp)
  target_compile_options(pntvk PRIVATE --target=aarch64-linux-android33
    -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -fno-rtti)
  target_link_options(pntvk PRIVATE --target=aarch64-linux-android33 -static-libstdc++)
  target_link_libraries(pntvk PRIVATE pntvk_bridge vulkan)
  # The standalone OpenGL ES 3.x daemon (probe + triangle self-test) for future OpenGL 3+ support.
  add_executable(pntgl ../driver/gl/main.cpp ../driver/gl/glsl_es.cpp)
  target_compile_options(pntgl PRIVATE --target=aarch64-linux-android29
    -Wall -Wextra -Wno-unused-parameter -fno-rtti)
  target_link_options(pntgl PRIVATE --target=aarch64-linux-android29 -static-libstdc++)
  target_link_libraries(pntgl PRIVATE EGL GLESv3)
endif()

# The process that mixes what programs play; on a phone it has the audio, too.
add_executable(pntsound ../driver/sound/main.cpp)
target_compile_options(pntsound PRIVATE -Wall -Wextra)
if(ANDROID)
  target_link_options(pntsound PRIVATE -static-libstdc++)
  target_link_libraries(pntsound PRIVATE aaudio log)
else()
  target_link_options(pntsound PRIVATE -static)
endif()

# On a computer the browser that shows the desktop has the GPU: this passes on to it what programs draw.
if(NOT ANDROID AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64)$")
  file(GLOB PNTGPU_SOURCES CONFIGURE_DEPENDS ../driver/webgpu/*.cpp)
  find_package(Threads REQUIRED)
  add_executable(pntgpu ${PNTGPU_SOURCES} ../driver/gpu/bptc.cpp)
  target_compile_options(pntgpu PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
  target_link_options(pntgpu PRIVATE -static)
  target_link_libraries(pntgpu PRIVATE Threads::Threads)
  find_library(ZLIB_STATIC libz.a)  # zlib1g-dev; without it what goes to the browser is not packed
  if(ZLIB_STATIC)
    target_compile_definitions(pntgpu PRIVATE WEBNT_ZLIB)
    target_link_libraries(pntgpu PRIVATE ${ZLIB_STATIC})
  endif()

  # Packs the desktop's pictures for the browser: only what is new. Without these two the gateway sends them as they are.
  find_library(JPEG_STATIC libjpeg.a)        # libjpeg-turbo8-dev
  find_library(DEFLATE_STATIC libdeflate.a)  # libdeflate-dev
  if(JPEG_STATIC AND DEFLATE_STATIC)
    add_executable(pntpicture ../web/native/pictures.cpp)
    target_compile_options(pntpicture PRIVATE -O2 -Wall -Wextra)
    target_link_options(pntpicture PRIVATE -static)
    target_link_libraries(pntpicture PRIVATE ${JPEG_STATIC} ${DEFLATE_STATIC})
  endif()

  # Packs sound for the browser. Without it the gateway sends it as it is, 16 times as much.
  find_library(OPUS_STATIC libopus.a)  # libopus-dev
  if(OPUS_STATIC)
    add_executable(pntopus ../web/native/sounds.cpp)
    target_include_directories(pntopus PRIVATE /usr/include/opus)
    target_compile_options(pntopus PRIVATE -O2 -Wall -Wextra)
    target_link_options(pntopus PRIVATE -static)
    target_link_libraries(pntopus PRIVATE ${OPUS_STATIC} m)
  endif()
endif()
