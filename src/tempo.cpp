#include "tempo.h"
#include "fft.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <numeric>

namespace {
constexpr double kPi = std::numbers::pi;

// Moves a rough onset time to where the sound really starts: the steepest
// rise of the short time energy around it.
double
RefineOnset(const float* x, size_t n, int rate, double rough)
{
	const int win = std::max(8, int(rate * 0.0025));
	const int hop = std::max(2, rate / 8000);
	const long from = long((rough - 0.016) * rate);
	const long to = long((rough + 0.014) * rate);
	const long lo = from - win - 2, hi = to + win + 2;
	// running sum of the squared first difference (tilts towards the attack)
	std::vector<double> sum(size_t(hi - lo + 1), 0.);
	for (long i = lo; i < hi; i++) {
		double v = 0.;
		if (i > 0 && i < long(n)) {
			const double d = x[i] - 0.7 * x[i - 1];
			v = d * d;
		}
		sum[size_t(i - lo + 1)] = sum[size_t(i - lo)] + v;
	}
	auto energy = [&](long a, long b) {
		return sum[size_t(b - lo)] - sum[size_t(a - lo)];
	};
	double peak = 1e-9;
	for (long i = from; i <= to; i += hop)
		peak = std::max(peak, energy(i, i + win));
	double best = -1.;
	long bestAt = long(rough * rate);
	for (long i = from; i <= to; i += hop) {
		const double before = energy(i - win, i);
		const double after = energy(i, i + win);
		// a rise counts by its ratio, but only as far as it is loud
		const double r = std::log((after + peak * 0.02) / (before + peak * 0.02)) *
						 std::sqrt(after / peak);
		if (r > best) {
			best = r;
			bestAt = i;
		}
	}
	return double(bestAt) / rate;
}
} // namespace

