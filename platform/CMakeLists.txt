# Programs with a screen: the simulator (platform/sdl, PC) and the device
# (platform/zero, Linux). What they share is platform/common (v0.98.0).

# --- Shared: command line, start-up, the frame, an engine without sound, the
# changed part of the screen as RGB565, the device's key table. Pure C++ (no
# SDL, no Linux headers), so the tests build it everywhere.
add_library(og_platform STATIC
  common/session.cpp
  common/http_server.cpp
  common/web_server.cpp
  common/web_files.cpp
  common/web_panel.cpp
  common/web_waves.cpp
  common/web_env.cpp
  common/web_curve.cpp
  common/web_keys.cpp
  common/web_paint.cpp
  common/heap.cpp
  common/midi_input.cpp
  common/null_audio.cpp
  common/screen_diff.cpp
  common/key_script.cpp
  zero/keymap.cpp
)
target_include_directories(og_platform PUBLIC common zero)
target_link_libraries(og_platform PUBLIC og_ui)
add_dependencies(og_platform og_web)
if(WIN32)
  target_link_libraries(og_platform PUBLIC ws2_32)
elseif(UNIX AND NOT APPLE)
  target_link_libraries(og_platform PUBLIC pthread)
endif()

# --- miniaudio output (simulator; the device's first sound in v0.98.1).
add_library(og_audio_ma STATIC common/audio_ma.cpp common/miniaudio_impl.c)
target_link_libraries(og_audio_ma PUBLIC og_platform)
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  set_source_files_properties(common/miniaudio_impl.c PROPERTIES COMPILE_OPTIONS "-w")
endif()
if(UNIX AND NOT APPLE)
  target_link_libraries(og_audio_ma PUBLIC ${CMAKE_DL_LIBS} pthread m)
endif()

# --- Simulator: SDL3 from third_party/SDL3 (docs/building_on_windows.md) or the system.
option(OG_BUILD_SIM "Build the SDL simulator og_sim (needs SDL3)" ON)
if(OG_BUILD_SIM)
  find_package(SDL3 CONFIG QUIET PATHS ${PROJECT_SOURCE_DIR}/third_party/SDL3/lib/cmake/SDL3 NO_DEFAULT_PATH)
  if(NOT SDL3_FOUND)
    find_package(SDL3 CONFIG QUIET)
  endif()
  if(SDL3_FOUND)
    add_executable(og_sim sdl/main.cpp sdl/keymap.cpp sdl/midi_in.cpp)
    target_include_directories(og_sim PRIVATE sdl)
    target_link_libraries(og_sim PRIVATE og_audio_ma SDL3::SDL3)
    if(WIN32)
      target_link_libraries(og_sim PRIVATE winmm)  # v0.97.1: MIDI input
      add_custom_command(TARGET og_sim POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SDL3::SDL3> $<TARGET_FILE_DIR:og_sim>)
    endif()
    message(STATUS "og_sim: SDL3 ${SDL3_VERSION}")
  else()
    message(STATUS "og_sim: SDL3 not found, the simulator is not built (docs/simulator.md)")
  endif()
endif()

