// Patterns drawn in one stroke
#pragma once
#include "simfile.h"

// Waves of holds that sweep over the lanes and back
struct WaveStyle
{
	enum Shape
	{
		Alternate, // ( ) ( ), as in Fire Storm
		OneSide,   // ( ( ( (
		Snake,	   // a band that winds from side to side
		Sweep,	   // / once over the lanes, stretched with the mouse
	};
	Shape shape = Alternate;
	int rows = 96; // length of one wave, 0: as long as the stroke
	int fill = 1;  // 0 thin, 1 as in Fire Storm, 2 thick, 3 full
	bool operator==(const WaveStyle&) const = default;
};

// `count` waves of `rows` rows each from row `from` on. lanes: the columns they
// go over; the first wave starts and ends in the first one of them.
QVector<Note>
MakeWaves(const WaveStyle& style,
		  int from,
		  int rows,
		  int count,
		  const QVector<int>& lanes,
		  NoteType type = NoteType::Hold);

// How big a sweep is: rows from its first note to its last end, and the size
// its steps are drawn for. They differ when only the holds were stretched.
struct SweepSize
{
	double rows = 32.;
	double steps = 32.;
};

// The size after the mouse went `by` rows further
SweepSize
StretchSweep(SweepSize s, double by, bool holdsOnly);

// One sweep over the lanes, the holds get longer from lane to lane
QVector<Note>
MakeSweep(const SweepSize& size,
		  int fill,
		  int from,
		  const QVector<int>& lanes,
		  NoteType type = NoteType::Hold);
