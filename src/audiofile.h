// Audio file decoding. Plain C++, no Qt, so the command line tools can use it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct AudioData
{
	int rate = 44100;
	// interleaved stereo; mono files are doubled on load
	std::vector<int16_t> pcm;
	size_t frames() const { return pcm.size() / 2; }
	double seconds() const { return rate > 0 ? double(frames()) / rate : 0.; }
	bool empty() const { return pcm.empty(); }
	std::vector<float> mono() const;
};

// Decodes mp3, ogg (vorbis) and wav: the three formats the game reads. The
// time of every sample is the same as in the game, encoder padding included,
// because a chart synced against anything else would be off in the game.
bool
LoadAudioFile(const std::string& path, AudioData& out, std::string& error);

// The same for a file in memory. ext: "mp3", "ogg" or "wav"
bool
DecodeAudio(std::vector<unsigned char> file, const std::string& ext, AudioData& out, std::string& error);

// Ogg vorbis with every sample at the time it has in `a`
bool
EncodeOgg(const AudioData& a, float quality, std::vector<unsigned char>& out);

// true when the extension is one the game can play
bool
GameReadsAudio(const std::string& path);
