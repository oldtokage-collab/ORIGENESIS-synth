/* v0.99.10 (devdocs rt-code-pin): the code the audio thread runs, gathered
   into one place right after .plt, so og_zero can pin it (code_pin.h).

   Before, the engine's functions were spread over almost all of .text
   (4.4 MB wide): the pages holding them were 225 (900 KiB) of 5.6 MB.
   Here: the sound engine (code and constant tables), the ALSA driver and
   libgcc's helpers (complex division, atomics). Added to the default linker
   script (INSERT): before .text, so these rules take their sections first.
   __og_rt_start / __og_rt_end mark the range. */
SECTIONS
{
  .text.og_rt :
  {
    __og_rt_start = .;
    *libog_engine.a:*(.text .text.* .rodata .rodata.*)
    *audio_alsa.cpp.o(.text .text.* .rodata .rodata.*)
    *libgcc.a:*(.text .text.*)
    __og_rt_end = .;
  }
}
INSERT BEFORE .text;
