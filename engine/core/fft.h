// In-place radix-2 complex FFT. Used off the audio thread (table
// generation); it does not allocate, so it is also real-time safe.
#pragma once

namespace og {

// n must be a power of two. inverse = true computes the unscaled inverse.
void fft(double* re, double* im, int n, bool inverse);

}  // namespace og
