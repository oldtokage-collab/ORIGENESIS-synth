/*
* Copyright 2018 Axel Waggershauser
*/
// SPDX-License-Identifier: Apache-2.0

#pragma once

// Thread local or static memory may be used to reduce the number of (re-)allocations of temporary variables
// in e.g. the HistogramBinarizer. The default is thread_local, which is the best option for performance and safety in most cases. If
// your platform doesn't support thread_local, you can switch to static, but be aware that this makes the code not thread safe.
// For Windows in Visual Studio 2019 on Intel 64-bit using thread_local causes a dependency to VCRUNTIME140_1.dll, so you need 2019
// runtime DLLs instead of only 2015 version.
// Changed for ORIGENESIS (v0.99.36): nothing on MinGW. Its thread_local (emutls) gives the memory of a
// thread's variables back before their destructors run: the end of a thread that read a card broke the heap.
#if defined(__MINGW32__)
#define ZX_THREAD_LOCAL
#else
#define ZX_THREAD_LOCAL thread_local // '' (nothing), 'thread_local' or 'static'
#endif

// The Galois Field abstractions used in Reed-Solomon error correction code use more memory than required to improve performance (20% - 100%).
// If RAM is scarce, you can define LIBRSCPP_SAVE_MEMORY to reduce memory usage. The effect is a few kB big.
// #define LIBRSCPP_SAVE_MEMORY
