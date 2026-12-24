# Pure C++ DSP engine. No platform dependencies allowed here.
add_library(og_engine STATIC
  core/channel_mod.cpp
  core/develop.cpp
  core/display_tap.cpp
  core/dsp_util.cpp
  core/audio_ring.cpp
  core/engine.cpp
  core/fft.cpp
  core/lyrics.cpp
  core/amp_params.cpp
  core/mod_edit.cpp
  core/params.cpp
  core/patch.cpp
  core/prepared_patch.cpp
  core/random_patch.cpp
  core/resources.cpp
  core/scales.cpp
  core/spectrogram.cpp
  core/voice.cpp
  core/wavetable.cpp
  fx/fx_params.cpp
  fx/limiter.cpp
  fx/master_fx.cpp
  fx/tape_color.cpp
  mod/envelope.cpp
  mod/lfo.cpp
  mod/mod_matrix.cpp
  mod/mod_types.cpp
  modes/additive.cpp
  modes/fm.cpp
  modes/grand.cpp
  modes/granular.cpp
  modes/imagesynth.cpp
  modes/mode_render.cpp
  modes/registry.cpp
  modes/sampler.cpp
  modes/tape.cpp
  modes/va.cpp
  modes/voice.cpp
  modes/vector.cpp
  modes/west.cpp
  modes/modal.cpp
  modes/vocoder.cpp
  modes/voice_phonemes.cpp
  modes/wavetable.cpp
  perform/arp.cpp
  perform/chaos.cpp
  perform/glitch.cpp
  perform/key_chord.cpp
  perform/perform_text.cpp
  perform/perform_types.cpp
  perform/step_presets.cpp
  perform/looper.cpp
  perform/tape_stop.cpp
  proc/comb.cpp
  proc/filter.cpp
  proc/formant.cpp
  proc/image_filter.cpp
  proc/registry.cpp
  proc/ring_shaper.cpp
)
target_include_directories(og_engine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(og_engine PUBLIC og_options)
find_package(Threads REQUIRED)
target_link_libraries(og_engine PUBLIC Threads::Threads)
