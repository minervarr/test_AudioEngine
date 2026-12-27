# test_AudioEngine: tests, benchmark and smoke-test tools of the audio_engine.
# The engine lives in a SIBLING repository (src_AudioEngine); the documentation (manual, Lean proofs)
# in another sibling (doc_AudioEngine). Nothing is nested; override the paths with the cache variables.
#
#   cmake -S test_AudioEngine -B build -G Ninja && cmake --build build && ctest --test-dir build
#   (add -DAE_NAVA_DIR=/path/to/src_MusicCreator to also build and run nava_decoder_test; the .nava
#    example it decodes lives in test_MusicCreator: see AE_NAVA_EXAMPLES_DIR below)
#
# Before the first configure, src_AudioEngine needs its vendored libraries (see its CMakeLists):
#   git -C ../src_AudioEngine submodule update --init   (libusb, libFLAC)
#   (scripts/linux/build.sh and scripts/windows/build.ps1 do configure + build + ctest for you)
#   python3 scripts/initialize_files.py                  (mpg123 + LAME into ../src_AudioEngine/third_party; only for the MP3 backend)
cmake_minimum_required(VERSION 3.22)
project(audio_engine_tests LANGUAGES C CXX)

set(AE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src_AudioEngine" CACHE PATH
    "Path of the audio_engine repository (src_AudioEngine)")
set(AE_DOC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../doc_AudioEngine" CACHE PATH
    "Path of the audio_engine documentation repository (doc_AudioEngine): test catalogue and Lean proofs")

