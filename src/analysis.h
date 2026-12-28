// What the editor works out about a song once: waveform and onsets.
#pragma once
#include "audiofile.h"
#include "tempo.h"
#include <array>
#include <cstdint>
#include <vector>

struct WavePoint
{
	uint8_t low = 0, mid = 0, high = 0;
};

struct Waveform
{
	static constexpr int kBase = 64; // samples per point on the finest level
	int rate = 44100;
	// every level has half the points of the one before it
	std::vector<std::vector<WavePoint>> levels;

	// loudest point between two times
	WavePoint peak(double from, double to) const;
	bool empty() const { return levels.empty(); }
};

struct Analysis
{
	double seconds = 0.;
	Waveform wave;
	std::vector<Onset> onsets;
};

Waveform
BuildWaveform(const AudioData& a);
