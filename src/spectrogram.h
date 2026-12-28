// What frequencies sound when: the picture behind the notes.
#pragma once
#include "audiofile.h"
#include <atomic>
#include <cstdint>
#include <vector>

struct Spectrogram
{
	static constexpr int kBins = 192; // evenly spaced by pitch
	static constexpr double kLow = 40., kHigh = 16000.;

	double fps = 0.; // columns per second, one in the middle of its moment
	double seconds = 0.;
	// kBins values per column, 0 silent to 255 loud; every level has half the
	// columns of the one before it and keeps the louder of each two
	std::vector<std::vector<uint8_t>> levels;

	// The two columns around a time for a picture with `span` seconds per
	// pixel, and how far it is from a to b in 1/256
	int at(double time, double span, const uint8_t*& a, const uint8_t*& b) const;
	static double binOf(double freq);
	static double freqOf(double bin);
};

// false when it was cancelled
bool
BuildSpectrogram(const AudioData& audio, Spectrogram& out, const std::atomic<bool>* cancel = nullptr);
