// Radix-2 FFT with its tables made once. One object per thread.
#pragma once
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

using cpx = std::complex<float>;

class Fft
{
  public:
	explicit Fft(size_t n)
	  : n_(n)
	  , rev_(n)
	{
		// the factors of every pass one after another, real and imaginary parts
		// apart, so the compiler can do several at once
		for (size_t half = 1; half < n; half *= 2)
			for (int part = 0; part < 2; part++)
				for (size_t k = 0; k < half; k++) {
					const double a = -std::numbers::pi * double(k) / double(half);
					tw_.push_back(float(part ? std::sin(a) : std::cos(a)));
				}
		re_.resize(n);
		im_.resize(n);
		size_t bits = 0;
		while ((size_t(1) << bits) < n)
			bits++;
		for (size_t i = 0; i < n; i++) {
			size_t r = 0;
			for (size_t b = 0; b < bits; b++)
				if (i & (size_t(1) << b))
					r |= size_t(1) << (bits - 1 - b);
			rev_[i] = unsigned(r);
		}
	}
	void run(cpx* d)
	{
		float *__restrict re = re_.data(), *__restrict im = im_.data();
		for (size_t i = 0; i < n_; i++) {
			re[i] = d[rev_[i]].real();
			im[i] = d[rev_[i]].imag();
		}
		const float* tw = tw_.data();
		for (size_t half = 1; half < n_; tw += half * 2, half *= 2)
			for (size_t i = 0; i < n_; i += half * 2)
				pass(re + i, im + i, re + i + half, im + i + half, tw, tw + half, half);
		for (size_t i = 0; i < n_; i++)
			d[i] = cpx(re[i], im[i]);
	}

  private:
	static void pass(float* __restrict ar, float* __restrict ai, float* __restrict br, float* __restrict bi, const float* __restrict wr, const float* __restrict wi, size_t half)
	{
		for (size_t k = 0; k < half; k++) {
			const float tr = br[k] * wr[k] - bi[k] * wi[k];
			const float ti = br[k] * wi[k] + bi[k] * wr[k];
			br[k] = ar[k] - tr;
			bi[k] = ai[k] - ti;
			ar[k] += tr;
			ai[k] += ti;
		}
	}
	size_t n_;
	std::vector<float> tw_, re_, im_;
	std::vector<unsigned> rev_;
};
