cmake_minimum_required(VERSION 3.21)
project(appbridge LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
# The sealed-channel diagnostic is intentionally separate from the
# Linux plugin and does not install or configure any display driver.
if(WIN32)
  if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The Zako channel probe requires 64-bit Windows")
  endif()
  add_executable(appbridge-vdd-probe adapters/zako/probe.cpp)
  target_include_directories(appbridge-vdd-probe PRIVATE include)
  target_link_libraries(appbridge-vdd-probe PRIVATE d3d11 dxgi dxguid setupapi)
  enable_testing()
  add_executable(vdd-channel-test tests/vdd_channel.cpp)
  target_include_directories(vdd-channel-test PRIVATE include)
  add_test(NAME vdd-channel-contract COMMAND vdd-channel-test)
  add_test(NAME vdd-probe-help COMMAND appbridge-vdd-probe --help)
  add_executable(vdd-gpu-test tests/vdd_gpu.cpp)
  target_include_directories(vdd-gpu-test PRIVATE include)
  target_link_libraries(vdd-gpu-test PRIVATE d3d11 dxgi dxguid)
  add_test(NAME vdd-metadata-mapping COMMAND vdd-gpu-test --mapping-only)
  # GPU/driver-dependent full fixture is explicitly invoked, not generic CI.
  return()
endif()
find_package(libobs CONFIG REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL REQUIRED IMPORTED_TARGET sdl2)
find_package(OpenGL REQUIRED)
find_package(X11 REQUIRED)
find_package(Threads REQUIRED)
add_executable(appbridge-fixture tests/fixture.cpp)
target_link_libraries(appbridge-fixture PRIVATE PkgConfig::SDL OpenGL::GL Threads::Threads)
add_executable(capture-test tests/capture.cpp)
target_link_libraries(capture-test PRIVATE OBS::libobs X11::X11 Threads::Threads)
add_library(appbridge-pcm MODULE src/pcm_source.cpp)
set_target_properties(appbridge-pcm PROPERTIES PREFIX "")
target_include_directories(appbridge-pcm PRIVATE include)
target_link_libraries(appbridge-pcm PRIVATE OBS::libobs Threads::Threads)
add_library(appbridge-sender SHARED src/sender.cpp)
target_include_directories(appbridge-sender PUBLIC include)
add_executable(pcm-test tests/pcm_protocol.cpp)
target_include_directories(pcm-test PRIVATE include)
enable_testing()
add_test(NAME pcm-protocol COMMAND pcm-test)
target_link_libraries(appbridge-fixture PRIVATE appbridge-sender)
add_executable(pcm-sender-test tests/pcm_sender.cpp)
target_link_libraries(pcm-sender-test PRIVATE appbridge-sender)
add_test(NAME pcm-sender COMMAND pcm-sender-test)
set_tests_properties(pcm-sender PROPERTIES TIMEOUT 5)
add_executable(bass-obs-test tests/bass_obs.cpp)
target_link_libraries(bass-obs-test PRIVATE OBS::libobs Threads::Threads X11::X11)

add_executable(capture-socket-test tests/capture_socket.cpp)
add_test(NAME capture-socket-address COMMAND capture-socket-test)

add_executable(pcm-endpoint-test tests/pcm_endpoint.cpp)
target_link_libraries(pcm-endpoint-test PRIVATE appbridge-sender)
add_test(NAME pcm-endpoint COMMAND pcm-endpoint-test)
set_tests_properties(pcm-endpoint PROPERTIES TIMEOUT 5)

add_executable(frame-sender-test tests/frame_sender.cpp)
target_link_libraries(frame-sender-test PRIVATE appbridge-sender)
add_test(NAME frame-sender COMMAND frame-sender-test)
set_tests_properties(frame-sender PROPERTIES TIMEOUT 5)

add_executable(marker-test tests/marker_test.cpp)
target_include_directories(marker-test PRIVATE include)
add_test(NAME marker-identity COMMAND marker-test)
target_include_directories(capture-test PRIVATE include)

add_executable(pacing-test tests/pacing.cpp)
target_include_directories(pacing-test PRIVATE include)
add_test(NAME pacing-recovery COMMAND pacing-test)

add_executable(pcm-recovery-test tests/pcm_recovery.cpp)
target_include_directories(pcm-recovery-test PRIVATE include)
add_test(NAME pcm-recovery COMMAND pcm-recovery-test)
add_executable(pcm-recovery-obs-test tests/pcm_recovery_obs.cpp)
target_link_libraries(pcm-recovery-obs-test PRIVATE OBS::libobs X11::X11 Threads::Threads appbridge-sender)
add_executable(audio-trace-test tests/audio_trace.cpp)
target_include_directories(audio-trace-test PRIVATE include)
add_test(NAME audio-trace COMMAND audio-trace-test)
add_executable(visual-probe-test tests/visual_probe.cpp)
target_include_directories(visual-probe-test PRIVATE include)
add_test(NAME visual-probe COMMAND visual-probe-test)

add_executable(queue-clock-test tests/queue_clock.cpp)
target_include_directories(queue-clock-test PRIVATE include)
add_test(NAME queue-clock COMMAND queue-clock-test)

add_executable(gap-recovery-test tests/gap_recovery.cpp)
target_include_directories(gap-recovery-test PRIVATE include)
add_test(NAME gap-recovery COMMAND gap-recovery-test)

add_executable(vdd-channel-test tests/vdd_channel.cpp)
target_include_directories(vdd-channel-test PRIVATE include)
add_test(NAME vdd-channel-contract COMMAND vdd-channel-test)

# Qualification only: no runtime dependency, auto-fetch, listener or change
# to ordinary AppBridge builds. Use an explicitly prepared upstream build.
option(APPBRIDGE_RATCAST_QUALIFICATION "Build the experimental loopback-only Ratcast media targets" OFF)
if(APPBRIDGE_RATCAST_QUALIFICATION)
  set(APPBRIDGE_RATCAST_SOURCE "" CACHE PATH "Qualified Ratcast source directory")
  set(APPBRIDGE_RATCAST_BUILD "" CACHE PATH "Qualified Ratcast static build directory")
  foreach(path IN ITEMS
      "${APPBRIDGE_RATCAST_SOURCE}/libratcast/include/ratcast/ratcast.h"
      "${APPBRIDGE_RATCAST_BUILD}/libratcast/include/ratcast/export.h"
      "${APPBRIDGE_RATCAST_SOURCE}/external/librats/src/librats/bindings/rats.h"
      "${APPBRIDGE_RATCAST_BUILD}/lib/libratcast.a"
      "${APPBRIDGE_RATCAST_BUILD}/external/librats/lib/librats.a")
    if(NOT EXISTS "${path}")
      message(FATAL_ERROR "Ratcast qualification dependency missing: ${path}")
    endif()
  endforeach()
  add_executable(appbridge-ratcast-packet-queue-test tests/ratcast_packet_queue.cpp)
  target_include_directories(appbridge-ratcast-packet-queue-test PRIVATE include)
  target_link_libraries(appbridge-ratcast-packet-queue-test PRIVATE Threads::Threads)
  add_test(NAME ratcast-packet-queue COMMAND appbridge-ratcast-packet-queue-test)
  set_tests_properties(ratcast-packet-queue PROPERTIES TIMEOUT 15)
  add_executable(appbridge-ratcast-playout-test tests/ratcast_playout.cpp)
  target_include_directories(appbridge-ratcast-playout-test PRIVATE include)
  add_test(NAME ratcast-playout-order COMMAND appbridge-ratcast-playout-test)
  find_program(APPBRIDGE_FFMPEG ffmpeg REQUIRED)
  add_executable(appbridge-ratcast-loopback adapters/ratcast/media_loopback.cpp)
  target_compile_definitions(appbridge-ratcast-loopback PRIVATE RATCAST_STATIC_DEFINE)
  target_include_directories(appbridge-ratcast-loopback SYSTEM PRIVATE
    "${APPBRIDGE_RATCAST_SOURCE}/libratcast/include"
    "${APPBRIDGE_RATCAST_BUILD}/libratcast/include"
    "${APPBRIDGE_RATCAST_SOURCE}/external/librats/src"
    "${APPBRIDGE_RATCAST_BUILD}/external/librats/src")
  target_link_libraries(appbridge-ratcast-loopback PRIVATE
    "${APPBRIDGE_RATCAST_BUILD}/lib/libratcast.a"
    "${APPBRIDGE_RATCAST_BUILD}/external/librats/lib/librats.a" Threads::Threads)
  add_test(NAME ratcast-media-loopback COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_media_loopback.sh"
    "$<TARGET_FILE:appbridge-ratcast-loopback>" "${APPBRIDGE_FFMPEG}")
  set_tests_properties(ratcast-media-loopback PROPERTIES TIMEOUT 30)
  find_program(APPBRIDGE_XVFB_RUN xvfb-run REQUIRED)
  pkg_check_modules(RATCAST_AV REQUIRED IMPORTED_TARGET libavformat libavcodec libavutil libswscale libswresample)
  add_library(appbridge-ratcast MODULE adapters/ratcast/obs_receiver.cpp adapters/ratcast/obs_output.cpp)
  set_target_properties(appbridge-ratcast PROPERTIES PREFIX "")
  target_include_directories(appbridge-ratcast PRIVATE include)
  target_compile_definitions(appbridge-ratcast PRIVATE RATCAST_STATIC_DEFINE)
  target_include_directories(appbridge-ratcast SYSTEM PRIVATE
    "${APPBRIDGE_RATCAST_SOURCE}/libratcast/include"
    "${APPBRIDGE_RATCAST_BUILD}/libratcast/include"
    "${APPBRIDGE_RATCAST_SOURCE}/external/librats/src"
    "${APPBRIDGE_RATCAST_BUILD}/external/librats/src")
  target_link_libraries(appbridge-ratcast PRIVATE
    "${APPBRIDGE_RATCAST_BUILD}/lib/libratcast.a"
    "${APPBRIDGE_RATCAST_BUILD}/external/librats/lib/librats.a" Threads::Threads OBS::libobs PkgConfig::RATCAST_AV)
  add_executable(appbridge-ratcast-obs-test tests/ratcast_obs.cpp)
  target_compile_definitions(appbridge-ratcast-obs-test PRIVATE RATCAST_STATIC_DEFINE)
  target_include_directories(appbridge-ratcast-obs-test SYSTEM PRIVATE
    "${APPBRIDGE_RATCAST_SOURCE}/libratcast/include"
    "${APPBRIDGE_RATCAST_BUILD}/libratcast/include"
    "${APPBRIDGE_RATCAST_SOURCE}/external/librats/src"
    "${APPBRIDGE_RATCAST_BUILD}/external/librats/src")
  target_link_libraries(appbridge-ratcast-obs-test PRIVATE
    "${APPBRIDGE_RATCAST_BUILD}/lib/libratcast.a"
    "${APPBRIDGE_RATCAST_BUILD}/external/librats/lib/librats.a" Threads::Threads OBS::libobs X11::X11)
  add_test(NAME ratcast-obs-loopback COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_obs.sh"
    "$<TARGET_FILE:appbridge-ratcast-obs-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_FFMPEG}" "${APPBRIDGE_XVFB_RUN}")
  add_test(NAME ratcast-obs-scheduled-burst COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_obs.sh"
    "$<TARGET_FILE:appbridge-ratcast-obs-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_FFMPEG}" "${APPBRIDGE_XVFB_RUN}" scheduled)
  add_test(NAME ratcast-obs-cancel-restart COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_obs.sh"
    "$<TARGET_FILE:appbridge-ratcast-obs-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_FFMPEG}" "${APPBRIDGE_XVFB_RUN}" cancel)
  add_test(NAME ratcast-obs-auto-reconnect COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_obs.sh"
    "$<TARGET_FILE:appbridge-ratcast-obs-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_FFMPEG}" "${APPBRIDGE_XVFB_RUN}" reconnect)
  add_test(NAME ratcast-obs-media-gap COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_obs.sh"
    "$<TARGET_FILE:appbridge-ratcast-obs-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_FFMPEG}" "${APPBRIDGE_XVFB_RUN}" gap)
  set_tests_properties(ratcast-obs-media-gap PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
  set_tests_properties(ratcast-obs-auto-reconnect PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
  set_tests_properties(ratcast-obs-cancel-restart PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
  set_tests_properties(ratcast-obs-loopback ratcast-obs-scheduled-burst PROPERTIES TIMEOUT 30)
  set_tests_properties(ratcast-obs-scheduled-burst PROPERTIES RUN_SERIAL TRUE)
  add_executable(appbridge-ratcast-output-test tests/ratcast_output.cpp)
  target_include_directories(appbridge-ratcast-output-test PRIVATE include)
  target_link_libraries(appbridge-ratcast-output-test PRIVATE OBS::libobs X11::X11 Threads::Threads)
  add_test(NAME ratcast-output-loopback COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
    "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}")
  add_test(NAME ratcast-output-disconnect COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
    "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}" fault)
  add_test(NAME ratcast-output-recover COMMAND bash
    "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
    "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}" recover)
  set_tests_properties(ratcast-output-recover PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
  set_tests_properties(ratcast-output-loopback ratcast-output-disconnect PROPERTIES TIMEOUT 30)
  # Timing qualification is a same-host controlled-load measurement.
  # Parallel software-GL OBS processes contend for CPU during startup.
  set_tests_properties(ratcast-output-loopback PROPERTIES RUN_SERIAL TRUE)
  option(APPBRIDGE_RATCAST_FRONTEND "Build optional OBS Ratcast sender controls" OFF)
  if(APPBRIDGE_RATCAST_FRONTEND)
    find_package(obs-frontend-api CONFIG REQUIRED)
    find_package(Qt6 REQUIRED COMPONENTS Widgets)
    add_library(appbridge-ratcast-controls MODULE adapters/ratcast/frontend.cpp)
    set_target_properties(appbridge-ratcast-controls PROPERTIES PREFIX "")
    target_link_libraries(appbridge-ratcast-controls PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Widgets)
    add_executable(appbridge-ratcast-panel-test tests/ratcast_output.cpp)
    target_compile_definitions(appbridge-ratcast-panel-test PRIVATE APPBRIDGE_RATCAST_PANEL_TEST=1)
    target_include_directories(appbridge-ratcast-panel-test PRIVATE include adapters/ratcast)
    target_link_libraries(appbridge-ratcast-panel-test PRIVATE OBS::libobs X11::X11 Threads::Threads Qt6::Widgets)
    add_test(NAME ratcast-output-panel COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_PANEL=1 QT_QPA_PLATFORM=offscreen bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
      "$<TARGET_FILE:appbridge-ratcast-panel-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}")
    set_tests_properties(ratcast-output-panel PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
    option(APPBRIDGE_RATCAST_DESKTOP_TEST "Run isolated full OBS desktop frontend qualification" OFF)
    if(APPBRIDGE_RATCAST_DESKTOP_TEST)
      find_program(APPBRIDGE_OBS_DESKTOP obs REQUIRED)
      add_library(appbridge-ratcast-desktop-fixture MODULE tests/ratcast_desktop_fixture.cpp)
      set_target_properties(appbridge-ratcast-desktop-fixture PROPERTIES PREFIX "")
      target_link_libraries(appbridge-ratcast-desktop-fixture PRIVATE OBS::libobs OBS::obs-frontend-api Qt6::Widgets)
      add_test(NAME ratcast-desktop COMMAND bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_desktop.sh"
        "${APPBRIDGE_OBS_DESKTOP}" "${APPBRIDGE_XVFB_RUN}"
        "$<TARGET_FILE:appbridge-ratcast>" "$<TARGET_FILE:appbridge-ratcast-controls>"
        "$<TARGET_FILE:appbridge-ratcast-desktop-fixture>")
      set_tests_properties(ratcast-desktop PROPERTIES RUN_SERIAL TRUE TIMEOUT 45)
    endif()

  endif()
  option(APPBRIDGE_RATCAST_GPU_SOURCE "Build opt-in NVIDIA EGL GPU receiver" OFF)
  if(APPBRIDGE_RATCAST_GPU_SOURCE)
    pkg_check_modules(RATCAST_GPU_EGL REQUIRED IMPORTED_TARGET egl)
    find_path(APPBRIDGE_GPU_CUDA_INCLUDE cuda.h REQUIRED)
    find_library(APPBRIDGE_GPU_CUDA_DRIVER cuda REQUIRED)
    target_compile_definitions(appbridge-ratcast PRIVATE APPBRIDGE_RATCAST_GPU_SOURCE=1)
    target_include_directories(appbridge-ratcast PRIVATE "${APPBRIDGE_GPU_CUDA_INCLUDE}")
    target_link_libraries(appbridge-ratcast PRIVATE PkgConfig::RATCAST_GPU_EGL OpenGL::GL "${APPBRIDGE_GPU_CUDA_DRIVER}")
    add_test(NAME ratcast-obs-gpu COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_obs.sh"
      "$<TARGET_FILE:appbridge-ratcast-obs-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_FFMPEG}" "${APPBRIDGE_XVFB_RUN}" gpu)
    set_tests_properties(ratcast-obs-gpu PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
    add_test(NAME ratcast-obs-gpu-reconnect COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_obs.sh"
      "$<TARGET_FILE:appbridge-ratcast-obs-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_FFMPEG}" "${APPBRIDGE_XVFB_RUN}" gpu-reconnect)
    set_tests_properties(ratcast-obs-gpu-reconnect PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)

    add_test(NAME ratcast-output-gpu COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_GPU=1 bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
      "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}" gpu)
    set_tests_properties(ratcast-output-gpu PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)

  endif()
  option(APPBRIDGE_RATCAST_CUDA_GL_TEST "Qualify CUDA decoded-plane transfer in a separate NVIDIA GL context" OFF)
  if(APPBRIDGE_RATCAST_CUDA_GL_TEST)
    pkg_check_modules(RATCAST_EGL REQUIRED IMPORTED_TARGET egl)
    find_path(APPBRIDGE_CUDA_INCLUDE cuda.h REQUIRED)
    find_library(APPBRIDGE_CUDA_DRIVER cuda REQUIRED)
    add_executable(appbridge-ratcast-cuda-gl-test tests/ratcast_cuda_gl.cpp)
    target_include_directories(appbridge-ratcast-cuda-gl-test PRIVATE adapters/ratcast "${APPBRIDGE_CUDA_INCLUDE}")
    target_link_libraries(appbridge-ratcast-cuda-gl-test PRIVATE PkgConfig::SDL OpenGL::GL PkgConfig::RATCAST_AV PkgConfig::RATCAST_EGL OBS::libobs X11::X11 Threads::Threads "${APPBRIDGE_CUDA_DRIVER}")
    add_test(NAME ratcast-cuda-gl COMMAND bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_cuda_gl.sh" "$<TARGET_FILE:appbridge-ratcast-cuda-gl-test>" "${APPBRIDGE_FFMPEG}")
    set_tests_properties(ratcast-cuda-gl PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
  endif()
  option(APPBRIDGE_RATCAST_NVDEC_TEST "Run explicit NVIDIA hardware decoding qualification" OFF)
  if(APPBRIDGE_RATCAST_NVDEC_TEST)
    add_test(NAME ratcast-output-nvdec COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_NVDEC=1 bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
      "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}")
    set_tests_properties(ratcast-output-nvdec PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
  endif()
  option(APPBRIDGE_RATCAST_NVENC_TEST "Run explicit NVIDIA hardware encoding qualification" OFF)
  if(APPBRIDGE_RATCAST_NVENC_TEST)
    # The OBS NVENC module locates its capability probe next to the
    # running executable, not through PATH.
    find_program(APPBRIDGE_OBS_NVENC_PROBE obs-nvenc-test REQUIRED)
    add_custom_command(TARGET appbridge-ratcast-output-test POST_BUILD
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different
        "${APPBRIDGE_OBS_NVENC_PROBE}" "$<TARGET_FILE_DIR:appbridge-ratcast-output-test>/obs-nvenc-test")
    add_test(NAME ratcast-output-nvenc COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_NVENC=1 bash
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
      "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}")
    set_tests_properties(ratcast-output-nvenc PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
    if(APPBRIDGE_RATCAST_FRONTEND)
      add_test(NAME ratcast-output-panel-nvenc COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_PANEL=1 APPBRIDGE_RATCAST_NVENC=1 QT_QPA_PLATFORM=offscreen bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
        "$<TARGET_FILE:appbridge-ratcast-panel-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}")
      set_tests_properties(ratcast-output-panel-nvenc PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
      add_custom_command(TARGET appbridge-ratcast-panel-test POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${APPBRIDGE_OBS_NVENC_PROBE}" "$<TARGET_FILE_DIR:appbridge-ratcast-panel-test>/obs-nvenc-test")
    endif()

    if(APPBRIDGE_RATCAST_GPU_SOURCE)
      add_test(NAME ratcast-output-gpu-nvenc COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_GPU=1 APPBRIDGE_RATCAST_NVENC=1 bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
        "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}" gpu)
      set_tests_properties(ratcast-output-gpu-nvenc PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
      option(APPBRIDGE_RATCAST_HD_TEST "Run 20-second 1080p60 NVIDIA loopback qualification" OFF)
      if(APPBRIDGE_RATCAST_HD_TEST)
        add_test(NAME ratcast-output-gpu-hd COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_GPU=1 APPBRIDGE_RATCAST_NVENC=1 APPBRIDGE_RATCAST_HD=1 bash
          "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
          "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}" gpu)
        set_tests_properties(ratcast-output-gpu-hd PROPERTIES RUN_SERIAL TRUE TIMEOUT 45)
      endif()

    endif()

    if(APPBRIDGE_RATCAST_NVDEC_TEST)
      add_test(NAME ratcast-output-nvidia-codecs COMMAND "${CMAKE_COMMAND}" -E env APPBRIDGE_RATCAST_NVENC=1 APPBRIDGE_RATCAST_NVDEC=1 bash
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/ratcast_output.sh"
        "$<TARGET_FILE:appbridge-ratcast-output-test>" "$<TARGET_FILE:appbridge-ratcast>" "${APPBRIDGE_XVFB_RUN}")
      set_tests_properties(ratcast-output-nvidia-codecs PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)
    endif()

  endif()

endif()
