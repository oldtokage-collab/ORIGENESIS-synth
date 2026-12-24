// v0.99.10 (devdocs rt-code-pin): the code the audio thread runs, for
// pinning (mem_pin.h, PinClass::Code).
//
// Code pages are file-backed: the kernel's compaction moves them (mlock does
// not stop it) and, under memory pressure, drops them to be read again from
// the microSD. A write pin (io_uring) cannot take an r-x page as it is
// (EFAULT); made writable for the moment of pinning, the page is copied into
// an anonymous one by the kernel (copy on write, as RELRO) and that copy is
// pinned; then the range is r-x again. Checked on the device
// (devdocs/device/v0.99.10/inventory/tools/code_remap_test.c): pinned this
// way while three threads ran the code, no call went wrong.
//
// The ranges, in this order:
//   - og_zero's .plt and .text.og_rt: the sound engine's code and constant
//     tables, the ALSA driver's and libgcc's, gathered there by og_rt.ld
//     (about 0.7 MB instead of pages spread over the 5.6 MB of .text);
//   - libm's code (the math the voices and effects call, with its tables);
//   - in libc, the pages of the functions the audio thread calls (memcpy,
//     memset ..., the versions the loader picked for this CPU).
// libasound's code is left to mlock (its inner functions have no names to
// find them by).
#pragma once

#include <string>

#include "core/memory_pinner.h"

namespace og::zero {

struct CodeRanges {
  og::MemRanges ranges;  // page-aligned, not overlapping
  std::string parts;     // "og_zero 0.70 MB, libm 0.55 MB, libc 0.05 MB"
};

// From the app thread, once at start (reads /proc/self/exe's section headers).
CodeRanges audioCodeRanges();

}  // namespace og::zero
