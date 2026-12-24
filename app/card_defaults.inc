// Defaults snapshots of the patch card formats (SPEC 11.3). Included by
// patch_card.cpp. A card's compact JSON is read against the snapshot of its
// own format, so changing an existing default never changes an old card.
// Add a snapshot (og_card --dump-defaults) with every new card format and
// never edit an existing one.
struct CardDefaults {
  int format;
  const char* json;
};

// Card format 1 (v0.78).
const char kCardDefaults1[] = R"OGDEF(
{
 "card_format": 1,
 "modes": {
  "0": {
   "config": 0,
   "drift": 0.0,
   "main_pw": 0.5,
   "main_user": 0,
   "main_wave": 0,
   "mod_detune": 0.0,
   "mod_freq": 440.0,
   "mod_level": 0.5,
   "mod_pw": 0.5,
   "mod_ratio": 1.0,
   "mod_ratio_mode": 0,
   "mod_user": 0,
   "mod_wave": 0,
   "sync": 0,
   "unison": 1,
   "unison_detune": 15.0,
   "unison_spread": 0.5
  },
  "1": {
   "algorithm": 0,
   "feedback": 0.0,
   "morph": 0.0,
   "op1_detune": 0.0,
   "op1_env": 0,
   "op1_fixed": 0,
   "op1_freq": 440.0,
   "op1_keyscale": 0.0,
   "op1_level": 1.0,
   "op1_morph": 0.0,
   "op1_ratio": 1.0,
   "op1_vel": 0.0,
   "op1_wave": 0,
   "op2_detune": 0.0,
   "op2_env": 0,
   "op2_fixed": 0,
   "op2_freq": 440.0,
   "op2_keyscale": 0.0,
   "op2_level": 0.0,
   "op2_morph": 0.0,
   "op2_ratio": 1.0,
   "op2_vel": 0.0,
   "op2_wave": 0,
   "op3_detune": 0.0,
   "op3_env": 0,
   "op3_fixed": 0,
   "op3_freq": 440.0,
   "op3_keyscale": 0.0,
   "op3_level": 0.0,
   "op3_morph": 0.0,
   "op3_ratio": 1.0,
   "op3_vel": 0.0,
   "op3_wave": 0,
   "op4_detune": 0.0,
   "op4_env": 0,
   "op4_fixed": 0,
   "op4_freq": 440.0,
   "op4_keyscale": 0.0,
   "op4_level": 0.0,
   "op4_morph": 0.0,
   "op4_ratio": 1.0,
   "op4_vel": 0.0,
   "op4_wave": 0,
   "op5_detune": 0.0,
   "op5_env": 0,
   "op5_fixed": 0,
   "op5_freq": 440.0,
   "op5_keyscale": 0.0,
   "op5_level": 0.0,
   "op5_morph": 0.0,
   "op5_ratio": 1.0,
   "op5_vel": 0.0,
   "op5_wave": 0,
   "op6_detune": 0.0,
   "op6_env": 0,
   "op6_fixed": 0,
   "op6_freq": 440.0,
   "op6_keyscale": 0.0,
   "op6_level": 0.0,
   "op6_morph": 0.0,
   "op6_ratio": 1.0,
   "op6_vel": 0.0,
   "op6_wave": 0,
   "pitch_env": 0,
   "pitch_env_depth": 0.0
  },
  "10": {
   "am": 0.0,
   "decay_ms": 400.0,
   "fine": 0.0,
   "fm": 0.0,
   "fold": 0.3499999940395355,
   "lpg_mode": 2,
   "mod_freq": 2.0,
   "mod_ratio": 2.0,
   "mod_track": 0,
   "mod_wave": 0,
   "open": 0.5,
   "shape": 0.0,
   "stages": 4,
   "strike": 0.5,
   "symmetry": 0.0,
   "tune": 0
  },
  "11": {
   "bow_pressure": 0.4000000059604645,
   "bright": 0.6000000238418579,
   "damp": 0.30000001192092896,
   "decay_ms": 3000.0,
   "exc_level": 0.800000011920929,
   "exciter": 0,
   "hardness": 0.6000000238418579,
   "material": 3,
   "modes": 1,
   "position": 0.30000001192092896,
   "space": 0.30000001192092896,
   "structure": 0.5
  },
  "12": {
   "attack_ms": 5.0,
   "bands": 2,
   "detune": 12.0,
   "formant": 0.0,
   "gate": 0.30000001192092896,
   "input_gain": 0.0,
   "noise_mix": 0.0,
   "q": 0.5,
   "range_hi": 8000.0,
   "range_lo": 120.0,
   "release_ms": 80.0,
   "sample": 1,
   "shape": 0.5,
   "source": 0,
   "tilt": 0.0,
   "unison": 1,
   "unvoiced": 0.4000000059604645,
   "user_wave": 0,
   "wave": 0
  },
  "2": {
   "position": 0.0,
   "table": 1
  },
  "3": {
   "morph": 0.0,
   "odd_even": 0.0,
   "odd_even_a": 0.0,
   "odd_even_b": 0.0,
   "partials": 32,
   "random_phase": 1,
   "shape_a": 0,
   "shape_b": 1,
   "stretch": 0.0,
   "stretch_a": 0.0,
   "stretch_b": 0.0,
   "tilt": 0.0,
   "tilt_a": 0.0,
   "tilt_b": -0.5
  },
  "4": {
   "density": 30.0,
   "freeze": 0,
   "jitter": 0.10000000149011612,
   "key_track": 1,
   "pitch": 0.0,
   "pitch_jitter": 0.0,
   "position": 0.30000001192092896,
   "reverse_prob": 0.0,
   "sample": 1,
   "size_ms": 80.0,
   "source": 0,
   "spread": 0.5,
   "window": 0
  },
  "5": {
   "end": 1.0,
   "group": 0,
   "loop_end": 0.75,
   "loop_start": 0.25,
   "loop_xfade_ms": 10.0,
   "play_mode": 0,
   "position": 0.0,
   "reverse": 0,
   "speed": 1.0,
   "start": 0.0
  },
  "6": {
   "age": 0.20000000298023224,
   "attack_ms": 15.0,
   "dropout": 0.0,
   "flutter": 0.30000001192092896,
   "group": 0,
   "hiss": 0.10000000149011612,
   "key_var": 0.30000001192092896,
   "motor": 0.5,
   "onset_ms": 6.0,
   "position": 0.0,
   "release_mode": 0,
   "rewind": 0.0,
   "saturation": 0.30000001192092896,
   "speed": 1.0,
   "start": 0.0,
   "tape_length": 8.0,
   "tone": 0.6000000238418579,
   "wow": 0.30000001192092896
  },
  "7": {
   "base_key": 60,
   "beats": 8.0,
   "db_range": 90.0,
   "duration": 4.0,
   "end": 1.0,
   "gamma": 2.0,
   "high_hz": 7040.0,
   "image": 1,
   "level_curve": 0,
   "loop": 1,
   "low_hz": 55.0,
   "low_note": 36,
   "mapping": 0,
   "position": 0.0,
   "row_wave": 0,
   "rows": 1,
   "scale": 1,
   "spread": 1.0,
   "start": 0.0,
   "stereo": 1,
   "sync": 0,
   "threshold": 0.019999999552965164
  },
  "8": {
   "breath": 0.05000000074505806,
   "f1_trim": 0.0,
   "f2_trim": 0.0,
   "f3_trim": 0.0,
   "jitter": 0.10000000149011612,
   "normalize": 1.0,
   "shift": 0.0,
   "tense": 0.5,
   "vib_delay": 300.0,
   "vib_depth": 0.0,
   "vib_rate": 5.5,
   "vowel": 0.0
  },
  "9": {
   "a_fine": 0.0,
   "a_level": 1.0,
   "a_shape": 0.5,
   "a_tune": 0,
   "a_user": 0,
   "a_wave": 0,
   "b_fine": 0.0,
   "b_level": 1.0,
   "b_shape": 0.5,
   "b_tune": 0,
   "b_user": 0,
   "b_wave": 1,
   "c_fine": 0.0,
   "c_level": 1.0,
   "c_shape": 0.5,
   "c_tune": 0,
   "c_user": 0,
   "c_wave": 2,
   "d_fine": 0.0,
   "d_level": 1.0,
   "d_shape": 0.5,
   "d_tune": 0,
   "d_user": 0,
   "d_wave": 3,
   "mix_law": 1,
   "p1_beats": 1.0,
   "p1_time_ms": 1000.0,
   "p1_x": -0.699999988079071,
   "p1_y": 0.699999988079071,
   "p2_beats": 1.0,
   "p2_time_ms": 1000.0,
   "p2_x": 0.699999988079071,
   "p2_y": 0.699999988079071,
   "p3_beats": 1.0,
   "p3_time_ms": 1000.0,
   "p3_x": 0.699999988079071,
   "p3_y": -0.699999988079071,
   "p4_beats": 1.0,
   "p4_time_ms": 1000.0,
   "p4_x": -0.699999988079071,
   "p4_y": -0.699999988079071,
   "p5_beats": 1.0,
   "p5_time_ms": 1000.0,
   "p5_x": 0.0,
   "p5_y": 0.0,
   "p6_beats": 1.0,
   "p6_time_ms": 1000.0,
   "p6_x": 0.0,
   "p6_y": 0.0,
   "p7_beats": 1.0,
   "p7_time_ms": 1000.0,
   "p7_x": 0.0,
   "p7_y": 0.0,
   "p8_beats": 1.0,
   "p8_time_ms": 1000.0,
   "p8_x": 0.0,
   "p8_y": 0.0,
   "path": 0,
   "path_loop": 1,
   "path_points": 4,
   "path_rate": 1.0,
   "path_sync": 0,
   "spread": 0.0,
   "x": 0.0,
   "y": 0.0
  }
 },
 "patch": {
  "channels": [
   {
    "amp": {
     "env": {
      "loop_mode": 0,
      "points": [
       {
        "t": 0.0,
        "v": 0.0
       },
       {
        "group": 1,
        "slope": 0.20000000298023224,
        "t": 5.0,
        "v": 1.0
       },
       {
        "group": 3,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.699999988079071
       },
       {
        "group": 4,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.0
       }
      ],
      "sustain": 2,
      "unit": 0
     },
     "pan": 0.0,
     "vel_sens": 0.5
    },
    "enabled": false,
    "fine": 0.0,
    "level": 0.800000011920929,
    "mode": 0,
    "mute": false,
    "pan": 0.0,
    "params": {
     "config": 0,
     "drift": 0.0,
     "main_pw": 0.5,
     "main_user": 0,
     "main_wave": 0,
     "mod_detune": 0.0,
     "mod_freq": 440.0,
     "mod_level": 0.5,
     "mod_pw": 0.5,
     "mod_ratio": 1.0,
     "mod_ratio_mode": 0,
     "mod_user": 0,
     "mod_wave": 0,
     "sync": 0,
     "unison": 1,
     "unison_detune": 15.0,
     "unison_spread": 0.5
    },
    "slots": [
     {
      "params": {},
      "type": 0
     },
     {
      "params": {},
      "type": 0
     }
    ],
    "transpose": 0
   },
   {
    "amp": {
     "env": {
      "loop_mode": 0,
      "points": [
       {
        "t": 0.0,
        "v": 0.0
       },
       {
        "group": 1,
        "slope": 0.20000000298023224,
        "t": 5.0,
        "v": 1.0
       },
       {
        "group": 3,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.699999988079071
       },
       {
        "group": 4,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.0
       }
      ],
      "sustain": 2,
      "unit": 0
     },
     "pan": 0.0,
     "vel_sens": 0.5
    },
    "enabled": false,
    "fine": 0.0,
    "level": 0.800000011920929,
    "mode": 0,
    "mute": false,
    "pan": 0.0,
    "params": {
     "config": 0,
     "drift": 0.0,
     "main_pw": 0.5,
     "main_user": 0,
     "main_wave": 0,
     "mod_detune": 0.0,
     "mod_freq": 440.0,
     "mod_level": 0.5,
     "mod_pw": 0.5,
     "mod_ratio": 1.0,
     "mod_ratio_mode": 0,
     "mod_user": 0,
     "mod_wave": 0,
     "sync": 0,
     "unison": 1,
     "unison_detune": 15.0,
     "unison_spread": 0.5
    },
    "slots": [
     {
      "params": {},
      "type": 0
     },
     {
      "params": {},
      "type": 0
     }
    ],
    "transpose": 0
   },
   {
    "amp": {
     "env": {
      "loop_mode": 0,
      "points": [
       {
        "t": 0.0,
        "v": 0.0
       },
       {
        "group": 1,
        "slope": 0.20000000298023224,
        "t": 5.0,
        "v": 1.0
       },
       {
        "group": 3,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.699999988079071
       },
       {
        "group": 4,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.0
       }
      ],
      "sustain": 2,
      "unit": 0
     },
     "pan": 0.0,
     "vel_sens": 0.5
    },
    "enabled": false,
    "fine": 0.0,
    "level": 0.800000011920929,
    "mode": 0,
    "mute": false,
    "pan": 0.0,
    "params": {
     "config": 0,
     "drift": 0.0,
     "main_pw": 0.5,
     "main_user": 0,
     "main_wave": 0,
     "mod_detune": 0.0,
     "mod_freq": 440.0,
     "mod_level": 0.5,
     "mod_pw": 0.5,
     "mod_ratio": 1.0,
     "mod_ratio_mode": 0,
     "mod_user": 0,
     "mod_wave": 0,
     "sync": 0,
     "unison": 1,
     "unison_detune": 15.0,
     "unison_spread": 0.5
    },
    "slots": [
     {
      "params": {},
      "type": 0
     },
     {
      "params": {},
      "type": 0
     }
    ],
    "transpose": 0
   }
  ],
  "envelopes": [
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   }
  ],
  "format": 3,
  "fx": {
   "chorus": {
    "delay_ms": 8.0,
    "depth": 0.5,
    "mix": 0.0,
    "rate": 0.6000000238418579
   },
   "crush": {
    "bits": 8.0,
    "downsample": 4.0,
    "mix": 0.0
   },
   "delay": {
    "beats": 0.75,
    "feedback": 0.4000000059604645,
    "mix": 0.0,
    "pingpong": 0,
    "sync": 0,
    "time_ms": 375.0,
    "tone": 0.6000000238418579
   },
   "drive": {
    "drive": 0.5,
    "mix": 0.0,
    "tone": 0.699999988079071
   },
   "multicomb": {
    "count": 4,
    "damping": 0.30000001192092896,
    "feedback": 0.800000011920929,
    "freq": 220.0,
    "mix": 0.0,
    "spread": 1.5
   },
   "reverb": {
    "damping": 0.4000000059604645,
    "mix": 0.0,
    "predelay_ms": 10.0,
    "size": 0.6000000238418579,
    "width": 1.0
   },
   "tape": {
    "age": 0.20000000298023224,
    "flutter": 0.30000001192092896,
    "hiss": 0.10000000149011612,
    "mix": 0.0,
    "saturation": 0.30000001192092896,
    "tone": 0.6000000238418579,
    "wow": 0.30000001192092896
   }
  },
  "gain_db": 0.0,
  "images": [
   "",
   "",
   "",
   ""
  ],
  "lfos": [
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   },
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   },
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   },
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   }
  ],
  "lyrics": {
   "end": 0,
   "text": ""
  },
  "master_adsr": {
   "a": 1.0,
   "d": 1.0,
   "r": 1.0,
   "s": 1.0
  },
  "matrix": [],
  "name": "",
  "samples": [],
  "seed": 1,
  "tables": [],
  "voice": {
   "mono_mode": 0,
   "voices": 8
  },
  "waves": [
   "",
   "",
   "",
   "",
   "",
   "",
   "",
   ""
  ]
 },
 "slots": {
  "0": {},
  "1": {
   "cutoff": 2000.0,
   "drive": 0.0,
   "filter_type": 4,
   "keytrack": 0.0,
   "reso": 0.20000000298023224
  },
  "2": {
   "damping": 0.20000000298023224,
   "feedback": 0.699999988079071,
   "freq": 261.6300048828125,
   "keytrack": 1.0,
   "mix": 0.5
  },
  "3": {
   "mix": 1.0,
   "reso": 0.5,
   "shift": 0.0,
   "vowel": 0.0
  },
  "4": {
   "freq": 440.0,
   "freq_mode": 0,
   "mix": 1.0,
   "ratio": 1.5,
   "user": 0,
   "wave": 0
  },
  "5": {
   "bias": 0.0,
   "drive": 0.30000001192092896,
   "mix": 1.0,
   "wave": 0
  },
  "6": {
   "bands": 48,
   "beats": 8.0,
   "duration": 4.0,
   "gamma": 1.0,
   "high_hz": 12000.0,
   "image": 1,
   "loop": 1,
   "low_hz": 80.0,
   "mix": 1.0,
   "position": 0.0,
   "q": 0.5,
   "stereo": 1,
   "time_mode": 0
  }
 }
}
)OGDEF";

