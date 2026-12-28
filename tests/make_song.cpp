// make_song outdir : a made up song for the tests, so they need nobody's music.
//   outdir/game/Songs/Test/Zażółć 東方/demo.sm   a 7K chart with its music
//   outdir/game/Songs/O2/o2ma9001.ojn, .ojm      the same for O2Jam
//   outdir/Utwór próbny.wav                      the music alone
// 150 BPM, the first beat at 0.35 s.
#include "o2jam.h"
#include <QCoreApplication>
#include <QDir>
#include <QTextStream>
#include <numbers>

constexpr double kBpm = 150., kFirst = 0.35, kSeconds = 75.;

static AudioData
MakeMusic()
{
	AudioData a;
	a.rate = 44100;
	const size_t n = size_t(kSeconds * a.rate);
	std::vector<double> mix(n, 0.);
	unsigned seed = 1;
	auto noise = [&seed] {
		seed = seed * 1103515245u + 12345u;
		return double(seed >> 16 & 0x7fff) / 16384. - 1.;
	};
	auto add = [&](double at, double secs, auto fn) {
		const size_t from = size_t(std::lround(at * a.rate));
		for (size_t i = 0; i < size_t(secs * a.rate) && from + i < n; i++)
			mix[from + i] += fn(double(i) / a.rate);
	};
	constexpr double kTau = 2. * std::numbers::pi;
	const double beat = 60. / kBpm;
	const double scale[] = { 220., 261.63, 293.66, 329.63, 392., 440. };
	for (int b = 0; kFirst + b * beat < kSeconds - 1.; b++) {
		const double t = kFirst + b * beat;
		add(t, 0.22, [&](double x) { return 0.8 * std::exp(-x * 14.) * std::sin(kTau * (48. * x + 4. * (1. - std::exp(-x * 40.)))); });
		if (b % 2)
			add(t, 0.15, [&](double x) { return 0.4 * std::exp(-x * 25.) * noise(); });
		for (int k = 0; k < 2; k++)
			add(t + k * beat / 2., 0.04, [&](double x) { return 0.2 * std::exp(-x * 90.) * noise(); });
		const double f = scale[(b * 5 + b / 4) % 6];
		add(t, beat, [&](double x) { return 0.15 * std::exp(-x * 5.) * (std::sin(kTau * f * x) + 0.4 * std::sin(2. * kTau * f * x)); });
	}
	a.pcm.resize(n * 2);
	for (size_t i = 0; i < n; i++)
		a.pcm[i * 2] = a.pcm[i * 2 + 1] = int16_t(std::lround(std::clamp(mix[i], -1., 1.) * 32000.));
	return a;
}

static bool
Put(const QString& path, const QByteArray& data)
{
	QFile f(path);
	return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
}

int
main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const QDir dir(app.arguments().value(1, "."));
	const QString home = dir.absoluteFilePath(QString::fromUtf8("game/Songs/Test/Zażółć 東方")), o2 = dir.absoluteFilePath("game/Songs/O2");
	dir.mkpath("game/Themes");
	dir.mkpath(home);
	dir.mkpath(o2);

	const AudioData music = MakeMusic();
	QByteArray wav;
	{
		QDataStream s(&wav, QIODevice::WriteOnly);
		s.setByteOrder(QDataStream::LittleEndian);
		const quint32 size = quint32(music.pcm.size() * 2);
		s.writeRawData("RIFF", 4);
		s << quint32(36 + size);
		s.writeRawData("WAVEfmt ", 8);
		s << quint32(16) << quint16(1) << quint16(2) << quint32(music.rate) << quint32(music.rate * 4) << quint16(4) << quint16(16);
		s.writeRawData("data", 4);
		s << size;
		s.writeRawData(reinterpret_cast<const char*>(music.pcm.data()), int(size));
	}
	std::vector<unsigned char> buf;
	bool ok = EncodeOgg(music, 0.4f, buf);
	const QByteArray ogg(reinterpret_cast<const char*>(buf.data()), qsizetype(buf.size()));

	Simfile f = Simfile::createNew(QString::fromUtf8("Zażółć 東方"), "make_song", "demo.ogg");
	f.offset = -kFirst;
	f.bpms = { { 0, kBpm } };
	auto& c = f.charts[0];
	c.meter = 12;
	std::vector<int> busy(7, -1);
	for (int row = 192, k = 0; row < 192 * 44; row += 12, k++) {
		const int many = row % 48 ? 1 : 3;
		for (int i = 0; i < many; i++) {
			const int col = (k * 3 + i * 2 + k / 7) % 7;
			if (busy[size_t(col)] >= row)
				continue;
			Note n;
			n.row = n.end = row;
			n.col = quint8(col);
			if (k % 16 == 5) {
				n.end = row + 48;
				n.type = NoteType::Hold;
			}
			busy[size_t(col)] = n.end;
			c.notes.push_back(n);
		}
	}
	std::sort(c.notes.begin(), c.notes.end());
	ok = ok && Put(home + "/demo.sm", f.toBytes(false)) && Put(home + "/demo.ogg", ogg) && Put(dir.absoluteFilePath(QString::fromUtf8("Utwór próbny.wav")), wav);

	Simfile j = f;
	j.setTag("TITLE", QString::fromUtf8("시대의아버지와"));
	O2Job job;
	job.slot[2] = { &j.charts[0], false, 12 };
	job.id = 9001;
	job.bankName = "o2ma9001.ojm";
	job.genre = 0;
	job.seconds = kSeconds;
	QByteArray ojn;
	QString error;
	ok = ok && WriteOjn(j, job, ojn, error) && Put(o2 + "/o2ma9001.ojn", ojn) && Put(o2 + "/o2ma9001.ojm", WriteOjm(ogg, "song.ogg"));
	QTextStream(stdout) << (ok ? "made " : "FAILED " + error + ' ') << dir.absolutePath() << '\n';
	return !ok;
}