std::vector<Onset>
FindOnsets(const float* x,
		   size_t n,
		   int rate,
		   const TempoProgress& progress,
		   const std::atomic<bool>* cancel)
{
	std::vector<Onset> out;
	const size_t size = rate > 60000 ? 2048 : 1024;
	const size_t hop = size_t(rate / 200);
	if (n < size * 4 || hop == 0)
		return out;
	const size_t count = (n + size) / hop;
	const double frameSec = double(hop) / rate;

	// bands about a third of an octave wide
	std::vector<std::pair<int, int>> bands;
	{
		double f = 40.;
		int last = 1;
		while (f < std::min(16000., rate * 0.45)) {
			const double next = std::max(f * 1.26, f + double(rate) / double(size));
			const int a = last;
			const int b = std::max(a + 1, int(next * double(size) / rate));
			if (b >= int(size / 2))
				break;
			bands.push_back({ a, b });
			last = b;
			f = next;
		}
	}
	const size_t nb = bands.size();
	size_t lowBands = 0;
	while (lowBands < nb && bands[lowBands].second * double(rate) / double(size) < 200.)
		lowBands++;
	lowBands = std::max<size_t>(lowBands, 2);

	std::vector<float> window(size);
	for (size_t i = 0; i < size; i++)
		window[i] = float(0.5 - 0.5 * std::cos(2. * kPi * double(i) / double(size)));

	// loudness of the whole song, so quiet files behave like loud ones
	double rms = 0.;
	for (size_t i = 0; i < n; i += 7)
		rms += double(x[i]) * x[i];
	rms = std::sqrt(rms / double(n / 7 + 1)) + 1e-6;
	const float gain = float(1. / (rms * double(size) * 0.02));

	Fft fft(size);
	std::vector<cpx> buf(size);
	std::vector<std::vector<float>> env(count, std::vector<float>(nb));
	// two real frames per complex FFT
	for (size_t k = 0; k < count; k += 2) {
		if (cancel && cancel->load())
			return {};
		for (size_t i = 0; i < size; i++) {
			const long a = long(k * hop + i) - long(size / 2);
			const long b = a + long(hop);
			const float va = a >= 0 && a < long(n) ? x[a] : 0.f;
			const float vb = b >= 0 && b < long(n) ? x[b] : 0.f;
			buf[i] = cpx(va * window[i], vb * window[i]);
		}
		fft.run(buf.data());
		for (size_t j = 0; j < nb; j++) {
			float ea = 0.f, eb = 0.f;
			for (int bin = bands[j].first; bin < bands[j].second; bin++) {
				const cpx p = buf[size_t(bin)];
				const cpx q = std::conj(buf[size - size_t(bin)]);
				ea += std::norm(p + q) * 0.25f;
				eb += std::norm(p - q) * 0.25f;
			}
			env[k][j] = std::log1p(std::sqrt(ea) * gain * 10.f);
			if (k + 1 < count)
				env[k + 1][j] = std::log1p(std::sqrt(eb) * gain * 10.f);
		}
		if (progress && (k & 1023) == 0)
			progress(double(k) / double(count) * 0.9);
	}

	// rise of every band against two frames back; the neighbouring bands are
	// looked at too so a slide or vibrato is not taken for a new sound
	const size_t lag = 2;
	std::vector<float> flux(count, 0.f), fluxLow(count, 0.f);
	for (size_t k = lag; k < count; k++) {
		const auto& now = env[k];
		const auto& old = env[k - lag];
		float s = 0.f, sl = 0.f;
		for (size_t j = 0; j < nb; j++) {
			float ref = old[j];
			if (j > 0)
				ref = std::max(ref, old[j - 1] * 0.96f);
			if (j + 1 < nb)
				ref = std::max(ref, old[j + 1] * 0.96f);
			const float d = now[j] - ref;
			if (d > 0.f)
				s += d;
			if (j < lowBands && now[j] > old[j])
				sl += now[j] - old[j];
		}
		flux[k] = s / float(nb);
		fluxLow[k] = sl / float(lowBands);
	}

	std::vector<double> acc(count + 1, 0.);
	for (size_t k = 0; k < count; k++)
		acc[k + 1] = acc[k] + flux[k];
	const double overall = acc[count] / double(count);
	const long wide = 20; // 100 ms to each side
	const long near = 5;  // two onsets are at least 25 ms apart
	for (long k = long(lag); k < long(count); k++) {
		const float v = flux[size_t(k)];
		bool top = true;
		for (long j = std::max(0L, k - near); top && j <= std::min(long(count) - 1, k + near); j++)
			if (flux[size_t(j)] > v || (flux[size_t(j)] == v && j < k))
				top = false;
		if (!top)
			continue;
		const long a = std::max(0L, k - wide), b = std::min(long(count), k + wide + 1);
		const double mean = (acc[size_t(b)] - acc[size_t(a)]) / double(b - a);
		if (v < mean * 1.35 + overall * 0.25 + 0.004)
			continue;
		Onset o;
		// the rise between two frames peaks half the lag before the later one
		const double rough = (double(k) - double(lag) * 0.5) * frameSec;
		o.time = RefineOnset(x, n, rate, rough);
		if (o.time < 0.)
			o.time = 0.;
		o.strength = float(v - mean);
		float lowPeak = 0.f;
		for (long j = std::max(0L, k - 2); j <= std::min(long(count) - 1, k + 3); j++)
			lowPeak = std::max(lowPeak, fluxLow[size_t(j)]);
		o.low = lowPeak;
		out.push_back(o);
	}
	if (progress)
		progress(1.);
	return out;
}

// ------------------------------------------------------------------ tempo