# --- Device (Cardputer Zero, v0.98.0): DRM / fbdev panel, evdev keyboard,
# ALSA sound (v0.98.1). Linux only; cross-built from the PC (docs/device.md,
# scripts/zero/deploy.sh).
#
# ALSA: OG_ALSA_ROOT is a folder with the device's own usr/include/alsa and
# usr/lib/aarch64-linux-gnu/libasound.so.2 (scripts/zero/deploy.sh copies them
# from the device once); without it the system's ALSA (libasound2-dev).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  option(OG_BUILD_ZERO "Build og_zero (Cardputer Zero)" ON)
  set(OG_ALSA_ROOT "" CACHE PATH "Folder with the target's usr/include/alsa and libasound.so.2")
  if(OG_BUILD_ZERO)
    if(OG_ALSA_ROOT)
      file(GLOB _og_asound "${OG_ALSA_ROOT}/usr/lib/*/libasound.so.2")
      if(_og_asound AND EXISTS "${OG_ALSA_ROOT}/usr/include/alsa/asoundlib.h")
        list(GET _og_asound 0 _og_asound)
        add_library(og_alsa SHARED IMPORTED)
        set_target_properties(og_alsa PROPERTIES IMPORTED_LOCATION "${_og_asound}"
                                                 INTERFACE_INCLUDE_DIRECTORIES "${OG_ALSA_ROOT}/usr/include")
      endif()
    else()
      find_package(ALSA QUIET)
      if(ALSA_FOUND)
        add_library(og_alsa INTERFACE)
        target_link_libraries(og_alsa INTERFACE ALSA::ALSA)
      endif()
    endif()
    if(TARGET og_alsa)
      add_executable(og_zero
        zero/main.cpp
        zero/audio_alsa.cpp
        zero/display_drm.cpp
        zero/display_fb.cpp
        zero/keys_evdev.cpp
        zero/memlock.cpp
        zero/block_log.cpp
        zero/clock_hold.cpp
        zero/fault_trace.cpp
        zero/mem_pin.cpp
        zero/code_pin.cpp
        zero/touch_map.cpp
        zero/key_thread.cpp
        zero/imu_thread.cpp
        zero/camera_process.cpp
        zero/midi_alsa.cpp
        zero/midi_thread.cpp
        zero/midi_uart.cpp
        zero/sound.cpp
        zero/system.cpp
        zero/tour.cpp
      )
      target_link_libraries(og_zero PRIVATE og_audio_ma og_alsa pthread dl)
      # v0.99.10 (zero/og_rt.ld, zero/code_pin.h): the audio thread's code in
      # one place (.text.og_rt), pinned at start.
      target_link_options(og_zero PRIVATE "-Wl,-T,${CMAKE_CURRENT_SOURCE_DIR}/zero/og_rt.ld")
      set_property(TARGET og_zero APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/zero/og_rt.ld")
      # v0.98.6.3: BLE-MIDI talks to BlueZ through libdbus (the cross build:
      # OG_ALSA_ROOT also holds the device's libdbus, copied by deploy.sh).
      if(OG_ALSA_ROOT)
        file(GLOB _og_dbus "${OG_ALSA_ROOT}/usr/lib/*/libdbus-1.so.3")
        file(GLOB _og_dbus_arch "${OG_ALSA_ROOT}/usr/lib/*/dbus-1.0/include")
        if(_og_dbus AND _og_dbus_arch AND EXISTS "${OG_ALSA_ROOT}/usr/include/dbus-1.0/dbus/dbus.h")
          list(GET _og_dbus 0 _og_dbus)
          list(GET _og_dbus_arch 0 _og_dbus_arch)
          add_library(og_dbus SHARED IMPORTED)
          set_target_properties(og_dbus PROPERTIES IMPORTED_LOCATION "${_og_dbus}"
                                                   INTERFACE_INCLUDE_DIRECTORIES "${OG_ALSA_ROOT}/usr/include/dbus-1.0;${_og_dbus_arch}")
          # libdbus needs libsystemd (and its own libraries), which are on the
          # device but not copied: what they define is left to the device.
          target_link_options(og_zero PRIVATE "-Wl,--allow-shlib-undefined")
        endif()
      else()
        find_package(PkgConfig QUIET)
        if(PKG_CONFIG_FOUND)
          pkg_check_modules(DBUS1 QUIET IMPORTED_TARGET dbus-1)
          if(DBUS1_FOUND)
            add_library(og_dbus INTERFACE)
            target_link_libraries(og_dbus INTERFACE PkgConfig::DBUS1)
          endif()
        endif()
      endif()
      if(TARGET og_dbus)
        target_sources(og_zero PRIVATE zero/midi_ble.cpp)
        target_link_libraries(og_zero PRIVATE og_dbus)
        target_compile_definitions(og_zero PRIVATE OG_HAVE_BLE=1)
      else()
        message(STATUS "og_zero: no libdbus, built without BLE-MIDI")
      endif()
    else()
      message(STATUS "og_zero: no ALSA (set OG_ALSA_ROOT or install libasound2-dev), og_zero is not built")
    endif()
    # v0.98.10.1: og_camera, the camera program og_zero starts while the
    # finder is open (zero/og_camera.cpp). libcamera's headers (libcamera-dev,
    # unpacked into OG_ALSA_ROOT by deploy.sh) and the device's libcamera.so.
    # C++20 (libcamera 0.8), the C++ runtime shared with libcamera's (not
    # og_options: no static runtime), the libraries libcamera needs left to
    # the device.
    set(_og_cam_inc "${OG_ALSA_ROOT}/usr/include/libcamera")
    file(GLOB _og_cam_lib "${OG_ALSA_ROOT}/usr/lib/*/libcamera.so.0.8")
    file(GLOB _og_cam_base "${OG_ALSA_ROOT}/usr/lib/*/libcamera-base.so.0.8")
    if(OG_ALSA_ROOT AND _og_cam_lib AND _og_cam_base AND EXISTS "${_og_cam_inc}/libcamera/libcamera.h")
      # v0.99.29: og::commitFile() (the order in which a file is saved), without og_app.
      add_executable(og_camera zero/og_camera.cpp zero/og_camera_jpeg.cpp
                     ${PROJECT_SOURCE_DIR}/app/disk_writer.cpp ${PROJECT_SOURCE_DIR}/app/file_util.cpp)
      set_target_properties(og_camera PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
      set_source_files_properties(zero/og_camera.cpp PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")
      target_include_directories(og_camera PRIVATE ${_og_cam_inc} common ${PROJECT_SOURCE_DIR}/app ${PROJECT_SOURCE_DIR}/third_party)
      target_link_libraries(og_camera PRIVATE ${_og_cam_lib} ${_og_cam_base} pthread)
      target_link_options(og_camera PRIVATE "-Wl,--allow-shlib-undefined")
    else()
      message(STATUS "og_camera: no libcamera headers in OG_ALSA_ROOT (scripts/zero/deploy.sh), not built")
    endif()
  endif()
endif()
