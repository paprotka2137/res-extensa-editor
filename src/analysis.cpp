#include "analysis.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace {
// Second order low or high pass (Butterworth)
struct Biquad
{
	double b0, b1, b2, a1, a2;
	double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
	Biquad(double freq, double rate, bool high)
	{
		const double w = 2. * std::numbers::pi * std::min(freq, rate * 0.45) / rate;
		const double c = std::cos(w), al = std::sin(w) / std::numbers::sqrt2;
		const double a0 = 1. + al;
		const double k = high ? (1. + c) / 2. : (1. - c) / 2.;
		b0 = k / a0;
		b1 = (high ? -2. : 2.) * k / a0;
		b2 = k / a0;
		a1 = -2. * c / a0;
		a2 = (1. - al) / a0;
	}
	double run(double x)
	{
		const double y = b0 * x + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
		x2 = x1;
		x1 = x;
		y2 = y1;
		y1 = y;
		return y;
	}
};

WavePoint
Max(const WavePoint& a, const WavePoint& b)
{
	return { std::max(a.low, b.low), std::max(a.mid, b.mid), std::max(a.high, b.high) };
}
} // namespace

Waveform
BuildWaveform(const AudioData& a)
{
	Waveform w;
	w.rate = a.rate;
	const auto m = a.mono();
	const size_t n = m.size() / Waveform::kBase + 1;
	std::vector<std::array<float, 3>> raw(n, { 0.f, 0.f, 0.f });
	Biquad low(180., a.rate, false), midHi(180., a.rate, true),
	  midLo(2800., a.rate, false), high(2800., a.rate, true);
	std::array<float, 3> top{ 1e-4f, 1e-4f, 1e-4f };
	for (size_t i = 0; i < m.size(); i++) {
		const double x = m[i];
		const float v[3] = { float(std::abs(low.run(x))),
							 float(std::abs(midLo.run(midHi.run(x)))),
							 float(std::abs(high.run(x))) };
		auto& r = raw[i / Waveform::kBase];
		for (size_t b = 0; b < 3; b++) {
			r[b] = std::max(r[b], v[b]);
			top[b] = std::max(top[b], v[b]);
		}
	}
	// The highs are much quieter than the rest; each band gets some of its own
	// range so hats stay visible next to a kick.
	const float all = std::max({ top[0], top[1], top[2] });
	std::array<float, 3> scale;
	for (size_t b = 0; b < 3; b++)
		scale[b] = 255.f / std::sqrt(all * top[b]);
	std::vector<WavePoint> l0(n);
	for (size_t i = 0; i < n; i++) {
		auto q = [&](size_t b) {
			return uint8_t(std::min(255.f, raw[i][b] * scale[b]));
		};
		l0[i] = { q(0), q(1), q(2) };
	}
	w.levels.push_back(std::move(l0));
	while (w.levels.back().size() > 256) {
		const auto& p = w.levels.back();
		std::vector<WavePoint> l((p.size() + 1) / 2);
		for (size_t i = 0; i < l.size(); i++)
			l[i] = i * 2 + 1 < p.size() ? Max(p[i * 2], p[i * 2 + 1]) : p[i * 2];
		w.levels.push_back(std::move(l));
	}
	return w;
}

WavePoint
Waveform::peak(double from, double to) const
{
	if (levels.empty() || to < 0.)
		return {};
	double a = from * rate / kBase, b = to * rate / kBase;
	size_t lv = 0;
	while (b - a > 3. && lv + 1 < levels.size()) {
		a *= 0.5;
		b *= 0.5;
		lv++;
	}
	const auto& l = levels[lv];
	const long n = long(l.size());
	const long i0 = std::max(0L, long(std::floor(a)));
	const long i1 = std::min(n - 1, long(std::floor(b)));
	WavePoint p;
	for (long i = i0; i <= i1; i++)
		p = Max(p, l[size_t(i)]);
	return p;
}