namespace {
struct Weighted
{
	double t;
	double w;	// capped weight for the grid
	double low; // low end, 1 = the average
	double s;	// strength, 1 = the median
};

// Loud onsets matter more, but one crash must not outweigh a whole bar
std::vector<Weighted>
Prepare(const std::vector<Onset>& onsets, double from, double to)
{
	std::vector<Weighted> v;
	std::vector<float> s;
	double low = 1e-9;
	for (const auto& o : onsets)
		if (o.time >= from && o.time < to) {
			v.push_back({ o.time, 0., o.low, o.strength });
			s.push_back(o.strength);
			low += o.low;
		}
	if (s.empty())
		return v;
	std::nth_element(s.begin(), s.begin() + long(s.size() / 2), s.end());
	const double med = std::max(1e-6, double(s[s.size() / 2]));
	for (auto& o : v) {
		o.s /= med;
		o.w = std::sqrt(std::min(o.s, 4.));
		o.low *= double(v.size()) / low;
	}
	return v;
}

std::complex<double>
Coherence(const std::vector<Weighted>& v, double freq, double center)
{
	double re = 0., im = 0.;
	for (const auto& o : v) {
		const double a = 2. * kPi * freq * (o.t - center);
		re += o.w * std::cos(a);
		im += o.w * std::sin(a);
	}
	return { re, im };
}

struct GridFit
{
	double score; // weight of the onsets close to the grid, chance taken off
	double share; // the same as a share of everything, 0..1
};

// How well the onsets sit on lines `step` seconds apart, one of them at `at`
GridFit
FitGrid(const std::vector<Weighted>& v, double step, double at, double width)
{
	double hit = 0., all = 0.;
	for (const auto& o : v) {
		double p = (o.t - at) / step;
		p = std::abs(p - std::round(p)) * step;
		all += o.w;
		if (p < width) {
			const double q = p / width;
			hit += o.w * (1. - q * q);
		}
	}
	// mean of 1-q^2 over a random position
	const double chance = std::min(1., (2. / 3.) * 2. * width / step);
	const double share = all > 0. ? hit / all : 0.;
	return { hit - all * chance, std::max(0., (share - chance) / (1. - chance)) };
}

double
WrapTo(double x, double period)
{
	x = std::fmod(x, period);
	return x < 0. ? x + period : x;
}

// Weighted least squares of the onsets near the grid; moves period and phase
void
Regress(const std::vector<Weighted>& v, double& step, double& at, double width)
{
	double sw = 0., sk = 0., st = 0., skk = 0., skt = 0.;
	for (const auto& o : v) {
		const double k = std::round((o.t - at) / step);
		const double e = std::abs(o.t - at - k * step);
		if (e > width)
			continue;
		const double w = o.w * (1. - (e / width) * (e / width));
		sw += w;
		sk += w * k;
		st += w * o.t;
		skk += w * k * k;
		skt += w * k * o.t;
	}
	const double det = sw * skk - sk * sk;
	if (sw <= 0. || det <= 1e-9 * std::max(1., sw * skk))
		return;
	const double s = (sw * skt - sk * st) / det;
	if (std::abs(s - step) > step * 0.01)
		return;
	step = s;
	at = (st - s * sk) / sw;
}

// Which of the 16th lines is the beat. The weights come from a fit over 304
// charts with a known beat (94% right): how much of the sound falls on it, how
// much of the loud sound, whether the song starts on it, and how many of the
// sounds on it are led in by a 16th.
double
PickBeat(const std::vector<Weighted>& v, double sixteenth, double at)
{
	double soft[4] = {}, loud[4] = {}, lead[4] = {}, first[4] = {};
	double sumSoft = 1e-9, sumLoud = 1e-9, sumLead = 1e-9;
	const double width = std::min(0.02, sixteenth * 0.3);
	long last = -1000;
	bool any = false;
	for (const auto& o : v) {
		const long k = std::lround((o.t - at) / sixteenth);
		if (std::abs(o.t - at - double(k) * sixteenth) > width)
			continue;
		const int i = int(((k % 4) + 4) % 4);
		soft[i] += o.w;
		sumSoft += o.w;
		loud[i] += o.s * o.s;
		sumLoud += o.s * o.s;
		if (k == last + 1) {
			lead[i] += 1.;
			sumLead += 1.;
		}
		if (!any)
			first[i] = 1.;
		any = true;
		last = k;
	}
	int best = 0;
	double bestScore = -1e9;
	for (int i = 0; i < 4; i++) {
		const double score = 11.8 * soft[i] / sumSoft + 3.9 * loud[i] / sumLoud +
							 1.9 * first[i] + 12.3 * lead[i] / sumLead;
		if (score > bestScore) {
			bestScore = score;
			best = i;
		}
	}
	return at + best * sixteenth;
}

// Which beat of four starts the measure
double
PickDownbeat(const std::vector<Weighted>& v, double beat, double at)
{
	double loud[4] = {}, top[4] = {}, low[4] = {}, first[4] = {};
	double sumLoud = 1e-9, sumTop = 1e-9, sumLow = 1e-9;
	std::vector<double> s;
	for (const auto& o : v)
		s.push_back(o.s);
	const size_t cut = s.size() - 1 - s.size() / 100;
	std::nth_element(s.begin(), s.begin() + long(cut), s.end());
	bool any = false;
	for (const auto& o : v) {
		const long k = std::lround((o.t - at) / beat);
		if (std::abs(o.t - at - double(k) * beat) > 0.02)
			continue;
		const int i = int(((k % 4) + 4) % 4);
		loud[i] += o.s * o.s;
		sumLoud += o.s * o.s;
		low[i] += o.low;
		sumLow += o.low;
		if (o.s >= s[cut]) {
			top[i] += 1.;
			sumTop += 1.;
		}
		if (!any)
			first[i] = 1.;
		any = true;
	}
	int best = 0;
	double bestScore = -1e9;
	for (int i = 0; i < 4; i++) {
		const double score = loud[i] / sumLoud + 0.5 * top[i] / sumTop +
							 0.5 * low[i] / sumLow + 0.3 * first[i];
		if (score > bestScore) {
			bestScore = score;
			best = i;
		}
	}
	return at + best * beat;
}

constexpr double kTripletBeat = 1.2;
constexpr double kTriplet = 0.95;

struct Candidate
{
	double bpm, beat, score, fitness;
};

Candidate
Evaluate(const std::vector<Weighted>& v, double bpm, double center, bool keepBpm)
{
	double step = 15. / bpm; // a 16th
	const auto c = Coherence(v, 1. / step, center);
	double at = center + std::arg(c) / (2. * kPi) * step;
	const double w0 = std::min(0.024, step * 0.3);
	for (const double width : { w0, w0 * 0.6, 0.008, 0.006 }) {
		double s = step, a = at;
		Regress(v, s, a, std::min(width, w0));
		if (keepBpm) {
			// only the phase may move: put the line through the middle
			const double k = std::round((center - a) / s);
			at = a + k * s;
		} else {
			step = s;
			at = a;
		}
	}
	const double width = std::min(0.012, step * 0.25);
	const auto g16 = FitGrid(v, step, at, width);
	const double beat = PickBeat(v, step, at);
	const auto g8 = FitGrid(v, step * 2., beat, width);
	const auto g4 = FitGrid(v, step * 4., beat, width);
	Candidate r;
	r.bpm = 15. / step;
	r.beat = beat;
	r.score = g16.share + 0.6 * g8.share + 0.6 * g4.share;
	r.fitness = g16.share;

	// Shuffled songs and triplets: the sounds sit on thirds of a beat. Without
	// this their tempo would come out 3/4 or 3/2 of the real one.
	double third = 20. / r.bpm;
	const auto c3 = Coherence(v, 1. / third, center);
	double at3 = center + std::arg(c3) / (2. * kPi) * third;
	for (const double w : { 0.02, 0.012, 0.008 }) {
		double s = third, a = at3;
		Regress(v, s, a, w);
		at3 = a + std::round((center - a) / s) * s;
	}
	const auto g12 = FitGrid(v, third, at3, width);
	double best4 = -1., beat3 = at3;
	for (int i = 0; i < 3; i++) {
		const double b = at3 + i * third;
		const double f = FitGrid(v, third * 3., b, width).share;
		if (f > best4) {
			best4 = f;
			beat3 = b;
		}
	}
	const double score3 = (g12.share + kTripletBeat * best4) * kTriplet;
	if (score3 > r.score) {
		r.score = score3;
		r.fitness = g12.share;
		r.beat = beat3;
	}
	return r;
}
} // namespace

