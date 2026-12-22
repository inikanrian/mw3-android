# libbfbc2recomp.so: clean-room Win32 runtime + Lazy JIT (or optional ARM64 AOT bundle)
# + D3D9 bridge over DXVK Native for arm64-v8a (16-KiB page aligned, ARMv8.0-A baseline).
cmake_minimum_required(VERSION 3.22)
project(bfbc2recomp C CXX ASM)
set(AC_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(PCRECOMP ${AC_ROOT}/third_party/pcrecomp)
option(AC_LAZY_JIT "Build clean-room Lazy JIT arm64 library (zero generated C)" ON)
set(AC_JIT_LIB "" CACHE FILEPATH "path to arm64 libacjit.a")
set(AC_AOT_BUNDLE "" CACHE FILEPATH "optional precompiled ARM64 AOT bundle (.bin) linked into libbfbc2recomp.so")
set(DXVK_SOURCE ${AC_ROOT}/work/dxvk9-source CACHE PATH "prepared DXVK")
file(GLOB RT_SOURCES CONFIGURE_DEPENDS ${AC_ROOT}/runtime/src/*.c)

set(COMMON_DEFS RECOMP_STRICT_ICALL RECOMP_X87_WINDOW "RECOMP_TLS=__thread" RECOMP_CPU_STRUCT RECOMP_CPU_TLS_SLOT=2 RECOMP_FAST_DISPATCH AC_LAZY_JIT)

foreach(v CMAKE_SHARED_LINKER_FLAGS CMAKE_SHARED_LINKER_FLAGS_RELEASE CMAKE_EXE_LINKER_FLAGS)
  if(DEFINED ${v})
    string(REPLACE "-Wl,--fix-cortex-a53-843419" "" ${v} "${${v}}")
    string(REPLACE "--fix-cortex-a53-843419" "" ${v} "${${v}}")
  endif()
endforeach()

add_link_options("-Wl,-z,max-page-size=16384")

add_subdirectory(${AC_ROOT}/gfx/dxvk9 dxvk9)
add_library(ac_d3d9 STATIC ${AC_ROOT}/gfx/d3d9/d3d9_bridge.cpp ${AC_ROOT}/gfx/d3d9/d3d9_glue.cpp)
target_include_directories(ac_d3d9 PRIVATE ${AC_ROOT}/runtime/include ${PCRECOMP}/runtime/recomp32 ${AC_ROOT}/gfx/d3d9)
target_link_libraries(ac_d3d9 PRIVATE ac_dxvk9)
target_compile_definitions(ac_d3d9 PRIVATE ${COMMON_DEFS})
target_compile_options(ac_d3d9 PRIVATE -O3 -march=armv8-a -moutline-atomics -fno-stack-protector -flto=thin -g -w -fno-strict-aliasing -fsigned-char)
set_property(TARGET ac_d3d9 PROPERTY POSITION_INDEPENDENT_CODE ON)

set(ADRENO_DIR "")
if(EXISTS ${AC_ROOT}/third_party/libadrenotools/CMakeLists.txt)
  set(ADRENO_DIR ${AC_ROOT}/third_party/libadrenotools)
  add_subdirectory(${ADRENO_DIR} adrenotools)
endif()

set(AOT_SOURCES "")
if(AC_AOT_BUNDLE AND EXISTS "${AC_AOT_BUNDLE}")
  set(AOT_ASM "${CMAKE_CURRENT_BINARY_DIR}/aot_bundle.S")
  file(WRITE "${AOT_ASM}"
    ".section .rodata.aot_bundle,\"a\",@progbits\n"
    ".balign 16\n"
    ".globl ac_aot_bundle_start\n"
    ".hidden ac_aot_bundle_start\n"
    "ac_aot_bundle_start:\n"
    "  .incbin \"${AC_AOT_BUNDLE}\"\n"
    ".globl ac_aot_bundle_end\n"
    ".hidden ac_aot_bundle_end\n"
    "ac_aot_bundle_end:\n")
  list(APPEND AOT_SOURCES "${AOT_ASM}")
endif()

add_library(bfbc2recomp SHARED ${CMAKE_CURRENT_SOURCE_DIR}/jni_main.c ${CMAKE_CURRENT_SOURCE_DIR}/vk_driver.cpp ${RT_SOURCES} ${AOT_SOURCES})
target_include_directories(bfbc2recomp PRIVATE ${AC_ROOT}/runtime/include ${PCRECOMP}/runtime/recomp32)
target_compile_definitions(bfbc2recomp PRIVATE ${COMMON_DEFS})
if(AOT_SOURCES)
  target_compile_definitions(bfbc2recomp PRIVATE AC_AOT_BUNDLE=1)
endif()
if(ADRENO_DIR)
  target_compile_definitions(bfbc2recomp PRIVATE AC_ADRENOTOOLS)
  target_link_libraries(bfbc2recomp PRIVATE adrenotools)
  target_link_options(bfbc2recomp PRIVATE "-Wl,--exclude-libs,libadrenotools.a:liblinkernsbypass.a")
endif()
target_compile_options(bfbc2recomp PRIVATE -O2 -march=armv8-a -moutline-atomics -fno-stack-protector -g -Wall -Wno-unused-parameter -Wno-missing-field-initializers -fno-strict-aliasing -fsigned-char)
target_link_libraries(bfbc2recomp PRIVATE ${AC_JIT_LIB} ac_d3d9 ac_dxvk9 vulkan aaudio log android m z)
target_link_options(bfbc2recomp PRIVATE "-Wl,-z,max-page-size=16384")
set_target_properties(bfbc2recomp PROPERTIES LINKER_LANGUAGE CXX)