// Card format 2 (v0.98.2): VOCODER GATE 0.3 -> 0.55, AUTO GATE added (on by default).
const char kCardDefaults2[] = R"OGDEF(
{
 "card_format": 2,
 "modes": {
  "0": {
   "config": 0,
   "drift": 0.0,
   "main_pw": 0.5,
   "main_user": 0,
   "main_wave": 0,
   "mod_detune": 0.0,
   "mod_freq": 440.0,
   "mod_level": 0.5,
   "mod_pw": 0.5,
   "mod_ratio": 1.0,
   "mod_ratio_mode": 0,
   "mod_user": 0,
   "mod_wave": 0,
   "sync": 0,
   "unison": 1,
   "unison_detune": 15.0,
   "unison_spread": 0.5
  },
  "1": {
   "algorithm": 0,
   "feedback": 0.0,
   "morph": 0.0,
   "op1_detune": 0.0,
   "op1_env": 0,
   "op1_fixed": 0,
   "op1_freq": 440.0,
   "op1_keyscale": 0.0,
   "op1_level": 1.0,
   "op1_morph": 0.0,
   "op1_ratio": 1.0,
   "op1_vel": 0.0,
   "op1_wave": 0,
   "op2_detune": 0.0,
   "op2_env": 0,
   "op2_fixed": 0,
   "op2_freq": 440.0,
   "op2_keyscale": 0.0,
   "op2_level": 0.0,
   "op2_morph": 0.0,
   "op2_ratio": 1.0,
   "op2_vel": 0.0,
   "op2_wave": 0,
   "op3_detune": 0.0,
   "op3_env": 0,
   "op3_fixed": 0,
   "op3_freq": 440.0,
   "op3_keyscale": 0.0,
   "op3_level": 0.0,
   "op3_morph": 0.0,
   "op3_ratio": 1.0,
   "op3_vel": 0.0,
   "op3_wave": 0,
   "op4_detune": 0.0,
   "op4_env": 0,
   "op4_fixed": 0,
   "op4_freq": 440.0,
   "op4_keyscale": 0.0,
   "op4_level": 0.0,
   "op4_morph": 0.0,
   "op4_ratio": 1.0,
   "op4_vel": 0.0,
   "op4_wave": 0,
   "op5_detune": 0.0,
   "op5_env": 0,
   "op5_fixed": 0,
   "op5_freq": 440.0,
   "op5_keyscale": 0.0,
   "op5_level": 0.0,
   "op5_morph": 0.0,
   "op5_ratio": 1.0,
   "op5_vel": 0.0,
   "op5_wave": 0,
   "op6_detune": 0.0,
   "op6_env": 0,
   "op6_fixed": 0,
   "op6_freq": 440.0,
   "op6_keyscale": 0.0,
   "op6_level": 0.0,
   "op6_morph": 0.0,
   "op6_ratio": 1.0,
   "op6_vel": 0.0,
   "op6_wave": 0,
   "pitch_env": 0,
   "pitch_env_depth": 0.0
  },
  "10": {
   "am": 0.0,
   "decay_ms": 400.0,
   "fine": 0.0,
   "fm": 0.0,
   "fold": 0.3499999940395355,
   "lpg_mode": 2,
   "mod_freq": 2.0,
   "mod_ratio": 2.0,
   "mod_track": 0,
   "mod_wave": 0,
   "open": 0.5,
   "shape": 0.0,
   "stages": 4,
   "strike": 0.5,
   "symmetry": 0.0,
   "tune": 0
  },
  "11": {
   "bow_pressure": 0.4000000059604645,
   "bright": 0.6000000238418579,
   "damp": 0.30000001192092896,
   "decay_ms": 3000.0,
   "exc_level": 0.800000011920929,
   "exciter": 0,
   "hardness": 0.6000000238418579,
   "material": 3,
   "modes": 1,
   "position": 0.30000001192092896,
   "space": 0.30000001192092896,
   "structure": 0.5
  },
  "12": {
   "attack_ms": 5.0,
   "bands": 2,
   "detune": 12.0,
   "formant": 0.0,
   "gate": 0.550000011920929,
   "gate_auto": 1,
   "input_gain": 0.0,
   "noise_mix": 0.0,
   "q": 0.5,
   "range_hi": 8000.0,
   "range_lo": 120.0,
   "release_ms": 80.0,
   "sample": 1,
   "shape": 0.5,
   "source": 0,
   "tilt": 0.0,
   "unison": 1,
   "unvoiced": 0.4000000059604645,
   "user_wave": 0,
   "wave": 0
  },
  "13": {
   "body": 0.5,
   "bright": 0.5,
   "decay": 0.5,
   "hammer": 0.5,
   "motion": 0.5,
   "noise": 0.5,
   "width": 0.5
  },
  "2": {
   "position": 0.0,
   "table": 1
  },
  "3": {
   "morph": 0.0,
   "odd_even": 0.0,
   "odd_even_a": 0.0,
   "odd_even_b": 0.0,
   "partials": 32,
   "random_phase": 1,
   "shape_a": 0,
   "shape_b": 1,
   "stretch": 0.0,
   "stretch_a": 0.0,
   "stretch_b": 0.0,
   "tilt": 0.0,
   "tilt_a": 0.0,
   "tilt_b": -0.5
  },
  "4": {
   "density": 30.0,
   "freeze": 0,
   "jitter": 0.10000000149011612,
   "key_track": 1,
   "pitch": 0.0,
   "pitch_jitter": 0.0,
   "position": 0.30000001192092896,
   "reverse_prob": 0.0,
   "sample": 1,
   "size_ms": 80.0,
   "source": 0,
   "speed": 1.0,
   "spread": 0.5,
   "window": 0
  },
  "5": {
   "end": 1.0,
   "group": 0,
   "loop_end": 0.75,
   "loop_start": 0.25,
   "loop_xfade_ms": 10.0,
   "play_mode": 0,
   "position": 0.0,
   "reverse": 0,
   "speed": 1.0,
   "start": 0.0
  },
  "6": {
   "age": 0.20000000298023224,
   "attack_ms": 15.0,
   "dropout": 0.0,
   "flutter": 0.30000001192092896,
   "group": 0,
   "hiss": 0.10000000149011612,
   "key_var": 0.30000001192092896,
   "motor": 0.5,
   "onset_ms": 6.0,
   "position": 0.0,
   "release_mode": 0,
   "rewind": 0.0,
   "saturation": 0.30000001192092896,
   "speed": 1.0,
   "start": 0.0,
   "tape_length": 8.0,
   "tone": 0.6000000238418579,
   "wow": 0.30000001192092896
  },
  "7": {
   "base_key": 60,
   "beats": 8.0,
   "db_range": 90.0,
   "duration": 4.0,
   "end": 1.0,
   "gamma": 2.0,
   "high_hz": 7040.0,
   "image": 1,
   "level_curve": 0,
   "loop": 1,
   "low_hz": 55.0,
   "low_note": 36,
   "mapping": 0,
   "position": 0.0,
   "row_wave": 0,
   "rows": 1,
   "scale": 1,
   "spread": 1.0,
   "start": 0.0,
   "stereo": 1,
   "sync": 0,
   "threshold": 0.019999999552965164,
   "time_mode": 0
  },
  "8": {
   "breath": 0.05000000074505806,
   "f1_trim": 0.0,
   "f2_trim": 0.0,
   "f3_trim": 0.0,
   "jitter": 0.10000000149011612,
   "normalize": 1.0,
   "shift": 0.0,
   "tense": 0.5,
   "vib_delay": 300.0,
   "vib_depth": 0.0,
   "vib_rate": 5.5,
   "vowel": 0.0
  },
  "9": {
   "a_fine": 0.0,
   "a_level": 1.0,
   "a_shape": 0.5,
   "a_tune": 0,
   "a_user": 0,
   "a_wave": 0,
   "b_fine": 0.0,
   "b_level": 1.0,
   "b_shape": 0.5,
   "b_tune": 0,
   "b_user": 0,
   "b_wave": 1,
   "c_fine": 0.0,
   "c_level": 1.0,
   "c_shape": 0.5,
   "c_tune": 0,
   "c_user": 0,
   "c_wave": 2,
   "d_fine": 0.0,
   "d_level": 1.0,
   "d_shape": 0.5,
   "d_tune": 0,
   "d_user": 0,
   "d_wave": 3,
   "mix_law": 1,
   "p1_beats": 1.0,
   "p1_time_ms": 1000.0,
   "p1_x": -0.699999988079071,
   "p1_y": 0.699999988079071,
   "p2_beats": 1.0,
   "p2_time_ms": 1000.0,
   "p2_x": 0.699999988079071,
   "p2_y": 0.699999988079071,
   "p3_beats": 1.0,
   "p3_time_ms": 1000.0,
   "p3_x": 0.699999988079071,
   "p3_y": -0.699999988079071,
   "p4_beats": 1.0,
   "p4_time_ms": 1000.0,
   "p4_x": -0.699999988079071,
   "p4_y": -0.699999988079071,
   "p5_beats": 1.0,
   "p5_time_ms": 1000.0,
   "p5_x": 0.0,
   "p5_y": 0.0,
   "p6_beats": 1.0,
   "p6_time_ms": 1000.0,
   "p6_x": 0.0,
   "p6_y": 0.0,
   "p7_beats": 1.0,
   "p7_time_ms": 1000.0,
   "p7_x": 0.0,
   "p7_y": 0.0,
   "p8_beats": 1.0,
   "p8_time_ms": 1000.0,
   "p8_x": 0.0,
   "p8_y": 0.0,
   "path": 0,
   "path_loop": 1,
   "path_points": 4,
   "path_rate": 1.0,
   "path_sync": 0,
   "spread": 0.0,
   "x": 0.0,
   "y": 0.0
  }
 },
 "patch": {
  "channels": [
   {
    "amp": {
     "env": {
      "loop_mode": 0,
      "points": [
       {
        "t": 0.0,
        "v": 0.0
       },
       {
        "group": 1,
        "slope": 0.20000000298023224,
        "t": 5.0,
        "v": 1.0
       },
       {
        "group": 3,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.699999988079071
       },
       {
        "group": 4,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.0
       }
      ],
      "sustain": 2,
      "unit": 0
     },
     "pan": 0.0,
     "vel_sens": 0.5
    },
    "enabled": false,
    "fine": 0.0,
    "level": 0.800000011920929,
    "mode": 0,
    "mute": false,
    "pan": 0.0,
    "params": {
     "config": 0,
     "drift": 0.0,
     "main_pw": 0.5,
     "main_user": 0,
     "main_wave": 0,
     "mod_detune": 0.0,
     "mod_freq": 440.0,
     "mod_level": 0.5,
     "mod_pw": 0.5,
     "mod_ratio": 1.0,
     "mod_ratio_mode": 0,
     "mod_user": 0,
     "mod_wave": 0,
     "sync": 0,
     "unison": 1,
     "unison_detune": 15.0,
     "unison_spread": 0.5
    },
    "slots": [
     {
      "params": {},
      "type": 0
     },
     {
      "params": {},
      "type": 0
     }
    ],
    "transpose": 0
   },
   {
    "amp": {
     "env": {
      "loop_mode": 0,
      "points": [
       {
        "t": 0.0,
        "v": 0.0
       },
       {
        "group": 1,
        "slope": 0.20000000298023224,
        "t": 5.0,
        "v": 1.0
       },
       {
        "group": 3,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.699999988079071
       },
       {
        "group": 4,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.0
       }
      ],
      "sustain": 2,
      "unit": 0
     },
     "pan": 0.0,
     "vel_sens": 0.5
    },
    "enabled": false,
    "fine": 0.0,
    "level": 0.800000011920929,
    "mode": 0,
    "mute": false,
    "pan": 0.0,
    "params": {
     "config": 0,
     "drift": 0.0,
     "main_pw": 0.5,
     "main_user": 0,
     "main_wave": 0,
     "mod_detune": 0.0,
     "mod_freq": 440.0,
     "mod_level": 0.5,
     "mod_pw": 0.5,
     "mod_ratio": 1.0,
     "mod_ratio_mode": 0,
     "mod_user": 0,
     "mod_wave": 0,
     "sync": 0,
     "unison": 1,
     "unison_detune": 15.0,
     "unison_spread": 0.5
    },
    "slots": [
     {
      "params": {},
      "type": 0
     },
     {
      "params": {},
      "type": 0
     }
    ],
    "transpose": 0
   },
   {
    "amp": {
     "env": {
      "loop_mode": 0,
      "points": [
       {
        "t": 0.0,
        "v": 0.0
       },
       {
        "group": 1,
        "slope": 0.20000000298023224,
        "t": 5.0,
        "v": 1.0
       },
       {
        "group": 3,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.699999988079071
       },
       {
        "group": 4,
        "slope": 0.699999988079071,
        "t": 300.0,
        "v": 0.0
       }
      ],
      "sustain": 2,
      "unit": 0
     },
     "pan": 0.0,
     "vel_sens": 0.5
    },
    "enabled": false,
    "fine": 0.0,
    "level": 0.800000011920929,
    "mode": 0,
    "mute": false,
    "pan": 0.0,
    "params": {
     "config": 0,
     "drift": 0.0,
     "main_pw": 0.5,
     "main_user": 0,
     "main_wave": 0,
     "mod_detune": 0.0,
     "mod_freq": 440.0,
     "mod_level": 0.5,
     "mod_pw": 0.5,
     "mod_ratio": 1.0,
     "mod_ratio_mode": 0,
     "mod_user": 0,
     "mod_wave": 0,
     "sync": 0,
     "unison": 1,
     "unison_detune": 15.0,
     "unison_spread": 0.5
    },
    "slots": [
     {
      "params": {},
      "type": 0
     },
     {
      "params": {},
      "type": 0
     }
    ],
    "transpose": 0
   }
  ],
  "envelopes": [
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   },
   {
    "loop_mode": 0,
    "points": [
     {
      "t": 0.0,
      "v": 0.0
     }
    ],
    "sustain": -1,
    "unit": 0
   }
  ],
  "format": 3,
  "fx": {
   "chorus": {
    "delay_ms": 8.0,
    "depth": 0.5,
    "mix": 0.0,
    "rate": 0.6000000238418579
   },
   "crush": {
    "bits": 8.0,
    "downsample": 4.0,
    "mix": 0.0
   },
   "delay": {
    "beats": 0.75,
    "feedback": 0.4000000059604645,
    "mix": 0.0,
    "pingpong": 0,
    "sync": 0,
    "time_ms": 375.0,
    "tone": 0.6000000238418579
   },
   "drive": {
    "drive": 0.5,
    "mix": 0.0,
    "tone": 0.699999988079071
   },
   "multicomb": {
    "count": 4,
    "damping": 0.30000001192092896,
    "feedback": 0.800000011920929,
    "freq": 220.0,
    "mix": 0.0,
    "spread": 1.5
   },
   "reverb": {
    "damping": 0.4000000059604645,
    "mix": 0.0,
    "predelay_ms": 10.0,
    "size": 0.6000000238418579,
    "width": 1.0
   },
   "tape": {
    "age": 0.20000000298023224,
    "flutter": 0.30000001192092896,
    "hiss": 0.10000000149011612,
    "mix": 0.0,
    "saturation": 0.30000001192092896,
    "tone": 0.6000000238418579,
    "wow": 0.30000001192092896
   }
  },
  "gain_db": 0.0,
  "images": [
   "",
   "",
   "",
   ""
  ],
  "lfos": [
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   },
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   },
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   },
   {
    "fade_ms": 0.0,
    "key_restart": true,
    "phase": 0.0,
    "poly": true,
    "rate_hz": 2.0,
    "sync": false,
    "sync_beats": 1.0,
    "user_wave": 0,
    "wave": 0
   }
  ],
  "lyrics": {
   "end": 0,
   "text": ""
  },
  "master_adsr": {
   "a": 1.0,
   "d": 1.0,
   "r": 1.0,
   "s": 1.0
  },
  "matrix": [],
  "name": "",
  "perf": {
   "key": {
    "chord": 0,
    "chord_type": 0,
    "lock": 0,
    "memory": [],
    "notes": 3,
    "root": 0,
    "rows": 0,
    "scale": "Major",
    "strum_dir": 0,
    "strum_ms": 0,
    "voice_leading": false,
    "voicing": 0
   }
  },
  "samples": [],
  "seed": 1,
  "tables": [],
  "voice": {
   "mono_mode": 0,
   "voices": 8
  },
  "waves": [
   "",
   "",
   "",
   "",
   "",
   "",
   "",
   ""
  ]
 },
 "slots": {
  "0": {},
  "1": {
   "cutoff": 2000.0,
   "drive": 0.0,
   "filter_type": 4,
   "keytrack": 0.0,
   "reso": 0.20000000298023224
  },
  "2": {
   "damping": 0.20000000298023224,
   "feedback": 0.699999988079071,
   "freq": 261.6300048828125,
   "keytrack": 1.0,
   "mix": 0.5
  },
  "3": {
   "mix": 1.0,
   "reso": 0.5,
   "shift": 0.0,
   "vowel": 0.0
  },
  "4": {
   "freq": 440.0,
   "freq_mode": 0,
   "mix": 1.0,
   "ratio": 1.5,
   "user": 0,
   "wave": 0
  },
  "5": {
   "bias": 0.0,
   "drive": 0.30000001192092896,
   "mix": 1.0,
   "wave": 0
  },
  "6": {
   "bands": 48,
   "beats": 8.0,
   "depth": 1.0,
   "duration": 4.0,
   "gamma": 1.0,
   "high_hz": 12000.0,
   "image": 1,
   "loop": 1,
   "low_hz": 80.0,
   "mix": 1.0,
   "position": 0.0,
   "q": 0.5,
   "source": 0,
   "stereo": 1,
   "time_mode": 0
  }
 }
}
)OGDEF";

const CardDefaults kCardDefaults[] = {{1, kCardDefaults1}, {2, kCardDefaults2}};
