// 48 kHz -> 44.1 kHz resampler for the Bluetooth output: the A2DP library only offers
// headphones 44.1 kHz, and the synth runs at 48 kHz.
//
// Polyphase windowed sinc: 147 phases (44100 / 48000 = 147 / 160) x 48 taps, Kaiser window.
// Whatever the synth makes above 22 kHz can only fold back above 20 kHz, out of hearing. What
// matters is the interpolation's images, which would fold down into the audible range. Measured
// on the PC (`sim resample`): flat to 19 kHz, -1 dB at 20 kHz, anything that isn't the input tone
// at least 85 dB below it. 28 KB of coefficients.
#pragma once
#include <math.h>
#include <stdint.h>

class Resampler48to441 {
public:
  static const int L = 147, M = 160, TAPS = 48;

  void begin() {
    const double fc   = 21000.0 / 48000.0;   // cutoff, as a fraction of the input rate
    const double beta = 7.0;                 // Kaiser window shape
    for (int ph = 0; ph < L; ph++) {
      double sum = 0.0;
      for (int m = 0; m < TAPS; m++) {
        // distance from the output instant to tap m, in input samples
        double d = (double)ph / L + TAPS / 2 - 1 - m;
        double x = d / (TAPS / 2.0);
        double w = fabs(x) >= 1.0 ? 0.0 : bessel0(beta * sqrt(1.0 - x * x)) / bessel0(beta);
        double a = M_PI * 2.0 * fc * d;
        double s = d == 0.0 ? 1.0 : sin(a) / a;
        coef[ph][m] = (float)(s * w);
        sum += s * w;
      }
      for (int m = 0; m < TAPS; m++) coef[ph][m] = (float)(coef[ph][m] / sum);   // unity gain at DC
    }
    reset();
  }

  void reset() {
    for (int i = 0; i < 2 * TAPS; i++) hist[i] = 0.0f;
    hw = 0; phase = 0; pending = 0;
  }

  // input samples still to put() before the next get()
  int  needed() const { return pending; }
  void put(float x) { hist[hw] = x; hist[hw + TAPS] = x; hw = (hw + 1) % TAPS; pending--; }

  float get() {
    const float *c = coef[phase], *h = &hist[hw];   // h[0..TAPS-1]: oldest .. newest input
    float y = 0.0f;
    for (int m = 0; m < TAPS; m++) y += c[m] * h[m];
    phase += M;
    pending = phase / L;                            // the next output is 1 or 2 inputs later
    phase %= L;
    return y;
  }

private:
  static double bessel0(double x) {
    double s = 1.0, t = 1.0;
    for (int k = 1; k < 30; k++) { t *= (x / (2 * k)) * (x / (2 * k)); s += t; }
    return s;
  }
  float coef[L][TAPS];
  float hist[2 * TAPS];          // each input written twice, so the window is always contiguous
  int   hw = 0, phase = 0, pending = 0;
};
