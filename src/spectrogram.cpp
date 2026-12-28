#include "spectrogram.h"
#include "fft.h"

#include <algorithm>
#include <array>
#include <bit>
#include <thread>

namespace {
constexpr int kBins = Spectrogram::kBins;
constexpr int kSizes = 5; // window lengths, each half of the one before
constexpr float kFloor = -100.f; // dB of byte 0, half a dB per step
constexpr float kRange = 45.f; // dB from silent to loud on the picture
constexpr double kTilt = 3.; // dB per octave; music gets quieter upwards

// Where a bin of the picture is in the spectrum of one window length
struct Place
{
	int from = 0, to = 0; // loudest of these
	float frac = -1.f; // or between from and to, when they are far apart
};

float
Power(const std::vector<float>& p, const Place& at)
{
	if (at.frac >= 0.f)
		return p[size_t(at.from)] * (1.f - at.frac) + p[size_t(at.to)] * at.frac;
	return *std::max_element(p.begin() + at.from, p.begin() + at.to + 1);
}
} // namespace

double
Spectrogram::freqOf(double bin)
{
	return kLow * std::pow(kHigh / kLow, (bin + 0.5) / kBins);
}

double
Spectrogram::binOf(double freq)
{
	return std::log(freq / kLow) / std::log(kHigh / kLow) * kBins - 0.5;
}

int
Spectrogram::at(double time, double span, const uint8_t*& a, const uint8_t*& b) const
{
	double scale = 1.;
	size_t lv = 0;
	while (span * fps * scale > 1. && lv + 1 < levels.size()) {
		scale *= 0.5;
		lv++;
	}
	const auto& l = levels[lv];
	const long last = long(l.size() / kBins) - 1;
	const double pos = std::clamp((time * fps + 0.5) * scale - 0.5, 0., double(last));
	const long i = long(pos);
	a = l.data() + i * kBins;
	b = l.data() + std::min(i + 1, last) * kBins;
	return int((pos - double(i)) * 256.);
}

