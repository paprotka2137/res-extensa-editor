#include "player.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <numbers>

using Clock = std::chrono::steady_clock;

// A short click: a decaying tone with a bit of its octave
static std::vector<float>
MakeClick(double freq, double ms, double level)
{
	const int n = int(Player::kOutRate * ms / 1000.);
	std::vector<float> v(size_t(n), 0.f);
	for (int i = 0; i < n; i++) {
		const double t = double(i) / Player::kOutRate;
		const double env = std::exp(-t * 1000. / (ms * 0.22));
		const double attack = std::min(1., t * 4000.);
		v[size_t(i)] = float(level * attack * env *
							 (std::sin(2. * std::numbers::pi * freq * t) +
							  0.4 * std::sin(4. * std::numbers::pi * freq * t)));
	}
	return v;
}

Player::Player()
  : clickNote_(MakeClick(2600., 22., 0.55))
  , clickBeat_(MakeClick(1100., 40., 0.5))
  , clickMeasure_(MakeClick(1650., 60., 0.6))
{
}

Player::~Player()
{
	if (stream_)
		SDL_DestroyAudioStream(stream_);
	stream_ = nullptr;
}

bool
Player::open(std::string& error)
{
	if (stream_)
		return true;
	SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
	SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "Music");
	SDL_SetHint(SDL_HINT_APP_NAME, "Res Extensa Editor");
	if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
		error = SDL_GetError();
		return false;
	}
	SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, kOutRate };
	stream_ = SDL_OpenAudioDeviceStream(
	  SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, &Player::callback, this);
	if (!stream_) {
		error = SDL_GetError();
		return false;
	}
	SDL_AudioSpec dev;
	int frames = 0;
	if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream_), &dev, &frames) &&
		frames > 0 && dev.freq > 0)
		bufferFrames_ = int(double(frames) * kOutRate / dev.freq);
	SDL_ResumeAudioStreamDevice(stream_);
	return true;
}

void
Player::callback(void* user, SDL_AudioStream* stream, int additional, int)
{
	auto* p = static_cast<Player*>(user);
	const int frames = additional / int(2 * sizeof(float));
	if (frames <= 0)
		return;
	p->mixBuf_.resize(size_t(frames) * 2);
	p->mix(p->mixBuf_.data(), frames);
	SDL_PutAudioStreamData(
	  stream, p->mixBuf_.data(), frames * int(2 * sizeof(float)));
}

void
Player::mix(float* out, int frames)
{
	const std::lock_guard lock(m_);
	std::fill(out, out + frames * 2, 0.f);
	if (playing_) {
		chunkPos_ = pos_;
		chunkTime_ = Clock::now();
		const double step = rate_ / kOutRate;
		if (song_ && !song_->empty()) {
			const auto& pcm = song_->pcm;
			const long n = long(song_->frames());
			const double srate = song_->rate;
			const float g = float(music_ / 32768.);
			auto at = [&](long i, int c) {
				return i >= 0 && i < n ? float(pcm[size_t(i) * 2 + size_t(c)]) : 0.f;
			};
			for (int f = 0; f < frames; f++) {
				const double p = (pos_ + f * step) * srate;
				const double fl = std::floor(p);
				const long i = long(fl);
				if (i < -2 || i > n)
					continue;
				const float t = float(p - fl);
				for (int c = 0; c < 2; c++) {
					// cubic through the four samples around
					const float a = at(i - 1, c), b = at(i, c);
					const float d = at(i + 1, c), e = at(i + 2, c);
					const float c1 = 0.5f * (d - a);
					const float c2 = a - 2.5f * b + 2.f * d - 0.5f * e;
					const float c3 = 0.5f * (e - a) + 1.5f * (b - d);
					out[f * 2 + c] = (((c3 * t + c2) * t + c1) * t + b) * g;
				}
			}
		}
		const double end = pos_ + frames * step;
		auto fire = [&](const std::vector<double>& ticks,
						size_t& next,
						const std::vector<float>& s,
						bool on) {
			double last = -1.;
			for (; next < ticks.size() && ticks[next] < end; next++) {
				if (!on || ticks[next] < pos_ || ticks[next] == last)
					continue;
				last = ticks[next];
				voices_.push_back(
				  { &s, 0, float(tick_), int((ticks[next] - pos_) / step) });
			}
		};
		fire(noteTicks_, noteAt_, clickNote_, noteOn_);
		fire(beatTicks_, beatAt_, clickBeat_, beatOn_);
		fire(measureTicks_, measureAt_, clickMeasure_, beatOn_);
		pos_ = end;
	}
	for (auto& v : voices_) {
		for (int f = v.delay; f < frames && v.at < v.s->size(); f++, v.at++) {
			const float s = (*v.s)[v.at] * v.vol;
			out[f * 2] += s;
			out[f * 2 + 1] += s;
		}
		v.delay = std::max(0, v.delay - frames);
	}
	std::erase_if(voices_, [](const Voice& v) { return v.at >= v.s->size(); });
	for (int i = 0; i < frames * 2; i++)
		out[i] = std::clamp(out[i], -1.f, 1.f);
}

