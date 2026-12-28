// Onset detection and tempo finding. Plain C++, no Qt.
#pragma once
#include <atomic>
#include <cstddef>
#include <functional>
#include <vector>

struct Onset
{
	double time = 0.;	// seconds, where the sound starts
	float strength = 0; // how much louder than what came just before it
	float low = 0;		// the same for the low end only (kicks)
};

struct TempoResult
{
	double bpm = 0.;
	// time of a beat, 0 <= beat < 60 / bpm
	double beat = 0.;
	// time of the first beat of a measure, 0 <= downbeat < 240 / bpm. A guess:
	// right for about two songs out of three, the beat itself for 14 of 15
	double downbeat = 0.;
	// 0..1, share of the sounds that fall on the 16th grid of this tempo,
	// with what a random grid would catch taken off
	double fitness = 0.;
};

using TempoProgress = std::function<void(double)>;

std::vector<Onset>
FindOnsets(const float* mono,
		   size_t frames,
		   int rate,
		   const TempoProgress& progress = {},
		   const std::atomic<bool>* cancel = nullptr);

struct TempoOptions
{
	double minBpm = 89.;
	double maxBpm = 205.;
	int maxResults = 8;
};

// Best tempo first. Onsets outside [from, to) are left out, so a song with
// tempo changes can be done one part at a time.
std::vector<TempoResult>
FindTempo(const std::vector<Onset>& onsets,
		  double from,
		  double to,
		  const TempoOptions& opt = {});

// Best beat position for a tempo that is already known
TempoResult
FitBeat(const std::vector<Onset>& onsets, double from, double to, double bpm);
