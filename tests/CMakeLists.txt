add_executable(og_tests
  alloc_guard.cpp
  test_main.cpp
  test_engine.cpp
  test_grand.cpp
  test_grand_ui.cpp
  test_mode_order.cpp
  test_help.cpp
  test_v09935.cpp
  test_v09936.cpp
  test_v09937.cpp
  test_v09938.cpp
  test_envelope.cpp
  test_io.cpp
  test_queue_matrix.cpp
  test_v02.cpp
  test_v03.cpp
  test_v04.cpp
  test_v05.cpp
  test_v06.cpp
  test_v07.cpp
  test_v071.cpp
  test_v073.cpp
  test_v074.cpp
  test_v075.cpp
  test_v076.cpp
  test_v077.cpp
  test_v078.cpp
  test_v079.cpp
  test_v080.cpp
  test_v081.cpp
  test_v082.cpp
  test_v083.cpp
  test_v084.cpp
  test_v085.cpp
  test_v086.cpp
  test_v087.cpp
  test_v088.cpp
  test_v089.cpp
  test_v0891.cpp
  test_v090.cpp
  test_v091.cpp
  test_v0911.cpp
  test_v092.cpp
  test_v093.cpp
  test_v094.cpp
  test_v0941.cpp
  test_v0942.cpp
  test_v095.cpp
  test_v0951.cpp
  test_v096.cpp
  test_v0961.cpp
  test_v0962.cpp
  test_v0963.cpp
  test_v0963_modal.cpp
  test_v0964_vocoder.cpp
  test_v0966.cpp
  test_v097.cpp
  test_v0971.cpp
  test_v09714.cpp
  test_v098.cpp
  test_v09801.cpp
  test_v0981.cpp
  test_v09812.cpp
  test_v0984.cpp
  test_v0985.cpp
  test_v0986.cpp
  test_v09861.cpp
  test_v09863.cpp
  test_v0982.cpp
  test_v0983.cpp
  test_v09831.cpp
  test_v0987.cpp
  test_v0988.cpp
  test_v09881.cpp
  test_v09882.cpp
  test_v09883.cpp
  test_v09884.cpp
  test_v09885.cpp
  test_v098851.cpp
  test_v09886.cpp
  test_v098861.cpp
  test_v0989.cpp
  test_v09891.cpp
  test_v09892.cpp
  test_v09893.cpp
  test_v09894.cpp
  test_v098101.cpp
  test_v09811.cpp
  test_v098112.cpp
  test_v098113.cpp
  test_v098116.cpp
  test_v098118.cpp
  test_v098121.cpp
  test_v09813.cpp
  test_v0990.cpp
  test_v09901.cpp
  test_v09902.cpp
  test_v0991.cpp
  test_v09911.cpp
  test_v09912.cpp
  test_v09913.cpp
  test_v0992.cpp
  test_v0993.cpp
  test_v0994.cpp
  test_v0995.cpp
  test_v0996.cpp
  test_v0997.cpp
  test_v0997_web.cpp
  test_v0998.cpp
  test_v0998_web.cpp
  test_v09981.cpp
  test_v0999.cpp
  test_v09992.cpp
  test_v09910.cpp
  test_v09993_web_sec.cpp
  test_store.cpp
  test_v09913_split.cpp
  test_v09914_vocoder.cpp
  test_v09917_mic.cpp
  test_v09918_piano.cpp
  test_v09919_factory.cpp
  test_v09920_card.cpp
  test_v09923_ctrl.cpp
  test_v09924_layer_lyrics.cpp
  test_v09925_themes.cpp
  test_v09926_knobs.cpp
  test_v09927_keys_eggs.cpp
  test_v09928.cpp
  test_v09929.cpp
  test_v09929_disk.cpp
  test_v09929_saving.cpp
  test_clock_hold.cpp
  test_v09930.cpp
  test_lyrics_en.cpp
)
target_link_libraries(og_tests PRIVATE og_platform og_ui og_toolkit og_app og_engine og_options)
if(MINGW)
  # A test with several whole apps (0.65 MB each) as locals needs more than Windows' 2 MB: as on Linux.
  target_link_options(og_tests PRIVATE -Wl,--stack,8388608)
