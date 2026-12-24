# UI (UI_SPEC 16.1): screens, widgets, drawing, text and key input.
# Platform independent; the simulator (platform/sdl) and the device
# (platform/zero, later) show the canvas and feed the keys.
add_library(og_ui STATIC
  app.cpp
  app_help.cpp
  help.cpp
  help_export.cpp
  help_table.cpp
  channel.cpp
  channel_modes.cpp
  channel_draw.cpp
  channel_slots.cpp
  channel_patch.cpp
  channel_vector.cpp
  channel_curve.cpp
  channel_west.cpp
  channel_zones.cpp
  channel_tapes.cpp
  lyrics_entry.cpp
  picker.cpp
  material_lists.cpp
  channel_modal.cpp
  channel_grand.cpp
  channel_vocoder.cpp
  env_graph.cpp
  mod.cpp
  perf.cpp
  panel_meta.cpp
  viz_data.cpp
  patch.cpp
  fx.cpp
  img.cpp
  camera.cpp
  set.cpp
  smp.cpp
  smp_edit.cpp
  smp_table.cpp
  play.cpp
  preview.cpp
  key_router.cpp
  midi_router.cpp
  synth.cpp
  tilt.cpp
  widgets.cpp
  splash.cpp
  knob.cpp
  easter_eggs.cpp
  gfx/canvas.cpp
  gfx/font.cpp
  i18n.cpp
  card_text.cpp
  gfx/theme.cpp
  gfx/stb_truetype_impl.cpp
  icons.cpp
  input/input.cpp
  input/keys.cpp
  input/text_input.cpp
  shot.cpp
)
target_include_directories(og_ui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(og_ui SYSTEM PUBLIC ${PROJECT_SOURCE_DIR}/third_party)
target_link_libraries(og_ui PUBLIC og_app og_engine og_options)
# Where the fonts are found when no folder is given (UI_SPEC 2.2).
if(NOT OG_NO_BUILD_PATHS)
  target_compile_definitions(og_ui PUBLIC OG_DEFAULT_FONT_DIR="${PROJECT_SOURCE_DIR}/assets/fonts"
    OG_SOURCE_ROOT="${PROJECT_SOURCE_DIR}" OG_DATA_DIR="${OG_DATA_DIR}")
endif()
add_dependencies(og_ui og_data)  # the programs find build/data ready
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  set_source_files_properties(gfx/stb_truetype_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")
endif()
