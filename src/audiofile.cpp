#include "audiofile.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

#include <mad.h>
#include <vorbis/vorbisenc.h>
#include <vorbis/vorbisfile.h>

static std::string
LowerExt(const std::string& path)
{
	auto dot = path.find_last_of('.');
	if (dot == std::string::npos)
		return "";
	std::string e = path.substr(dot + 1);
	for (auto& c : e)
		c = char(std::tolower((unsigned char)c));
	return e;
}

bool
GameReadsAudio(const std::string& path)
{
	const auto e = LowerExt(path);
	return e == "mp3" || e == "ogg" || e == "wav";
}

std::vector<float>
AudioData::mono() const
{
	std::vector<float> m(frames());
	for (size_t i = 0; i < m.size(); i++)
		m[i] = (float(pcm[i * 2]) + float(pcm[i * 2 + 1])) * (0.5f / 32768.f);
	return m;
}

static bool
ReadWhole(const std::string& path, std::vector<unsigned char>& buf)
{
#ifdef _WIN32
	FILE* f = _wfopen(std::filesystem::u8path(path).c_str(), L"rb");
#else
	FILE* f = fopen(path.c_str(), "rb");
#endif
	if (!f)
		return false;
	fseek(f, 0, SEEK_END);
	const long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n < 0) {
		fclose(f);
		return false;
	}
	buf.resize(size_t(n));
	const size_t got = n > 0 ? fread(buf.data(), 1, buf.size(), f) : 0;
	fclose(f);
	return got == buf.size();
}

static int16_t
Clip16(double v)
{
	return int16_t(std::clamp(std::lround(v), -32768L, 32767L));
}

// ---------------------------------------------------------------- mp3

// "Xing" (1), "Info" (2) or neither (0) in the ancillary data of a frame
static int
XingKind(mad_bitptr ptr, unsigned bitlen)
{
	if (bitlen < 64)
		return 0;
	const unsigned long magic = mad_bit_read(&ptr, 32);
	if (magic == (('X' << 24) | ('i' << 16) | ('n' << 8) | 'g'))
		return 1;
	if (magic == (('I' << 24) | ('n' << 16) | ('f' << 8) | 'o'))
		return 2;
	return 0;
}

static size_t
Id3v2Size(const unsigned char* p, size_t n)
{
	if (n < 10 || memcmp(p, "ID3", 3) != 0)
		return 0;
	size_t s = ((p[6] & 0x7f) << 21) | ((p[7] & 0x7f) << 14) |
			   ((p[8] & 0x7f) << 7) | (p[9] & 0x7f);
	s += 10;
	if (p[5] & 0x10)
		s += 10;
	return s;
}

static bool
LoadMp3(std::vector<unsigned char>& buf, AudioData& out, std::string& error)
{
	size_t start = 0;
	while (start < buf.size()) {
		const size_t s = Id3v2Size(buf.data() + start, buf.size() - start);
		if (!s)
			break;
		start += s;
	}
	if (start >= buf.size()) {
		error = "no audio data";
		return false;
	}
	buf.insert(buf.end(), MAD_BUFFER_GUARD, 0);

	mad_stream stream;
	mad_frame frame;
	mad_synth synth;
	mad_stream_init(&stream);
	mad_frame_init(&frame);
	mad_synth_init(&synth);
	mad_stream_buffer(&stream, buf.data() + start, buf.size() - start);

	bool first = true;
	int rate = 0;
	out.pcm.clear();
	for (;;) {
		int ret = mad_frame_decode(&frame, &stream);
		if (ret == -1) {
			if (stream.error == MAD_ERROR_BUFLEN ||
				stream.error == MAD_ERROR_BUFPTR)
				break;
			if (stream.error == MAD_ERROR_LOSTSYNC) {
				const size_t tag =
				  Id3v2Size(stream.this_frame,
							size_t(stream.bufend - stream.this_frame));
				if (tag)
					mad_stream_skip(&stream, tag);
				continue;
			}
			// the game plays a frame whose data can't be read as silence
			if (stream.error == MAD_ERROR_BADDATAPTR)
				ret = 0;
			else if (MAD_RECOVERABLE(stream.error)) {
				if (stream.error == MAD_ERROR_BADCRC) {
					mad_frame_mute(&frame);
					mad_synth_mute(&synth);
				}
				continue;
			} else
				break;
		}
		if (first) {
			// Same as the game: a "Xing" header frame is skipped, an "Info"
			// one is played as a frame of silence.
			if (XingKind(stream.anc_ptr, stream.anc_bitlen) == 1)
				continue;
			first = false;
			rate = int(frame.header.samplerate);
		}
		mad_synth_frame(&synth, &frame);
		const auto& pcm = synth.pcm;
		const auto* l = pcm.samples[0];
		const auto* r = pcm.channels > 1 ? pcm.samples[1] : pcm.samples[0];
		for (unsigned i = 0; i < pcm.length; i++) {
			out.pcm.push_back(Clip16(l[i] * (32767. / MAD_F_ONE)));
			out.pcm.push_back(Clip16(r[i] * (32767. / MAD_F_ONE)));
		}
	}
	mad_synth_finish(&synth);
	mad_frame_finish(&frame);
	mad_stream_finish(&stream);
	if (out.pcm.empty() || rate <= 0) {
		error = "no mp3 frames found";
		return false;
	}
	out.rate = rate;
	return true;
}