get_filename_component(AE_SRC_DIR "${AE_SRC_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
get_filename_component(AE_DOC_DIR "${AE_DOC_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
if(NOT EXISTS "${AE_SRC_DIR}/CMakeLists.txt" OR NOT EXISTS "${AE_SRC_DIR}/include")
  message(FATAL_ERROR
    "test_AudioEngine: the engine (src_AudioEngine) was not found at '${AE_SRC_DIR}'.\n"
    "Clone/place src_AudioEngine next to test_AudioEngine, or pass -DAE_SRC_DIR=/path/to/src_AudioEngine.")
endif()
if(NOT EXISTS "${AE_DOC_DIR}/manual/chapters")
  message(WARNING "test_AudioEngine: doc_AudioEngine not found at '${AE_DOC_DIR}'. "
                  "The meta tests audio_catalog_check and audio_lean_proofs will FAIL with a message. "
                  "Pass -DAE_DOC_DIR=/path/to/doc_AudioEngine.")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The tests were Debug-only in the monolith; here Debug is simply the default for this repository.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

# The engine is built as a subproject (libraries only). It defines ae_core, ae_usb, ae_alsa, ae_jack,
# ae_bluetooth, ae_flac, ae_mp3, ae_dsd and (with AE_NAVA_DIR) ae_nava and the cache variable AE_NAVA_DIR.
add_subdirectory("${AE_SRC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/engine")
set(AE_ROOT     "${AE_SRC_DIR}")
set(AE_BACKENDS "${AE_SRC_DIR}/backends")
set(TESTS_DIR   "${CMAKE_CURRENT_SOURCE_DIR}")

# --- DSP tests + benchmark ----------------------------------------------------
# Plain assert(), no test framework, `#undef NDEBUG` in the source so the asserts survive optimization.
#   dsp_null_test - the bit-exactness gate: a frozen copy of the DSP as it stood before any optimization;
#                   the live code must produce identical output.
#   dsp_bench     - ns/sample for the same paths (-O3 even in Debug: unoptimized code measures nothing).
# backends/usb is on the include path for usb_pack.h only (header-only, libusb-free).
add_executable(dsp_null_test ${TESTS_DIR}/tests/dsp_null_test.cpp)
target_link_libraries(dsp_null_test PRIVATE ae_core)
target_include_directories(dsp_null_test PRIVATE ${AE_BACKENDS}/usb)

# A2DP SBC negotiation and RTP framing: pure, asserted against capability bytes read off real hardware.
add_executable(a2dp_sbc_test
    ${TESTS_DIR}/tests/a2dp_sbc_test.cpp
    ${AE_BACKENDS}/bluetooth/a2dp_sbc.cpp)
target_include_directories(a2dp_sbc_test PRIVATE ${AE_ROOT})

# Reference EQ word-length reduction (core/dsp/requantize.h), asserted as PROPERTIES. Header-only.
add_executable(requantize_test ${TESTS_DIR}/tests/requantize_test.cpp)
target_link_libraries(requantize_test PRIVATE ae_core)

# The SPSC byte ring (core/buffer/ring_buffer.h): contract + degenerate capacities. Header-only.
add_executable(ring_buffer_test ${TESTS_DIR}/tests/ring_buffer_test.cpp)
target_link_libraries(ring_buffer_test PRIVATE ae_core)

# The Lean model (lean/AudioProofs.lean) against the real code, and the two-step LCG jump against the code before it.
add_executable(audio_math_test ${TESTS_DIR}/tests/audio_math_test.cpp)
target_link_libraries(audio_math_test PRIVATE ae_core)
target_include_directories(audio_math_test PRIVATE ${TESTS_DIR}/tests)
# SIMD kernels (core/dsp/simd.h): each ISA bit-identical to the frozen scalar loops; plus the throughput bench.
add_executable(dsp_simd_test ${TESTS_DIR}/tests/dsp_simd_test.cpp)
target_link_libraries(dsp_simd_test PRIVATE ae_core)
add_executable(dsp_simd_bench EXCLUDE_FROM_ALL ${TESTS_DIR}/tests/dsp_simd_bench.cpp)
target_link_libraries(dsp_simd_bench PRIVATE ae_core)
target_compile_options(dsp_simd_bench PRIVATE -O3)
# not a test: ns/sample of the optimised Requantizer against the original
add_executable(requantize_bench EXCLUDE_FROM_ALL ${TESTS_DIR}/tests/requantize_bench.cpp)
target_link_libraries(requantize_bench PRIVATE ae_core)
target_include_directories(requantize_bench PRIVATE ${TESTS_DIR}/tests)
target_compile_options(requantize_bench PRIVATE -O3)

add_executable(dsp_bench ${TESTS_DIR}/tests/dsp_bench.cpp)
target_link_libraries(dsp_bench PRIVATE ae_core)
target_include_directories(dsp_bench PRIVATE ${AE_BACKENDS}/usb)

enable_testing()
# SKIP_RETURN_CODE 77 is the automake convention; none of these tests needs hardware.
foreach(t dsp_null_test dsp_bench dsp_simd_test a2dp_sbc_test requantize_test ring_buffer_test audio_math_test)
  add_test(NAME ${t} COMMAND ${t})
  set_tests_properties(${t} PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)
  if(MSVC)
    target_compile_options(${t} PRIVATE /O2 /fp:precise)
  else()
    target_compile_options(${t} PRIVATE -O3 -Wall)
  endif()
endforeach()

# NAVA decoder: decodes a real example through ae::NavaDecoder (see the test header). Registered ONLY when
# AE_NAVA_DIR (cache variable defined by the engine; path to src_MusicCreator) points at a checkout.
# The example file lives in the SIBLING test_MusicCreator (examples/lacrimosa/v5-piano.nava), not in
# src_MusicCreator: AE_NAVA_EXAMPLES_DIR points at that repository (default: the sibling, if present).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../test_MusicCreator/examples")
  set(_ae_nava_ex_default "${CMAKE_CURRENT_SOURCE_DIR}/../test_MusicCreator")
else()
  set(_ae_nava_ex_default "")
endif()
set(AE_NAVA_EXAMPLES_DIR "${_ae_nava_ex_default}" CACHE PATH
    "Path of test_MusicCreator (holds examples/lacrimosa/v5-piano.nava used by nava_decoder_test)")
if(TARGET ae_nava)
  if(NOT EXISTS "${AE_NAVA_EXAMPLES_DIR}/examples/lacrimosa/v5-piano.nava")
    message(WARNING "test_AudioEngine: examples/lacrimosa/v5-piano.nava not found under AE_NAVA_EXAMPLES_DIR='${AE_NAVA_EXAMPLES_DIR}'; "
                    "nava_decoder_test will fail. Pass -DAE_NAVA_EXAMPLES_DIR=/path/to/test_MusicCreator.")
  endif()
  add_executable(nava_decoder_test ${TESTS_DIR}/tests/nava_decoder_test.cpp)
  target_link_libraries(nava_decoder_test PRIVATE ae_nava nava)
  target_compile_options(nava_decoder_test PRIVATE -Wall)
  target_compile_definitions(nava_decoder_test PRIVATE
      NAVA_EXAMPLE="${AE_NAVA_EXAMPLES_DIR}/examples/lacrimosa/v5-piano.nava")
  add_test(NAME nava_decoder_test COMMAND nava_decoder_test)
  set_tests_properties(nava_decoder_test PROPERTIES TIMEOUT 600)
endif()


# --- optional GPU experiment: floatToInt16Dither on the GPU (needs the sibling src_VulkanCompute and glslc) ---
set(AE_VKC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../src_VulkanCompute" CACHE PATH
    "Path of the vk_compute repository (src_VulkanCompute), for the optional GPU dither test")
get_filename_component(AE_VKC_DIR "${AE_VKC_DIR}" ABSOLUTE BASE_DIR "${CMAKE_BINARY_DIR}")
find_program(AE_GLSLC glslc)
if(EXISTS "${AE_VKC_DIR}/CMakeLists.txt" AND AE_GLSLC)
  if(NOT TARGET vkc)
    add_subdirectory("${AE_VKC_DIR}" "${CMAKE_BINARY_DIR}/vkc_src" EXCLUDE_FROM_ALL)
  endif()
  set(AE_GPU_SPV "${CMAKE_BINARY_DIR}/gpu/dither_jump.spv")
  add_custom_command(OUTPUT "${AE_GPU_SPV}" COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/gpu"
                     COMMAND ${AE_GLSLC} -fshader-stage=compute "${TESTS_DIR}/gpu/dither_jump.comp" -o "${AE_GPU_SPV}"
                     DEPENDS "${TESTS_DIR}/gpu/dither_jump.comp")
  add_custom_target(ae_gpu_shaders ALL DEPENDS "${AE_GPU_SPV}")
  add_executable(gpu_dither_test ${TESTS_DIR}/tests/gpu_dither_test.cpp)
  target_link_libraries(gpu_dither_test PRIVATE vkc)
  target_include_directories(gpu_dither_test PRIVATE ${AE_SRC_DIR}/include)
  target_compile_definitions(gpu_dither_test PRIVATE AE_GPU_SPV="${AE_GPU_SPV}")
  add_dependencies(gpu_dither_test ae_gpu_shaders)
  add_test(NAME gpu_dither_test COMMAND gpu_dither_test --spv ${AE_GPU_SPV})
  set_tests_properties(gpu_dither_test PROPERTIES TIMEOUT 600 SKIP_RETURN_CODE 77)
else()
  message(STATUS "test_AudioEngine: src_VulkanCompute or glslc not found: gpu_dither_test is not built")
endif()

# Meta tests: the manual's test catalogue (doc_AudioEngine) must list every test; the Lean proofs
# (doc_AudioEngine/proofs: models of requantizer, ring buffer, USB packing and SBC/RTP arithmetic) must build.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
  add_test(NAME audio_catalog_check COMMAND ${Python3_EXECUTABLE} -I ${TESTS_DIR}/tools/check_test_catalog.py
           ${AE_DOC_DIR}/manual/chapters/05-test-catalogue.tex)
endif()
add_test(NAME audio_lean_proofs COMMAND sh ${TESTS_DIR}/tools/lean_check.sh ${AE_DOC_DIR}/proofs)
set_tests_properties(audio_lean_proofs PROPERTIES LABELS proofs SKIP_RETURN_CODE 77)

# --- smoke-test tools (Linux only) --------------------------------------------
if(UNIX AND NOT APPLE AND NOT ANDROID)
  option(AUDIO_ENGINE_BUILD_TOOLS "Build capture/play smoke-test executables" ON)
  if(AUDIO_ENGINE_BUILD_TOOLS)
    add_executable(list_usb_devices    tools/list_usb_devices.cpp)
    target_link_libraries(list_usb_devices ae_usb)
    if(TARGET ae_bluetooth)
      add_executable(list_bluetooth_sinks tools/list_bluetooth_sinks.cpp)
      target_link_libraries(list_bluetooth_sinks ae_bluetooth)
      target_include_directories(list_bluetooth_sinks PRIVATE ${AE_ROOT})
      add_executable(play_wav_to_bluetooth tools/play_wav_to_bluetooth.cpp)
      target_link_libraries(play_wav_to_bluetooth ae_bluetooth)
      target_include_directories(play_wav_to_bluetooth PRIVATE ${AE_ROOT} ${TESTS_DIR}/tools)
      add_executable(bt_stream_probe tools/bt_stream_probe.cpp)
      target_link_libraries(bt_stream_probe ae_bluetooth)
      target_include_directories(bt_stream_probe PRIVATE ${AE_ROOT})
    endif()
    add_executable(capture_usb_to_wav  tools/capture_usb_to_wav.cpp)
    target_link_libraries(capture_usb_to_wav ae_usb)
    add_executable(list_alsa_devices   tools/list_alsa_devices.cpp)
    target_link_libraries(list_alsa_devices ae_alsa)
    add_executable(capture_alsa_to_wav tools/capture_alsa_to_wav.cpp)
    target_link_libraries(capture_alsa_to_wav ae_alsa)
    add_executable(play_wav_to_alsa    tools/play_wav_to_alsa.cpp)
    target_link_libraries(play_wav_to_alsa ae_alsa)
    if(TARGET ae_jack)
      add_executable(list_jack_ports     tools/list_jack_ports.cpp)
      target_link_libraries(list_jack_ports ae_jack)
      add_executable(capture_jack_to_wav tools/capture_jack_to_wav.cpp)
      target_link_libraries(capture_jack_to_wav ae_jack)
      add_executable(play_wav_to_jack    tools/play_wav_to_jack.cpp)
      target_link_libraries(play_wav_to_jack ae_jack)
    endif()
  endif()
endif()

# --- Assembly experiment (x86-64 only, off by default): hand-written AVX2 twins of the simd.h kernels, see doc_AudioEngine/ASM_EXPERIMENT.tex ---
option(AE_ASM_EXPERIMENT "Build the hand-written AVX2 assembly kernels, their test and benchmark" OFF)
if(AE_ASM_EXPERIMENT AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
  enable_language(ASM)
  add_library(ae_asm_kernels STATIC asm/dsp_avx2.S)
  add_executable(asm_dsp_test ${TESTS_DIR}/tests/asm_dsp_test.cpp)
  target_include_directories(asm_dsp_test PRIVATE asm)
  target_link_libraries(asm_dsp_test PRIVATE ae_asm_kernels ae_core)
  add_test(NAME asm_dsp_test COMMAND asm_dsp_test)
  add_executable(asm_dsp_bench EXCLUDE_FROM_ALL ${TESTS_DIR}/tests/asm_dsp_bench.cpp)
  target_include_directories(asm_dsp_bench PRIVATE asm)
  target_link_libraries(asm_dsp_bench PRIVATE ae_asm_kernels ae_core)
endif()
