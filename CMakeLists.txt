# Courier SDK for Zephyr.
# SPDX-License-Identifier: Apache-2.0

if(NOT CONFIG_COURIER)
  return()
endif()

# --- Rust core --------------------------------------------------------------------------------
# The protocol core is a repository of its own. This SDK does not contain a copy. Order:
# CMake variable COURIER_CORE_DIR, environment variable COURIER_CORE_DIR, directory "courier"
# beside this repository (the path that west.yml uses).
if(NOT DEFINED COURIER_CORE_DIR)
  if(DEFINED ENV{COURIER_CORE_DIR})
    set(COURIER_CORE_DIR $ENV{COURIER_CORE_DIR})
  else()
    set(COURIER_CORE_DIR ${CMAKE_CURRENT_LIST_DIR}/../courier)
  endif()
endif()
get_filename_component(COURIER_CORE_DIR "${COURIER_CORE_DIR}" ABSOLUTE)
if(NOT EXISTS ${COURIER_CORE_DIR}/crates/courier-zephyr/Cargo.toml)
  message(FATAL_ERROR
    "Courier: the Rust core is not in ${COURIER_CORE_DIR}. Check out the courier repository "
    "there, or pass -DCOURIER_CORE_DIR=<path>. See docs/getting-started.md.")
endif()
if(NOT CONFIG_ARCH_POSIX AND NOT CONFIG_HW_STACK_PROTECTION)
  message(WARNING
    "Courier: CONFIG_HW_STACK_PROTECTION is off. A stack overflow of the Courier thread then "
    "damages memory and does not end in a reset.")
endif()

# --- Rust target ------------------------------------------------------------------------------
if(CONFIG_ARCH_POSIX)
  # native_sim runs as a Linux process. The library is built for the host of the simulator.
  if(DEFINED NATIVE_TARGET_HOST)
    set(courier_host ${NATIVE_TARGET_HOST})
  else()
    set(courier_host ${CMAKE_HOST_SYSTEM_PROCESSOR})
  endif()
  if(courier_host MATCHES "aarch64|arm64")
    if(NOT CONFIG_64BIT)
      message(FATAL_ERROR "Courier: on an arm64 host use the board native_sim/native/64.")
    endif()
    set(COURIER_RUST_TARGET aarch64-unknown-linux-gnu)
  elseif(courier_host MATCHES "arm")
    set(COURIER_RUST_TARGET armv7-unknown-linux-gnueabihf)
  elseif(CONFIG_64BIT)
    set(COURIER_RUST_TARGET x86_64-unknown-linux-gnu)
  else()
    set(COURIER_RUST_TARGET i686-unknown-linux-gnu)
  endif()
elseif(CONFIG_CPU_CORTEX_M33 OR CONFIG_CPU_CORTEX_M35P OR CONFIG_CPU_CORTEX_M55)
  if(CONFIG_FPU AND CONFIG_FP_HARDABI)
    set(COURIER_RUST_TARGET thumbv8m.main-none-eabihf)
  else()
    set(COURIER_RUST_TARGET thumbv8m.main-none-eabi)
  endif()
elseif(CONFIG_CPU_CORTEX_M4 OR CONFIG_CPU_CORTEX_M7)
  if(CONFIG_FPU AND CONFIG_FP_HARDABI)
    set(COURIER_RUST_TARGET thumbv7em-none-eabihf)
  else()
    set(COURIER_RUST_TARGET thumbv7em-none-eabi)
  endif()
else()
  message(FATAL_ERROR "Courier: no Rust target is defined for this CPU. See docs/porting.md.")
endif()

string(REPLACE "-" "_" courier_t ${COURIER_RUST_TARGET})
# bindgen replaces only the hyphens of the target name, cc-rs also the dot.
set(courier_bindgen_t ${courier_t})
string(REPLACE "." "_" courier_t ${courier_t})