// ---------------------------------------------------------------- ogg

struct MemFile
{
	const unsigned char* p;
	size_t n;
	size_t pos;
};

static size_t
MemRead(void* dst, size_t size, size_t count, void* src)
{
	auto* m = static_cast<MemFile*>(src);
	const size_t want = std::min(size * count, m->n - m->pos);
	memcpy(dst, m->p + m->pos, want);
	m->pos += want;
	return size ? want / size : 0;
}

static int
MemSeek(void* src, ogg_int64_t off, int whence)
{
	auto* m = static_cast<MemFile*>(src);
	ogg_int64_t base =
	  whence == SEEK_SET ? 0 : whence == SEEK_CUR ? ogg_int64_t(m->pos)
												  : ogg_int64_t(m->n);
	base += off;
	if (base < 0 || base > ogg_int64_t(m->n))
		return -1;
	m->pos = size_t(base);
	return 0;
}

static long
MemTell(void* src)
{
	return long(static_cast<MemFile*>(src)->pos);
}

static bool
LoadOgg(std::vector<unsigned char>& buf, AudioData& out, std::string& error)
{
	MemFile mem{ buf.data(), buf.size(), 0 };
	ov_callbacks cb{ MemRead, MemSeek, nullptr, MemTell };
	OggVorbis_File vf;
	if (ov_open_callbacks(&mem, &vf, nullptr, 0, cb) != 0) {
		error = "not an ogg vorbis file";
		return false;
	}
	const vorbis_info* vi = ov_info(&vf, -1);
	out.rate = int(vi->rate);
	out.pcm.clear();
	const ogg_int64_t total = ov_pcm_total(&vf, -1);
	if (total > 0)
		out.pcm.reserve(size_t(total) * 2);
	for (;;) {
		float** ch = nullptr;
		int section = 0;
		const long n = ov_read_float(&vf, &ch, 4096, &section);
		if (n == OV_HOLE)
			continue;
		if (n <= 0)
			break;
		const int channels = ov_info(&vf, -1)->channels;
		for (long i = 0; i < n; i++) {
			out.pcm.push_back(Clip16(ch[0][i] * 32767.));
			out.pcm.push_back(Clip16(ch[channels > 1 ? 1 : 0][i] * 32767.));
		}
	}
	ov_clear(&vf);
	if (out.pcm.empty()) {
		error = "the ogg file has no sound";
		return false;
	}
	return true;
}

// ---------------------------------------------------------------- wav

static uint32_t
U32(const unsigned char* p)
{
	return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 |
		   uint32_t(p[3]) << 24;
}

static uint16_t
U16(const unsigned char* p)
{
	return uint16_t(p[0] | p[1] << 8);
}