endif()
set(OG_TEST_TMP_DIR ${CMAKE_CURRENT_BINARY_DIR}/tmp)
file(MAKE_DIRECTORY ${OG_TEST_TMP_DIR})
target_compile_definitions(og_tests PRIVATE OG_TEST_TMP_BASE="${OG_TEST_TMP_DIR}" OG_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
# v0.99.19: a data folder with the 19 factory patches of v0.98
# (tests/fixtures/factory_v0.98/) and the material of assets/, for the tests
# that pick those patches by number; build/data holds the 64 of v1.0.
set(OG_TEST_DATA_DIR "${CMAKE_BINARY_DIR}/test_data")
add_custom_target(og_test_data
  COMMAND ${CMAKE_COMMAND} -E rm -rf "${OG_TEST_DATA_DIR}"
  COMMAND ${CMAKE_COMMAND} -E make_directory "${OG_TEST_DATA_DIR}"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/tests/fixtures/factory_v0.98" "${OG_TEST_DATA_DIR}/Patches"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/samples" "${OG_TEST_DATA_DIR}/Samples"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/tapes" "${OG_TEST_DATA_DIR}/Tapes"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/images" "${OG_TEST_DATA_DIR}/Images"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/assets/tables" "${OG_TEST_DATA_DIR}/Tables"
  COMMAND ${CMAKE_COMMAND} -E copy_directory "${PROJECT_SOURCE_DIR}/lang" "${OG_TEST_DATA_DIR}/Lang"
  COMMENT "Test data folder ${OG_TEST_DATA_DIR}"
  VERBATIM)
add_dependencies(og_tests og_test_data)
target_compile_definitions(og_tests PRIVATE OG_TEST_DATA_DIR="${OG_TEST_DATA_DIR}")

# One CTest entry per suite. v0.98.9.3: "suite." selects that suite exactly
# (a bare name would also run every suite starting with it), and
# suites_registered fails when this list and the registered suites differ.
set(OG_TEST_SUITES
  clock_hold
  envelope queue matrix engine patch_json score wav analysis params wavetable va fm slots lfo decisions
  resources sampler tape granular loader image additive imagesynth imagefilter scales arp glitch settings
  fx resample paths save develop spectro noengine card voice ui i18n library vector west modal vocoder img
  morph platform keychord ble_midi imu material samples16 review098861 looper looperfix loopclick
  engine_keys engine_touch platform_mic platform_sound settings_volume tapestop ui_header ui_keys
  vocoder_auto midi_bytes midi_in midi_input midi_out midi_router factory launcher perf looptiming pagewrap camera patch_manage material_index recovery loudness memlock reset web web_files audition web_panel web_viz web_panel2 web_panel3 web_waves web_env paint web_paint mempin web_keys curve web_curve subfolders missing subfolders_ui web_folders web_update aiff jack rings web_sec store split mic_level modal_piano sustain_source factory_v1 card_photo ctrl_shortcuts layer_lyrics ui_themes ui_knobs v09927 v09928 v09929 v09929_web v09929_disk v09929_saving v09930 v09930_web lyrics_en grand mode_order help wrap_text v09934 v09935 v09936 v09937 v09938)
foreach(suite ${OG_TEST_SUITES})
  add_test(NAME ${suite} COMMAND og_tests ${suite}.)
endforeach()
add_test(NAME suites_registered COMMAND og_tests --check-suites ${OG_TEST_SUITES})

# v0.98.10: install.sh / uninstall.sh / origenesis-governor in a fake system
# folder (needs bash; on Windows Git's, not WSL's System32\bash.exe).
find_program(OG_BASH bash)
if(OG_BASH AND NOT OG_BASH MATCHES "[Ss]ystem32")
  add_test(NAME install_scripts COMMAND ${OG_BASH} ${PROJECT_SOURCE_DIR}/tests/install_test.sh ${OG_TEST_TMP_DIR})
  set_tests_properties(install_scripts PROPERTIES FAIL_REGULAR_EXPRESSION "FAIL ")
endif()

# v0.74: og_render stops with an error (no WAV) when a resource does not load.
if(TARGET og_render)
  set(OG_RENDER_MISSING_ARGS
    --patch ${PROJECT_SOURCE_DIR}/tests/fixtures/factory_v0.98/08_Sampler_Soft_Keys.json
    --score ${PROJECT_SOURCE_DIR}/assets/scores/v0.7/08_Sampler_Soft_Keys.txt
    --out ${OG_TEST_TMP_DIR}/missing_resource.wav --quiet)
  add_test(NAME render_missing_resource COMMAND og_render ${OG_RENDER_MISSING_ARGS})
  set_tests_properties(render_missing_resource PROPERTIES WILL_FAIL TRUE)
  add_test(NAME render_missing_resource_message COMMAND og_render ${OG_RENDER_MISSING_ARGS})
  set_tests_properties(render_missing_resource_message PROPERTIES
    PASS_REGULAR_EXPRESSION "resource error: 08_Sampler_Soft_Keys.json: sample 1: .*no WAV written")
  if(WIN32)
    # A patch path with '\' separators: the samples next to the patch load.
    file(TO_NATIVE_PATH "${PROJECT_SOURCE_DIR}/assets/patches/v0.3/01_sampler_epiano_multi.json" OG_WIN_PATCH)
    file(TO_NATIVE_PATH "${PROJECT_SOURCE_DIR}/assets/scores/v0.3/01_epiano.txt" OG_WIN_SCORE)
    add_test(NAME render_backslash_paths COMMAND og_render --patch ${OG_WIN_PATCH}
      --score ${OG_WIN_SCORE} --out ${OG_TEST_TMP_DIR}/backslash.wav --quiet)
  endif()
endif()