# --- C compiler and headers for the C part of liboscore (cc-rs, bindgen) ----------------------
set(courier_env "CC_${courier_t}=${CMAKE_C_COMPILER}" "AR_${courier_t}=${CMAKE_AR}")
if(NOT CONFIG_ARCH_POSIX)
  # The architecture flags of the Zephyr build, so that the objects have the same ABI.
  zephyr_get_compile_options_for_lang_as_string(C courier_c_options)
  set(courier_cflags "")
  foreach(flag -mcpu -mthumb -mfloat-abi -mfpu -mabi -march -mfp16-format -mcmse)
    string(REGEX MATCHALL "${flag}[^ ;]*" courier_match "${CMAKE_C_FLAGS} ${TOOLCHAIN_C_FLAGS}")
    foreach(m ${courier_match})
      list(APPEND courier_cflags ${m})
    endforeach()
  endforeach()
  list(REMOVE_DUPLICATES courier_cflags)
  list(JOIN courier_cflags " " courier_cflags)
  # Headers of the C library of the toolchain (string.h, stdint.h) for cc-rs and for libclang.
  execute_process(
    COMMAND ${CMAKE_C_COMPILER} ${TOOLCHAIN_C_FLAGS} -print-sysroot
    OUTPUT_VARIABLE courier_sysroot OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  execute_process(
    COMMAND ${CMAKE_C_COMPILER} ${TOOLCHAIN_C_FLAGS} -print-file-name=include
    OUTPUT_VARIABLE courier_gcc_include OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  set(courier_clang_args "-I${courier_gcc_include}")
  if(courier_sysroot)
    string(APPEND courier_clang_args " -I${courier_sysroot}/include")
  endif()
  list(APPEND courier_env
    "CFLAGS_${courier_t}=${courier_cflags} -ffunction-sections -fdata-sections"
    "BINDGEN_EXTRA_CLANG_ARGS_${courier_bindgen_t}=${courier_clang_args}")
elseif(CMAKE_C_COMPILER_TARGET OR CROSS_COMPILE)
  # Cross build of native_sim, for example for a 32-bit ARM Linux gateway.
  execute_process(
    COMMAND ${CMAKE_C_COMPILER} -print-sysroot
    OUTPUT_VARIABLE courier_sysroot OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if(courier_sysroot)
    list(APPEND courier_env
      "BINDGEN_EXTRA_CLANG_ARGS_${courier_bindgen_t}=--sysroot=${courier_sysroot} -I${courier_sysroot}/include")
  endif()
endif()

if(CONFIG_COURIER_RUST_OPT_SIZE)
  list(APPEND courier_env "COURIER_RUST_OPT=s")
else()
  list(APPEND courier_env "COURIER_RUST_OPT=3")
endif()

find_program(COURIER_CARGO cargo REQUIRED)

set(COURIER_RUST_DIR ${CMAKE_BINARY_DIR}/courier-rust)
set(COURIER_RUST_OUT ${COURIER_RUST_DIR}/${COURIER_RUST_TARGET}/release/libcourier_zephyr.a)
set(COURIER_RUST_LIB ${COURIER_RUST_DIR}/libcourier_zephyr.a)

# Cargo decides whether the library is up to date. The target therefore runs in every build.
#
# The crate liboscore defines the C symbols `abort` and `assert` for targets without a C
# library. Zephyr has its own `abort`. The second command makes both symbols of the library
# weak, so that the definition of the C library wins and the link has no duplicate.
add_custom_target(courier_rust_build ALL
  COMMAND ${CMAKE_COMMAND} -E env ${courier_env}
          ${CMAKE_CURRENT_LIST_DIR}/scripts/build-rust-lib.sh ${COURIER_CORE_DIR}
          ${COURIER_RUST_TARGET} ${COURIER_RUST_DIR} "${CONFIG_COURIER_RUST_FEATURES}"
  COMMAND ${CMAKE_OBJCOPY} --weaken-symbol=abort --weaken-symbol=assert
          ${COURIER_RUST_OUT} ${COURIER_RUST_LIB}
  BYPRODUCTS ${COURIER_RUST_LIB}
  WORKING_DIRECTORY ${COURIER_CORE_DIR}
  COMMENT "Courier: cargo builds the device stack for ${COURIER_RUST_TARGET}"
  USES_TERMINAL
  VERBATIM)

add_library(courier_rust STATIC IMPORTED GLOBAL)
set_target_properties(courier_rust PROPERTIES IMPORTED_LOCATION ${COURIER_RUST_LIB})
add_dependencies(courier_rust courier_rust_build)

# --- C part: public API and ports --------------------------------------------------------------
zephyr_include_directories(include)

zephyr_library_named(courier)
zephyr_library_sources(
  src/abi_check.c
  src/courier.c
  src/port_storage_nvs.c
  src/port_random.c
  src/port_fatal.c
)
if(NOT CONFIG_COURIER_CUSTOM_RADIO)
  zephyr_library_sources(src/port_ble.c)
endif()
if(CONFIG_COURIER_CLIENT)
  zephyr_library_sources(src/client.c)
  zephyr_linker_sources(SECTIONS src/client.ld)
endif()
zephyr_library_sources_ifdef(CONFIG_COURIER_SHELL src/shell.c)
zephyr_library_sources_ifdef(CONFIG_COURIER_FW_UPDATE src/ota.c)
if(CONFIG_COURIER_DIAGNOSTICS)
  zephyr_library_sources(
    src/diagnostics.c
    src/diagnostics_capture.c
    src/diagnostics_message.c
  )
  zephyr_library_sources_ifdef(CONFIG_COURIER_DIAGNOSTICS_LOG src/diagnostics_log.c)
  if(NOT CONFIG_ARCH_POSIX)
    # A note with the SHA-1 of the linked content. The report names its build with it.
    zephyr_ld_options(${LINKERFLAGPREFIX},--build-id=sha1)
    zephyr_linker_sources(ROM_SECTIONS src/diagnostics.ld)
    zephyr_library_sources(src/arm_stack_walk.c)
    zephyr_linker_sources(ROM_SECTIONS src/arm_stack_walk.ld)
    zephyr_cc_option(-funwind-tables)
  endif()
endif()
add_dependencies(courier courier_rust_build)
zephyr_link_libraries(courier_rust)

if(CONFIG_ARCH_POSIX AND NOT CONFIG_COURIER_INSECURE_TEST_RNG)
  # Random numbers of the host. The file is built in the context of the simulator runner,
  # with the C library of the host.
  target_sources(native_simulator INTERFACE ${CMAKE_CURRENT_LIST_DIR}/src/port_random_host.c)
endif()
