// Plays the song through SDL3 and mixes the note and beat ticks into the same
// stream, so what is heard is exact whatever the picture is doing.
#pragma once
#include "audiofile.h"
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct SDL_AudioStream;

class Player
{
  public:
	Player();
	~Player();
	Player(const Player&) = delete;
	Player& operator=(const Player&) = delete;

	bool open(std::string& error);
	bool isOpen() const { return stream_ != nullptr; }

	void setSong(std::shared_ptr<const AudioData> song);
	// sorted times in seconds
	void setNoteTicks(std::vector<double> t);
	void setBeatTicks(std::vector<double> t, std::vector<double> measures);

	void play(double from);
	void pause();
	bool playing() const { return playing_; }
	// what comes out of the speakers now
	double position();

	void setRate(double r); // 0.1 .. 3, the pitch goes with it
	double rate() const { return rate_; }
	void setVolumes(double music, double ticks);
	void setNoteTick(bool on);
	void setBeatTick(bool on);
	// time the sound needs to get out, on top of the buffer that is known
	void setExtraLatency(double sec) { extraLatency_ = sec; }

	// the mixer itself; public for the tests, which run without a device
	void mix(float* out, int frames);
	static constexpr int kOutRate = 48000;

  private:
	struct Voice
	{
		const std::vector<float>* s;
		size_t at;
		float vol;
		int delay;
	};
	static void
	callback(void* user, SDL_AudioStream* stream, int additional, int total);
	void seekTicks();

	SDL_AudioStream* stream_ = nullptr;
	std::mutex m_;
	std::shared_ptr<const AudioData> song_;
	std::vector<double> noteTicks_, beatTicks_, measureTicks_;
	size_t noteAt_ = 0, beatAt_ = 0, measureAt_ = 0;
	std::vector<Voice> voices_;
	std::vector<float> clickNote_, clickBeat_, clickMeasure_;
	std::vector<float> mixBuf_;
	double pos_ = 0.; // seconds, of the next frame to mix
	double rate_ = 1.;
	double music_ = 0.7, tick_ = 0.7;
	bool noteOn_ = false, beatOn_ = false;
	bool playing_ = false;
	double extraLatency_ = 0.;
	int bufferFrames_ = 512;
	// clock: position of the last chunk's start and when it was handed over
	double chunkPos_ = 0.;
	std::chrono::steady_clock::time_point chunkTime_;
	double shown_ = 0.;
	std::chrono::steady_clock::time_point shownTime_;
	bool shownValid_ = false;
};
