cmake_minimum_required(VERSION 3.16)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" OG_VERSION LIMIT_COUNT 1)
# CMake takes at most four numbers (v0.98.6.2.1 has five): the project gets
# the first four, the program the whole string (OG_VERSION_STRING below).
string(REGEX MATCH "^[0-9]+(\\.[0-9]+)?(\\.[0-9]+)?(\\.[0-9]+)?" OG_PROJECT_VERSION "${OG_VERSION}")
project(og VERSION ${OG_PROJECT_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(OG_BUILD_TOOLS "Build og_render and og_bench" ON)
option(OG_BUILD_TESTS "Build the unit tests" ON)
option(OG_WERROR "Treat warnings as errors" OFF)
set(OG_MAX_VOICES 16 CACHE STRING "Compile-time maximum voice count (1..16)")

# Common warning / definition settings for every target of the project.
add_library(og_options INTERFACE)
target_compile_definitions(og_options INTERFACE
  OG_VERSION_STRING="${OG_VERSION}"
  OG_MAX_VOICES=${OG_MAX_VOICES})
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(og_options INTERFACE -Wall -Wextra)
  if(OG_WERROR)
    target_compile_options(og_options INTERFACE -Werror)
  endif()
endif()
# MinGW (Windows): link the C++ runtime statically, so the programs do not
# pick up another toolchain's libstdc++-6.dll from PATH (Git Bash ships an
# incompatible one) and run on PCs without the compiler installed.
if(MINGW)
  target_link_options(og_options INTERFACE -static)
endif()
# v0.98.10.1: the device programs link the C++ runtime statically (the
# device's may be older than the cross compiler's), all but og_camera, which
# shares libcamera's (scripts/zero/build.sh turns this on).
option(OG_STATIC_CXX_RUNTIME "Link libstdc++ / libgcc statically (the cross build)" OFF)
if(OG_STATIC_CXX_RUNTIME)
  target_link_options(og_options INTERFACE -static-libstdc++ -static-libgcc)
endif()

# v0.99.37: the programs to be given to others name no folder of the PC that
# built them (scripts/zero/build.sh; its strings check). They find their files
# from where they stand and from --data (app/paths.cpp, ui/shot.cpp).
option(OG_NO_BUILD_PATHS "No folder of the build PC in the programs (the cross build)" OFF)
if(OG_NO_BUILD_PATHS)
  add_compile_options("-ffile-prefix-map=${PROJECT_SOURCE_DIR}=." "-ffile-prefix-map=${CMAKE_BINARY_DIR}=.")
  set(CMAKE_SKIP_RPATH ON)
endif()

# v0.91.1: the device's data folder (ORIGENESIS/ in the home directory of the
# device, SPEC 16) for the simulator and the tools: build/data/ with Patches/
# (the factory patches), Samples/, Tapes/, Images/ and Tables/ (the material
# in assets/). Copied at every build when changed; files added there (saved
# patches) stay.
set(OG_DATA_DIR "${CMAKE_BINARY_DIR}/data")
add_custom_target(og_data ALL
  COMMAND ${CMAKE_COMMAND} -E make_directory "${OG_DATA_DIR}"
  # v0.93: factory patch 10 was renamed (Landscape -> Ruins); the old copy goes.
  COMMAND ${CMAKE_COMMAND} -E rm -f "${OG_DATA_DIR}/Patches/10_ImageSynth_Landscape.json"
  # v0.96.5: factory patch 09 became the flute (Tape Strings -> Tape Flute).
  COMMAND ${CMAKE_COMMAND} -E rm -f "${OG_DATA_DIR}/Patches/09_Tape_Strings.json"
  # v0.99.19: the 64 patches of v1.0 replace the 19 of v0.98 (kept for the tests
  # in tests/fixtures/factory_v0.98/); the old copies go.
  COMMAND ${CMAKE_COMMAND} -E rm -f
          "${OG_DATA_DIR}/Patches/01_VA_Warm_Pad.json" "${OG_DATA_DIR}/Patches/02_VA_Acid_Bass.json"
          "${OG_DATA_DIR}/Patches/04_FM_Glass_Bells.json"
          "${OG_DATA_DIR}/Patches/05_Wavetable_Motion_Pad.json" "${OG_DATA_DIR}/Patches/06_Additive_Morph_Organ.json"
          "${OG_DATA_DIR}/Patches/07_Granular_Voice_Cloud.json" "${OG_DATA_DIR}/Patches/08_Sampler_Soft_Keys.json"
          "${OG_DATA_DIR}/Patches/09_Tape_Flute.json" "${OG_DATA_DIR}/Patches/10_ImageSynth_Ruins.json"
          "${OG_DATA_DIR}/Patches/11_ImageFilter_Rhythm_Pad.json" "${OG_DATA_DIR}/Patches/12_Vector_Tilt_Pad.json"
          "${OG_DATA_DIR}/Patches/13_Vector_Path_Bells.json" "${OG_DATA_DIR}/Patches/14_West_Tilt_Metal.json"
          "${OG_DATA_DIR}/Patches/16_Modal_Tilt_Bell.json"
          "${OG_DATA_DIR}/Patches/17_Modal_Glass_Bow.json" "${OG_DATA_DIR}/Patches/18_Vocoder_Robot_Choir.json"
          "${OG_DATA_DIR}/Patches/19_Vocoder_Mic_Talk.json"
  # The grand piano became 01: the names of v0.99.19 .. v0.99.31 under their old numbers
  # (and 57, now assets/patches/extra/). 03_FM_Electric_Piano and 15_West_Wood_Pong of
  # v0.98 are names again, so they are not in the list above.
  COMMAND ${CMAKE_COMMAND} -E rm -f
          "${OG_DATA_DIR}/Patches/01_Upright_Felt_Piano.json" "${OG_DATA_DIR}/Patches/02_FM_Electric_Piano.json"
          "${OG_DATA_DIR}/Patches/03_Velvet_Tine_EP.json" "${OG_DATA_DIR}/Patches/04_Reed_Electric_Piano.json"
          "${OG_DATA_DIR}/Patches/05_Clavi_Funk.json" "${OG_DATA_DIR}/Patches/06_Overdrive_Rock_Organ.json"
          "${OG_DATA_DIR}/Patches/07_Jazz_Drawbar_Organ.json" "${OG_DATA_DIR}/Patches/08_Cathedral_Pipe_Organ.json"
          "${OG_DATA_DIR}/Patches/09_Vintage_Combo_Organ.json" "${OG_DATA_DIR}/Patches/10_Steel_Acoustic_Gtr.json"
          "${OG_DATA_DIR}/Patches/11_Nylon_Classical_Gtr.json" "${OG_DATA_DIR}/Patches/12_Crunch_Rock_Guitar.json"
          "${OG_DATA_DIR}/Patches/13_Harp_Koto_Pluck.json" "${OG_DATA_DIR}/Patches/14_West_Wood_Pong.json"
          "${OG_DATA_DIR}/Patches/15_Finger_Electric_Bass.json" "${OG_DATA_DIR}/Patches/16_Slap_Funk_Bass.json"
          "${OG_DATA_DIR}/Patches/17_Upright_Wood_Bass.json" "${OG_DATA_DIR}/Patches/18_VA_Acid_Bass.json"
          "${OG_DATA_DIR}/Patches/19_Deep_Reese_Sub.json" "${OG_DATA_DIR}/Patches/20_West_Coast_LPG_Bass.json"
          "${OG_DATA_DIR}/Patches/21_Rubber_Vowel_Bass.json" "${OG_DATA_DIR}/Patches/22_Symphonic_Strings.json"
          "${OG_DATA_DIR}/Patches/23_Solo_Bowed_Cello.json" "${OG_DATA_DIR}/Patches/24_Pizzicato_Strings.json"
          "${OG_DATA_DIR}/Patches/25_Vintage_Ensemble_Strings.json" "${OG_DATA_DIR}/Patches/26_Analog_Poly_Brass.json"
          "${OG_DATA_DIR}/Patches/27_Solo_Brass_Horn.json" "${OG_DATA_DIR}/Patches/28_Woodwind_Clarinet.json"
          "${OG_DATA_DIR}/Patches/29_Breath_Synth_Flute.json" "${OG_DATA_DIR}/Patches/30_Vintage_Tape_Flute.json"
          "${OG_DATA_DIR}/Patches/31_Synth_Angel_Choir.json" "${OG_DATA_DIR}/Patches/32_Singing_Origenesis.json"
          "${OG_DATA_DIR}/Patches/33_Robot_Talk_Vocoder.json" "${OG_DATA_DIR}/Patches/34_Live_Mic_Robot.json"
          "${OG_DATA_DIR}/Patches/35_Formant_Talk_Lead.json" "${OG_DATA_DIR}/Patches/36_Classic_Saw_Lead.json"
          "${OG_DATA_DIR}/Patches/37_Retro_Chip_Lead.json" "${OG_DATA_DIR}/Patches/38_Screaming_Sync_Lead.json"
          "${OG_DATA_DIR}/Patches/39_West_Tilt_Metal.json" "${OG_DATA_DIR}/Patches/40_Ghost_Choir_Lead.json"
          "${OG_DATA_DIR}/Patches/41_VA_Warm_Pad.json" "${OG_DATA_DIR}/Patches/42_Wavetable_Motion.json"
          "${OG_DATA_DIR}/Patches/43_Vector_Tilt_Pad.json" "${OG_DATA_DIR}/Patches/44_Modal_Glass_Bow.json"
          "${OG_DATA_DIR}/Patches/45_Shimmer_Comb_Pad.json" "${OG_DATA_DIR}/Patches/46_Nebula_Bloom.json"
          "${OG_DATA_DIR}/Patches/47_Crystal_Shards_Env.json" "${OG_DATA_DIR}/Patches/48_Living_Formant_Cave.json"
          "${OG_DATA_DIR}/Patches/49_Curve_Rhythm_Pulse.json" "${OG_DATA_DIR}/Patches/50_Image_Filter_Rhythm.json"
          "${OG_DATA_DIR}/Patches/51_Split_Bass_EP.json" "${OG_DATA_DIR}/Patches/52_Xfade_Pad_to_Bells.json"
          "${OG_DATA_DIR}/Patches/53_Xfade_Strings_Brass.json" "${OG_DATA_DIR}/Patches/54_3Way_Studio_Split.json"
          "${OG_DATA_DIR}/Patches/55_FM_Glass_Bells.json" "${OG_DATA_DIR}/Patches/56_Vector_Path_Bells.json"
          "${OG_DATA_DIR}/Patches/57_Modal_Tilt_Bell.json" "${OG_DATA_DIR}/Patches/65_Concert_Grand_Piano.json"
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/patches/factory" "${OG_DATA_DIR}/Patches"
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/assets/samples" "${OG_DATA_DIR}/Samples"
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/assets/tapes" "${OG_DATA_DIR}/Tapes"
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/assets/images" "${OG_DATA_DIR}/Images"
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/assets/tables" "${OG_DATA_DIR}/Tables"
  # v0.95: the language files (UI_SPEC 2.4); a file added there adds a language.
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${PROJECT_SOURCE_DIR}/lang" "${OG_DATA_DIR}/Lang"
  COMMENT "Data folder ${OG_DATA_DIR}"
  VERBATIM)

# v0.98.13: clean read-only factory seed folder (mirrors ~/ORIGENESIS/bin/factory/
# on the device and /usr/share/APPLaunch/share/origenesis/factory/ for Store).
set(OG_FACTORY_DIR "${CMAKE_BINARY_DIR}/factory")
add_custom_target(og_factory ALL
  COMMAND ${CMAKE_COMMAND} -E rm -rf "${OG_FACTORY_DIR}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${OG_FACTORY_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/patches/factory" "${OG_FACTORY_DIR}/Patches"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/samples" "${OG_FACTORY_DIR}/Samples"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/tapes" "${OG_FACTORY_DIR}/Tapes"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/images" "${OG_FACTORY_DIR}/Images"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/tables" "${OG_FACTORY_DIR}/Tables"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/lang" "${OG_FACTORY_DIR}/Lang"
  COMMENT "Factory seed folder ${OG_FACTORY_DIR}"
  VERBATIM)

# v0.99.0: Web editor static assets (served from disk to keep og_zero inside
# the stock 8 MiB RLIMIT_MEMLOCK budget on Cardputer Zero).
set(OG_WEB_DIR "${CMAKE_BINARY_DIR}/web")
add_custom_target(og_web ALL
  COMMAND ${CMAKE_COMMAND} -E rm -rf "${OG_WEB_DIR}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${OG_WEB_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/web" "${OG_WEB_DIR}"
  COMMENT "Web editor assets ${OG_WEB_DIR}"
  VERBATIM)

add_subdirectory(third_party)
add_subdirectory(engine)
add_subdirectory(app)
add_subdirectory(ui)

# v0.98.0: the shared platform code is always built (the tests use it); the
# simulator (OG_BUILD_SIM) and the device program (OG_BUILD_ZERO, Linux) are
# options inside.
add_subdirectory(platform)

if(OG_BUILD_TOOLS)
  add_subdirectory(tools)
endif()

if(OG_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