static bool
LoadWav(std::vector<unsigned char>& buf, AudioData& out, std::string& error)
{
	if (buf.size() < 44 ||
		memcmp(buf.data(), "RIFF", 4) != 0 ||
		memcmp(buf.data() + 8, "WAVE", 4) != 0) {
		error = "not a wav file";
		return false;
	}
	int fmt = 0, channels = 0, bits = 0;
	size_t dataPos = 0, dataLen = 0;
	for (size_t p = 12; p + 8 <= buf.size();) {
		const size_t len = U32(buf.data() + p + 4);
		const size_t body = p + 8;
		if (memcmp(buf.data() + p, "fmt ", 4) == 0 && len >= 16 &&
			body + 16 <= buf.size()) {
			fmt = U16(buf.data() + body);
			channels = U16(buf.data() + body + 2);
			out.rate = int(U32(buf.data() + body + 4));
			bits = U16(buf.data() + body + 14);
			if (fmt == 0xFFFE && len >= 40 && body + 26 <= buf.size())
				fmt = U16(buf.data() + body + 24);
		} else if (memcmp(buf.data() + p, "data", 4) == 0) {
			dataPos = body;
			dataLen = std::min(len, buf.size() - body);
			break;
		}
		p = body + len + (len & 1);
	}
	const int bytes = bits / 8;
	const bool pcmOk = fmt == 1 && (bits == 8 || bits == 16 || bits == 24 ||
									bits == 32);
	const bool floatOk = fmt == 3 && bits == 32;
	if (!dataPos || channels < 1 || out.rate <= 0 || (!pcmOk && !floatOk)) {
		error = "unsupported wav format";
		return false;
	}
	const size_t n = dataLen / (size_t(bytes) * channels);
	out.pcm.assign(n * 2, 0);
	for (size_t i = 0; i < n; i++) {
		for (int c = 0; c < 2; c++) {
			const int src = std::min(c, channels - 1);
			const unsigned char* s =
			  buf.data() + dataPos + (i * channels + src) * bytes;
			int16_t v = 0;
			if (floatOk) {
				float f;
				memcpy(&f, s, 4);
				v = Clip16(f * 32767.);
			} else if (bits == 8)
				v = int16_t((int(s[0]) - 128) * 256);
			else
				v = int16_t(U16(s + bytes - 2));
			out.pcm[i * 2 + c] = v;
		}
	}
	if (out.pcm.empty()) {
		error = "the wav file has no sound";
		return false;
	}
	return true;
}

bool
DecodeAudio(std::vector<unsigned char> buf, const std::string& ext, AudioData& out, std::string& error)
{
	out = AudioData();
	if (ext == "mp3")
		return LoadMp3(buf, out, error);
	if (ext == "ogg")
		return LoadOgg(buf, out, error);
	if (ext == "wav")
		return LoadWav(buf, out, error);
	error = "unsupported audio format";
	return false;
}

bool
LoadAudioFile(const std::string& path, AudioData& out, std::string& error)
{
	out = AudioData();
	std::vector<unsigned char> buf;
	if (!ReadWhole(path, buf)) {
		error = "can't read the file";
		return false;
	}
	return DecodeAudio(std::move(buf), LowerExt(path), out, error);
}

bool
EncodeOgg(const AudioData& a, float quality, std::vector<unsigned char>& out)
{
	out.clear();
	vorbis_info vi;
	vorbis_info_init(&vi);
	if (vorbis_encode_init_vbr(&vi, 2, a.rate, quality) != 0) {
		vorbis_info_clear(&vi);
		return false;
	}
	vorbis_comment vc;
	vorbis_comment_init(&vc);
	vorbis_dsp_state vd;
	vorbis_block vb;
	vorbis_analysis_init(&vd, &vi);
	vorbis_block_init(&vd, &vb);
	ogg_stream_state os;
	ogg_stream_init(&os, 1);
	ogg_page page;
	auto put = [&] {
		out.insert(out.end(), page.header, page.header + page.header_len);
		out.insert(out.end(), page.body, page.body + page.body_len);
	};
	ogg_packet head[3];
	vorbis_analysis_headerout(&vd, &vc, &head[0], &head[1], &head[2]);
	for (auto& h : head)
		ogg_stream_packetin(&os, &h);
	while (ogg_stream_flush(&os, &page))
		put();
	const size_t frames = a.frames();
	bool done = false;
	for (size_t at = 0; !done;) {
		const size_t n = std::min<size_t>(1024, frames - at);
		if (n) {
			float** b = vorbis_analysis_buffer(&vd, int(n));
			for (size_t i = 0; i < n; i++)
				for (int c = 0; c < 2; c++)
					b[c][i] = float(a.pcm[(at + i) * 2 + size_t(c)]) / 32767.f;
		}
		vorbis_analysis_wrote(&vd, int(n)); // 0 ends the stream
		at += n;
		while (vorbis_analysis_blockout(&vd, &vb) == 1) {
			vorbis_analysis(&vb, nullptr);
			vorbis_bitrate_addblock(&vb);
			ogg_packet op;
			while (vorbis_bitrate_flushpacket(&vd, &op)) {
				ogg_stream_packetin(&os, &op);
				while (ogg_stream_pageout(&os, &page)) {
					put();
					done = done || ogg_page_eos(&page);
				}
			}
		}
		if (n == 0)
			done = true;
	}
	while (ogg_stream_flush(&os, &page))
		put();
	ogg_stream_clear(&os);
	vorbis_block_clear(&vb);
	vorbis_dsp_clear(&vd);
	vorbis_comment_clear(&vc);
	vorbis_info_clear(&vi);
	return true;
}