TempoResult
FitBeat(const std::vector<Onset>& onsets, double from, double to, double bpm)
{
	const auto v = Prepare(onsets, from, to);
	if (v.size() < 4 || bpm <= 0.)
		return { bpm, 0., 0., 0. };
	const auto c = Evaluate(v, bpm, (v.front().t + v.back().t) / 2., true);
	return { bpm,
			 WrapTo(c.beat, 60. / bpm),
			 WrapTo(PickDownbeat(v, 60. / bpm, c.beat), 240. / bpm),
			 c.fitness };
}

std::vector<TempoResult>
FindTempo(const std::vector<Onset>& onsets,
		  double from,
		  double to,
		  const TempoOptions& opt)
{
	const auto v = Prepare(onsets, from, to);
	if (v.size() < 8)
		return {};
	const double span = v.back().t - v.front().t;
	const double center = (v.front().t + v.back().t) / 2.;
	if (span < 1.)
		return {};

	// Every tempo at once: spectrum of the onsets as impulses. The score of a
	// tempo is how much its beats, 8ths and 16ths stand out together.
	const double srate = 100.;
	size_t size = 1024;
	while (double(size) < span * srate * 6.)
		size <<= 1;
	std::vector<cpx> buf(size);
	for (const auto& o : v) {
		const double p = (o.t - v.front().t) * srate;
		const size_t i = size_t(p);
		const float f = float(p - double(i));
		buf[i % size] += cpx(float(o.w) * (1.f - f), 0.f);
		buf[(i + 1) % size] += cpx(float(o.w) * f, 0.f);
	}
	Fft fft(size);
	fft.run(buf.data());
	auto mag = [&](double freq) {
		const double p = freq / srate * double(size);
		const size_t i = size_t(p);
		if (i + 1 >= size / 2)
			return 0.;
		const double f = p - double(i);
		return std::abs(buf[i]) * (1. - f) + std::abs(buf[i + 1]) * f;
	};
	double total = 0.;
	for (const auto& o : v)
		total += o.w;

	const double df = srate / double(size) * 60.; // bpm per bin
	std::vector<std::pair<double, double>> curve;  // bpm, score
	const double stepBpm = df * 0.25;
	for (double bpm = opt.minBpm * 0.99; bpm <= opt.maxBpm * 1.01; bpm += stepBpm) {
		const double f = bpm / 60.;
		curve.push_back(
		  { bpm, (mag(f) + mag(2. * f) + mag(4. * f)) / total });
	}
	std::vector<std::pair<double, double>> peaks;
	for (size_t i = 1; i + 1 < curve.size(); i++)
		if (curve[i].second >= curve[i - 1].second &&
			curve[i].second > curve[i + 1].second)
			peaks.push_back({ curve[i].second, curve[i].first });
	std::sort(peaks.rbegin(), peaks.rend());
	if (peaks.size() > 60)
		peaks.resize(60);

	std::vector<Candidate> cand;
	for (const auto& p : peaks) {
		auto c = Evaluate(v, p.second, center, false);
		if (c.bpm < opt.minBpm - 0.5 || c.bpm > opt.maxBpm + 0.5)
			continue;
		// Songs are nearly always made at a round tempo. Take the round one
		// when over the whole song it drifts less than can be measured.
		for (const double unit : { 1., 0.5, 0.25, 0.1, 0.05, 0.01 }) {
			const double r = std::round(c.bpm / unit) * unit;
			if (r <= 0.)
				continue;
			const double drift = span * std::abs(r - c.bpm) / c.bpm;
			if (drift > (unit >= 1. ? 0.012 : unit >= 0.25 ? 0.008 : 0.004))
				continue;
			const auto e = Evaluate(v, r, center, true);
			if (e.score >= c.score * (unit >= 1. ? 0.96 : 0.98)) {
				c = e;
				c.bpm = r;
				// 3/4 of a whole tempo often fits nearly as well, but is
				// rarely a whole number itself
				if (unit >= 1.)
					c.score *= 1.1;
				break;
			}
		}
		bool dup = false;
		for (auto& o : cand)
			if (std::abs(o.bpm - c.bpm) < 0.15) {
				dup = true;
				if (c.score > o.score)
					o = c;
				break;
			}
		if (!dup)
			cand.push_back(c);
	}
	std::sort(cand.begin(), cand.end(), [](const auto& a, const auto& b) {
		return a.score > b.score;
	});
	std::vector<TempoResult> out;
	for (const auto& c : cand) {
		if (int(out.size()) >= opt.maxResults)
			break;
		if (!out.empty() && c.score < cand.front().score * 0.25)
			break;
		out.push_back({ c.bpm,
						WrapTo(c.beat, 60. / c.bpm),
						WrapTo(PickDownbeat(v, 60. / c.bpm, c.beat), 240. / c.bpm),
						c.fitness });
	}
	return out;
}
