#include "patterns.h"
#include <algorithm>
#include <cmath>

// One wave of "Fire Storm" (O2Jam, level 76, measures 14 to 17) in 96ths of its
// length, from the lane it starts in to the lane at its crest: the hold on the
// way there and the hold on the way back. At the crest both are one.
constexpr int kPoints = 7;
constexpr double kThere[kPoints] = { 0, 2, 5, 8, 11, 17, 25 };
constexpr double kThereEnd[kPoints] = { 3, 7, 13, 19, 26, 35, 48 };
constexpr double kBack[kPoints] = { 88, 86, 81, 76, 70, 64, 48 };
constexpr double kBackEnd[kPoints] = { 92, 90, 87, 85, 82, 78, 72 };

// The single sweep in measure 27 of the same chart, in rows
constexpr double kSweepRows = 32;
constexpr double kSweep[kPoints] = { 0, 2, 4, 5, 7, 8, 10 };
constexpr double kSweepEnd[kPoints] = { 3, 6, 10, 13, 17, 24, 32 };

// u: 0 where the wave starts, 1 at the crest
static double
At(const double (&c)[kPoints], double u)
{
	const double k = std::clamp(u, 0., 1.) * (kPoints - 1);
	const int i = std::min(int(k), kPoints - 2);
	return c[i] + (c[i + 1] - c[i]) * (k - i);
}
static double
Curve(const double (&c)[kPoints], double u)
{
	return At(c, u) / 96.;
}

QVector<Note>
MakeWaves(const WaveStyle& style,
		  int from,
		  int rows,
		  int count,
		  const QVector<int>& lanes,
		  NoteType type)
{
	QVector<Note> out;
	const int n = int(lanes.size());
	if (n < 1 || rows < 1 || count < 1)
		return out;
	struct Span
	{
		double a, b; // in waves, from the start
	};
	std::vector<std::vector<Span>> spans(static_cast<size_t>(n));
	const bool full = style.fill >= 3;
	const double thick = style.fill <= 0 ? 0.6 : style.fill == 1 ? 1. : 1.7;
	for (int i = 0; i < n; i++) {
		auto& s = spans[size_t(i)];
		for (int w = 0; w < count; w++) {
			const bool flip = style.shape == WaveStyle::Alternate && w % 2;
			const int d = flip ? n - 1 - i : i;
			const double u = n > 1 ? double(d) / (n - 1) : 1.;
			if (style.shape == WaveStyle::Snake) {
				// the band is over the lane twice in every turn
				const double t = std::acos(1. - 2. * u) / (2. * M_PI);
				const double len = 0.125 * thick;
				s.push_back({ w + t, w + t + len });
				if (d > 0 && d < n - 1)
					s.push_back({ w + 1. - t, w + 1. - t + len });
				continue;
			}
			const double a = Curve(kThere, u), b = Curve(kBackEnd, u);
			const double there = a + (Curve(kThereEnd, u) - a) * thick;
			const double back = b - (b - Curve(kBack, u)) * thick;
			if (d == n - 1 || full || back - there < 0.08)
				s.push_back({ w + a, w + b });
			else {
				s.push_back({ w + a, w + there });
				s.push_back({ w + back, w + b });
			}
		}
	}
	const int last = from + rows * count;
	// between two holds of a lane there is a little room, also in short waves
	const int gap = std::max(1, rows / 24);
	for (int i = 0; i < n; i++) {
		auto& s = spans[size_t(i)];
		for (size_t k = 0; k < s.size(); k++) {
			Note note;
			note.col = quint8(lanes[i]);
			note.row = from + int(std::lround(s[k].a * rows));
			int end = std::max(from + int(std::lround(s[k].b * rows)), note.row + 2);
			const int next = k + 1 < s.size() ? from + int(std::lround(s[k + 1].a * rows)) : last;
			if (style.shape == WaveStyle::Snake && full)
				end = next;
			end = std::min(end, k + 1 < s.size() || full ? next - gap : last);
			note.type = end > note.row ? type : NoteType::Tap;
			note.end = std::max(end, note.row);
			if (note.row < last)
				out.push_back(note);
		}
	}
	std::sort(out.begin(), out.end());
	return out;
}

SweepSize
StretchSweep(SweepSize s, double by, bool holdsOnly)
{
	const double was = s.rows;
	if (holdsOnly) {
		// the last note must stay a hold
		const double top = kSweep[kPoints - 1] / kSweepRows * s.steps;
		s.rows = std::max(top + 4., was + by);
	} else {
		s.rows = std::max(8., was + by);
		s.steps *= s.rows / was;
	}
	return s;
}

QVector<Note>
MakeSweep(const SweepSize& size, int fill, int from, const QVector<int>& lanes, NoteType type)
{
	QVector<Note> out;
	const int n = int(lanes.size());
	const double k = size.steps / kSweepRows;
	const double top = kSweep[kPoints - 1] * k;
	const double thick = fill <= 0 ? 0.6 : fill == 1 ? 1. : 1.7;
	const double longest = kSweepEnd[kPoints - 1] - kSweep[kPoints - 1];
	for (int i = 0; i < n; i++) {
		const double u = n > 1 ? double(i) / (n - 1) : 1.;
		const double a = At(kSweep, u);
		// the last hold ends where the sweep ends, the others in proportion
		const double len = (At(kSweepEnd, u) - a) / longest * (size.rows - top);
		const double end = fill >= 3 ? size.rows : std::min(size.rows, a * k + len * thick);
		Note note;
		note.col = quint8(lanes[i]);
		note.type = type;
		note.row = from + int(std::lround(a * k));
		note.end = std::max(note.row + 2, from + int(std::lround(end)));
		out.push_back(note);
	}
	std::sort(out.begin(), out.end());
	return out;
}
