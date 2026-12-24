# Shared tool code: score parser, WAV I/O, audio analysis, offline render.
add_library(og_toolkit STATIC
  common/analysis.cpp
  common/card_check.cpp
  common/midi_file.cpp
  common/offline_render.cpp
  common/score.cpp
)
target_include_directories(og_toolkit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/common)
target_link_libraries(og_toolkit PUBLIC og_engine og_app og_options)

add_executable(og_render og_render/main.cpp)
target_link_libraries(og_render PRIVATE og_toolkit)

add_executable(og_bench og_bench/main.cpp)
target_link_libraries(og_bench PRIVATE og_engine og_app og_options)  # v0.97.1.4: og_app for the morph memory (patch files)

add_executable(og_params og_params/main.cpp)
target_link_libraries(og_params PRIVATE og_engine og_options)

add_executable(og_sample og_sample/main.cpp)
target_link_libraries(og_sample PRIVATE og_app og_engine og_options)

add_executable(og_develop og_develop/main.cpp)
target_link_libraries(og_develop PRIVATE og_app og_engine og_options)

add_executable(og_spectro og_spectro/main.cpp)
target_link_libraries(og_spectro PRIVATE og_toolkit)

add_executable(og_card og_card/main.cpp)
target_link_libraries(og_card PRIVATE og_toolkit og_ui)
if(WIN32)
  target_link_libraries(og_card PRIVATE shell32)
endif()

# v0.87 UI tools (UI_SPEC 16): screenshots without a window, UI draw timing.
add_executable(og_uishot og_uishot/main.cpp)
target_link_libraries(og_uishot PRIVATE og_ui)

# v0.99.34: the help screen's key table as lists for the manual (docs/keys/).
add_executable(og_help og_help/main.cpp)
target_link_libraries(og_help PRIVATE og_ui)

add_executable(og_uibench og_uibench/main.cpp)
target_link_libraries(og_uibench PRIVATE og_ui)

# v0.91.1: photos -> pictures (upright, shrunk, without EXIF).
add_executable(og_photo og_photo/main.cpp)
target_link_libraries(og_photo PRIVATE og_app og_engine og_options)

# v0.93: a design mockup and a screenshot side by side.
add_executable(og_compare og_compare/main.cpp)
target_link_libraries(og_compare PRIVATE og_app og_engine og_options)

# v0.95: spectrogram thumbnails of the patches (the factory set when the data
# folder is built; the device makes the others while nothing sounds).
add_executable(og_thumb og_thumb/main.cpp)
target_link_libraries(og_thumb PRIVATE og_app og_engine og_options)
add_custom_target(og_thumbs ALL
  COMMAND og_thumb --data "${OG_DATA_DIR}"
  DEPENDS og_thumb og_data
  COMMENT "Patch thumbnails ${OG_DATA_DIR}/Cache/Thumbs"
  VERBATIM)

# v0.98.3: the launcher icon (assets/launcher/origenesis_100.png).
add_executable(og_icon og_icon/main.cpp)
target_link_libraries(og_icon PRIVATE og_toolkit og_ui)

# Prototype (branch lyrics-en): English lyrics -> romaji, and the check of it
# against the word lists.
add_executable(og_lyrics_en og_lyrics_en/main.cpp)
target_link_libraries(og_lyrics_en PRIVATE og_app og_engine og_options)