// A long window tells pitches apart but smears a hit over its whole length, a
// short one is sharp in time but blurs the pitch. Each bin takes the quieter of
// the two, so a sound shows only where and when both hear it. The windows get
// shorter towards the highs.
bool
BuildSpectrogram(const AudioData& audio, Spectrogram& out, const std::atomic<bool>* cancel)
{
	const auto x = audio.mono();
	const long n = long(x.size());
	const double rate = audio.rate;
	const long hop = std::max(1L, std::lround(rate / 256.));
	const size_t count = size_t(n / hop) + 1;
	out.fps = rate / double(hop);
	out.seconds = audio.seconds();

	const size_t longest = std::bit_ceil(size_t(rate * 0.07)); // 4096 at 44.1 and 48 kHz
	std::array<std::array<Place, kBins>, kSizes> place;
	for (size_t s = 0; s < kSizes; s++) {
		const double size = double(longest >> s), top = size / 2. - 1.;
		for (int i = 0; i < kBins; i++) {
			const double lo = std::min(top, Spectrogram::freqOf(i - 0.5) * size / rate);
			const double hi = std::min(top, Spectrogram::freqOf(i + 0.5) * size / rate);
			auto& p = place[s][size_t(i)];
			if (hi - lo < 1.) {
				const double mid = (lo + hi) / 2.;
				p.from = int(mid);
				p.to = std::min(p.from + 1, int(top));
				p.frac = float(mid - p.from);
			} else {
				p.from = int(std::lround(lo));
				p.to = int(std::lround(hi));
			}
		}
	}
	struct Bin
	{
		size_t size;	// of the long window; the short one is two steps shorter
		float next;		// how much of the pair one step shorter
		float tilt;
		bool on;		// the file has such a frequency
	};
	std::array<Bin, kBins> bins;
	for (int i = 0; i < kBins; i++) {
		const double f = Spectrogram::freqOf(i);
		const double at = std::clamp(std::log2(f / 150.) / 2.2, 0., double(kSizes - 3));
		auto& b = bins[size_t(i)];
		b.size = std::min(size_t(at), size_t(kSizes - 4));
		b.next = float(at - double(b.size));
		b.tilt = float(kTilt * std::log2(f / 1000.));
		b.on = f < rate * 0.48;
	}

	auto& base = out.levels.emplace_back(count * size_t(kBins));
	std::atomic<size_t> next{ 0 };
	constexpr size_t kBlock = 512; // columns a thread takes at once, even
	auto work = [&] {
		std::vector<Fft> fft;
		std::vector<std::vector<float>> window, now, then;
		for (size_t s = 0; s < kSizes; s++) {
			const size_t size = longest >> s;
			fft.emplace_back(size);
			auto& w = window.emplace_back(size);
			for (size_t i = 0; i < size; i++) // a full scale sine comes out as 1
				w[i] = float((0.5 - 0.5 * std::cos(2. * std::numbers::pi * (double(i) + 0.5) / double(size))) * 4. / double(size));
			now.emplace_back(size / 2);
			then.emplace_back(size / 2);
		}
		std::vector<cpx> buf(longest);
		auto write = [&](size_t column, const std::vector<std::vector<float>>& power) {
			uint8_t* to = base.data() + column * size_t(kBins);
			for (size_t i = 0; i < kBins; i++) {
				const auto& b = bins[i];
				if (!b.on)
					continue;
				auto pair = [&](size_t s) {
					return 10.f * std::log10(std::min(Power(power[s], place[s][i]), Power(power[s + 2], place[s + 2][i])) + 1e-12f);
				};
				const float db = pair(b.size) * (1.f - b.next) + pair(b.size + 1) * b.next + b.tilt;
				to[i] = uint8_t(std::clamp((db - kFloor) * 2.f, 0.f, 255.f));
			}
		};
		for (size_t from; (from = next.fetch_add(kBlock)) < count;) {
			if (cancel && cancel->load())
				return;
			// two real columns per complex FFT
			for (size_t k = from; k < std::min(count, from + kBlock); k += 2) {
				for (size_t s = 0; s < kSizes; s++) {
					const size_t size = longest >> s;
					const auto& w = window[s];
					const long start = long(k) * hop - long(size / 2);
					for (size_t i = 0; i < size; i++) {
						const long a = start + long(i), b = a + hop;
						buf[i] = cpx(a >= 0 && a < n ? x[size_t(a)] * w[i] : 0.f, b >= 0 && b < n ? x[size_t(b)] * w[i] : 0.f);
					}
					fft[s].run(buf.data());
					for (size_t i = 0; i < size / 2; i++) {
						const cpx p = buf[i], q = std::conj(buf[(size - i) % size]);
						now[s][i] = std::norm(p + q) * 0.25f;
						then[s][i] = std::norm(p - q) * 0.25f;
					}
				}
				write(k, now);
				if (k + 1 < count)
					write(k + 1, then);
			}
		}
	};
	{
		std::vector<std::jthread> threads;
		for (unsigned i = 1; i < std::clamp(std::thread::hardware_concurrency(), 2u, 8u); i++)
			threads.emplace_back(work);
		work();
	}
	if (cancel && cancel->load())
		return false;

	// The loudest moments set the scale, so quiet files look the same as loud
	// ones; a nearly silent one stays dark. Every pitch is measured against the
	// whole song and against itself, half each, or a constant bass and hiss
	// would hide everything else.
	std::vector<std::array<uint32_t, 256>> seen(static_cast<size_t>(kBins));
	for (size_t i = 0; i < base.size(); i++)
		seen[i % kBins][base[i]]++;
	auto loudest = [](const std::array<uint32_t, 256>& h, size_t above) {
		size_t top = 255;
		while (top > 0 && h[top] <= above)
			above -= h[top--];
		return float(top) / 2.f + kFloor;
	};
	std::array<uint32_t, 256> every{};
	std::array<float, kBins> own;
	for (size_t i = 0; i < kBins; i++) {
		own[i] = loudest(seen[i], count / 100);
		for (size_t v = 0; v < every.size(); v++)
			every[v] += seen[i][v];
	}
	const float all = loudest(every, base.size() / 400);
	std::vector<std::array<uint8_t, 256>> map(static_cast<size_t>(kBins));
	for (int i = 0; i < kBins; i++) {
		float near = 0.f;
		int n = 0;
		for (int k = std::max(0, i - 12); k <= std::min(kBins - 1, i + 12); k++, n++)
			near += own[size_t(k)];
		const float loud = std::max((all + std::max(near / float(n), all - 30.f)) / 2.f, kFloor + kRange);
		for (size_t v = 0; v < every.size(); v++) {
			const float at = std::clamp((float(v) / 2.f + kFloor - loud) / kRange + 1.f, 0.f, 1.f);
			map[size_t(i)][v] = uint8_t(std::lround(at * at * 255.f)); // more room for the loud ones
		}
	}
	for (size_t i = 0; i < base.size(); i++)
		base[i] = map[i % kBins][base[i]];

	while (out.levels.back().size() / kBins > 256) {
		const auto& p = out.levels.back();
		const size_t had = p.size() / kBins;
		std::vector<uint8_t> l((had + 1) / 2 * kBins);
		for (size_t c = 0; c < had; c++)
			for (size_t i = 0; i < kBins; i++)
				l[c / 2 * kBins + i] = std::max(l[c / 2 * kBins + i], p[c * kBins + i]);
		out.levels.push_back(std::move(l));
	}
	return true;
}