void
Player::seekTicks()
{
	auto find = [&](const std::vector<double>& t) {
		return size_t(std::lower_bound(t.begin(), t.end(), pos_ - 1e-6) - t.begin());
	};
	noteAt_ = find(noteTicks_);
	beatAt_ = find(beatTicks_);
	measureAt_ = find(measureTicks_);
}

void
Player::setSong(std::shared_ptr<const AudioData> song)
{
	const std::lock_guard lock(m_);
	song_ = std::move(song);
}

void
Player::setNoteTicks(std::vector<double> t)
{
	const std::lock_guard lock(m_);
	noteTicks_ = std::move(t);
	seekTicks();
}

void
Player::setBeatTicks(std::vector<double> t, std::vector<double> measures)
{
	const std::lock_guard lock(m_);
	beatTicks_ = std::move(t);
	measureTicks_ = std::move(measures);
	seekTicks();
}

void
Player::play(double from)
{
	const std::lock_guard lock(m_);
	pos_ = from;
	chunkPos_ = from;
	chunkTime_ = Clock::now();
	shown_ = from;
	shownTime_ = chunkTime_;
	shownValid_ = true;
	voices_.clear();
	seekTicks();
	playing_ = true;
}

void
Player::pause()
{
	const std::lock_guard lock(m_);
	playing_ = false;
	voices_.clear();
}

double
Player::position()
{
	const std::lock_guard lock(m_);
	const auto now = Clock::now();
	if (!playing_)
		return shown_;
	// The chunk handed over last starts to sound after the one before it.
	const double latency = double(bufferFrames_) / kOutRate + extraLatency_;
	const double since = std::chrono::duration<double>(now - chunkTime_).count();
	const double raw = chunkPos_ + (std::min(since, 0.25) - latency) * rate_;
	const double dt = std::chrono::duration<double>(now - shownTime_).count();
	const double guess = shown_ + dt * rate_;
	const double err = raw - guess;
	// Follow the wall clock and lean slowly towards the sound card's, so the
	// notes scroll smoothly even though chunks come at uneven moments.
	double next = std::abs(err) > 0.08 * std::max(1., rate_)
					? raw
					: guess + err * std::min(1., dt * 4.);
	next = std::max(next, shown_); // never backwards
	shown_ = next;
	shownTime_ = now;
	return shown_;
}

void
Player::setRate(double r)
{
	const std::lock_guard lock(m_);
	rate_ = std::clamp(r, 0.1, 3.);
}

void
Player::setVolumes(double music, double ticks)
{
	const std::lock_guard lock(m_);
	music_ = music;
	tick_ = ticks;
}

void
Player::setNoteTick(bool on)
{
	const std::lock_guard lock(m_);
	noteOn_ = on;
}

void
Player::setBeatTick(bool on)
{
	const std::lock_guard lock(m_);
	beatOn_ = on;
}
