// The spectrogram on made up sounds: right pitch, right moment.
//   spec_test                 checks
//   spec_test song.mp3 ...    how long real songs take
#include "spectrogram.h"
#include <QElapsedTimer>
#include <QString>
#include <QTextStream>
#include <algorithm>
#include <numbers>

static QTextStream out(stdout);
static int bad = 0;

static void
check(const QString& what, bool ok)
{
	out << (ok ? "ok    " : "FAIL  ") << what << '\n';
	bad += !ok;
}

static const uint8_t*
Column(const Spectrogram& s, double t)
{
	return s.levels[0].data() + size_t(std::lround(t * s.fps)) * Spectrogram::kBins;
}

int
main(int argc, char** argv)
{
	for (int i = 1; i < argc; i++) {
		AudioData a;
		std::string error;
		if (!LoadAudioFile(argv[i], a, error))
			continue;
		Spectrogram s;
		QElapsedTimer t;
		t.start();
		BuildSpectrogram(a, s);
		size_t bytes = 0;
		for (const auto& l : s.levels)
			bytes += l.size();
		out << QString("%1 s of music in %2 ms, %3 MB\n").arg(a.seconds(), 0, 'f', 1).arg(t.elapsed()).arg(double(bytes) / 1e6, 0, 'f', 1);
	}
	if (argc > 1)
		return 0;
	constexpr double kPi = std::numbers::pi;
	for (const int rate : { 22050, 44100, 48000, 96000 }) {
		out << rate << " Hz\n";
		auto make = [&](double secs, auto fn) {
			AudioData a;
			a.rate = rate;
			a.pcm.resize(size_t(secs * rate) * 2);
			for (size_t i = 0; i < a.pcm.size() / 2; i++)
				a.pcm[i * 2] = a.pcm[i * 2 + 1] = int16_t(std::clamp(fn(double(i) / rate), -1., 1.) * 32000.);
			return a;
		};
		for (const double f : { 60., 110., 440., 2000., 8000. }) {
			Spectrogram s;
			BuildSpectrogram(make(3., [&](double t) { return t >= 1. && t < 2. ? 0.5 * std::sin(2. * kPi * f * t) : 0.; }), s);
			const auto* c = Column(s, 1.5);
			// a lone tone is as bright as it gets over a few bins: their middle
			const uint8_t top = *std::max_element(c, c + Spectrogram::kBins);
			int first = 0, last = Spectrogram::kBins - 1;
			while (c[first] < top)
				first++;
			while (c[last] < top)
				last--;
			const int best = (first + last) / 2;
			check(QString("%1 Hz is at %2 Hz").arg(f).arg(Spectrogram::freqOf(best), 0, 'f', 1), std::abs(best - Spectrogram::binOf(f)) < 2.);
			// when it is half as loud as later on
			double start = 0., end = 0.;
			for (double t = 0.5; t < 2.5; t += 1. / s.fps) {
				const bool on = Column(s, t)[best] > c[best] - 64; // 6 dB
				if (on && start == 0.)
					start = t;
				if (on)
					end = t;
			}
			const double off = std::max(std::abs(start - 1.), std::abs(end - 2.)) * 1000.;
			check(QString("   starts and ends %1 ms from where it should").arg(off, 0, 'f', 1), off < (f < 300. ? 12. : 6.));
			const auto* before = Column(s, 0.9);
			check("   silence is dark", *std::max_element(before, before + Spectrogram::kBins) == 0);
		}
		Spectrogram s;
		BuildSpectrogram(make(2., [&](double t) { return std::abs(t - 1.) < 0.5 / rate ? 1. : 0.; }), s);
		int most = 0;
		double at = 0., from = 9., to = 0.;
		for (double t = 0.5; t < 1.5; t += 1. / s.fps) {
			const auto* c = Column(s, t) + Spectrogram::kBins * 3 / 4;
			const int v = *std::max_element(c, c + Spectrogram::kBins / 5);
			if (v > most) {
				most = v;
				at = t;
			}
			if (v > 0) {
				from = std::min(from, t);
				to = std::max(to, t);
			}
		}
		check(QString("a click at 1 s is at %1 s, %2 ms wide in the highs").arg(at, 0, 'f', 4).arg((to - from) * 1000., 0, 'f', 1),
			  std::abs(at - 1.) < 0.004 && to - from < 0.016);
	}
	{
		AudioData none;
		none.rate = 44100;
		none.pcm.assign(200, 0);
		Spectrogram s;
		check("a song of nothing", BuildSpectrogram(none, s) && s.levels.size() == 1);
		const uint8_t *a, *b;
		s.at(0.001, 0.01, a, b);
		std::atomic<bool> stop{ true };
		Spectrogram s2;
		check("can be cancelled", !BuildSpectrogram(none, s2, &stop));
	}
	out << (bad ? "BAD " : "all good ") << bad << '\n';
	return bad != 0;
}
