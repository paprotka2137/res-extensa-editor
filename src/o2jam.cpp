#include "o2jam.h"
#include "i18n.h"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>
#include <QStringEncoder>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <set>

namespace {

constexpr int kHeader = 300;
// a tempo like this takes no time: a jump, not a tempo
constexpr double kJumpBpm = 1000000.;
constexpr float kJumpWritten = 4294967296.f;
// a sample this big can be a backing track
constexpr int kSongBytes = 256 * 1024;

// places in the header
enum : int
{
	kId = 0,
	kSig = 4,
	kVersion = 8,
	kGenre = 12,
	kBpm = 16,
	kLevel = 20, // short[4]
	kEvents = 28,
	kNotes = 40,
	kMeasures = 52,
	kPackages = 64,
	kThumbSize = 100,
	kTitle = 108,
	kArtist = 172,
	kNoter = 204,
	kBank = 236,
	kCoverSize = 268,
	kTime = 272,
	kOffsets = 284, // three charts, then the cover
};

template<typename V>
V
Get(const QByteArray& d, qsizetype at)
{
	V v{};
	if (at >= 0 && at + qsizetype(sizeof(V)) <= d.size())
		memcpy(&v, d.constData() + at, sizeof(V));
	return v;
}

template<typename V>
void
Put(QByteArray& d, qsizetype at, V v)
{
	memcpy(d.data() + at, &v, sizeof(V));
}

template<typename V>
void
Add(QByteArray& d, V v)
{
	d.append(reinterpret_cast<const char*>(&v), sizeof(V));
}

// O2Jam's text is Korean (CP949); some files have UTF-8
QString
ReadText(const QByteArray& d, int at, int len)
{
	QByteArray s = d.mid(at, len);
	if (const auto nul = s.indexOf('\0'); nul >= 0)
		s.truncate(nul);
	for (const char* name : { "UTF-8", "windows-949" }) {
		QStringDecoder dec(name);
		if (!dec.isValid())
			continue;
		const QString t = dec(s);
		if (!dec.hasError())
			return t.trimmed();
	}
	QString t;
	for (const char c : s)
		if (c >= 0x20)
			t += QLatin1Char(c);
	return t.trimmed();
}

void
WriteText(QByteArray& d, int at, int len, QString s)
{
	QByteArray out;
	for (;;) {
		QStringEncoder enc("windows-949");
		bool ok = enc.isValid();
		if (ok) {
			out = enc(s);
			ok = !enc.hasError();
		}
		if (!ok)
			out = s.toUtf8(); // Res Extensa reads both
		if (out.size() < len || s.isEmpty())
			break;
		s.chop(s.size() > 1 && s.back().isLowSurrogate() ? 2 : 1);
	}
	memset(d.data() + at, 0, size_t(len));
	memcpy(d.data() + at, out.constData(), size_t(std::min<qsizetype>(out.size(), len - 1)));
}

// ------------------------------------------------------------------- the bank

struct Sample
{
	int id;
	std::string ext;
	QByteArray data;
};

const uint8_t kShuffle[] = {
	0x10, 0x0E, 0x02, 0x09, 0x04, 0x00, 0x07, 0x01, 0x06, 0x08, 0x0F, 0x0A, 0x05, 0x0C, 0x03, 0x0D,
	0x0B, 0x07, 0x02, 0x0A, 0x0B, 0x03, 0x05, 0x0D, 0x08, 0x04, 0x00, 0x0C, 0x06, 0x0F, 0x0E, 0x10,
	0x01, 0x09, 0x0C, 0x0D, 0x03, 0x00, 0x06, 0x09, 0x0A, 0x01, 0x07, 0x08, 0x10, 0x02, 0x0B, 0x0E,
	0x04, 0x0F, 0x05, 0x08, 0x03, 0x04, 0x0D, 0x06, 0x05, 0x0B, 0x10, 0x02, 0x0C, 0x07, 0x09, 0x0A,
	0x0F, 0x0E, 0x00, 0x01, 0x0F, 0x02, 0x0C, 0x0D, 0x00, 0x04, 0x01, 0x05, 0x07, 0x03, 0x09, 0x10,
	0x06, 0x0B, 0x0A, 0x08, 0x0E, 0x00, 0x04, 0x0B, 0x10, 0x0F, 0x0D, 0x0C, 0x06, 0x05, 0x07, 0x01,
	0x02, 0x03, 0x08, 0x09, 0x0A, 0x0E, 0x03, 0x10, 0x08, 0x07, 0x06, 0x09, 0x0E, 0x0D, 0x00, 0x0A,
	0x0B, 0x04, 0x05, 0x0C, 0x02, 0x01, 0x0F, 0x04, 0x0E, 0x10, 0x0F, 0x05, 0x08, 0x07, 0x0B, 0x00,
	0x01, 0x06, 0x02, 0x0C, 0x09, 0x03, 0x0A, 0x0D, 0x06, 0x0D, 0x0E, 0x07, 0x10, 0x0A, 0x0B, 0x00,
	0x01, 0x0C, 0x0F, 0x02, 0x03, 0x08, 0x09, 0x04, 0x05, 0x0A, 0x0C, 0x00, 0x08, 0x09, 0x0D, 0x03,
	0x04, 0x05, 0x10, 0x0E, 0x0F, 0x01, 0x02, 0x0B, 0x06, 0x07, 0x05, 0x06, 0x0C, 0x04, 0x0D, 0x0F,
	0x07, 0x0E, 0x08, 0x01, 0x09, 0x02, 0x10, 0x0A, 0x0B, 0x00, 0x03, 0x0B, 0x0F, 0x04, 0x0E, 0x03,
	0x01, 0x00, 0x02, 0x0D, 0x0C, 0x06, 0x07, 0x05, 0x10, 0x09, 0x08, 0x0A, 0x03, 0x02, 0x01, 0x00,
	0x04, 0x0C, 0x0D, 0x0B, 0x10, 0x05, 0x06, 0x0F, 0x0E, 0x07, 0x09, 0x0A, 0x08, 0x09, 0x0A, 0x00,
	0x07, 0x08, 0x06, 0x10, 0x03, 0x04, 0x01, 0x02, 0x05, 0x0B, 0x0E, 0x0F, 0x0D, 0x0C, 0x0A, 0x06,
	0x09, 0x0C, 0x0B, 0x10, 0x07, 0x08, 0x00, 0x0F, 0x03, 0x01, 0x02, 0x05, 0x0D, 0x0E, 0x04, 0x0D,
	0x00, 0x01, 0x0E, 0x02, 0x03, 0x08, 0x0B, 0x07, 0x0C, 0x09, 0x05, 0x0A, 0x0F, 0x04, 0x06, 0x10,
	0x01, 0x0E, 0x02, 0x03, 0x0D, 0x0B, 0x07, 0x00, 0x08, 0x0C, 0x09, 0x06, 0x0F, 0x10, 0x05, 0x0A,
	0x04, 0x00
};

void
Unshuffle(QByteArray& b)
{
	const auto part = b.size() / 17;
	size_t key = size_t(b.size() % 17) * 17;
	const QByteArray was = b;
	for (int i = 0; i < 17 && key < sizeof(kShuffle); i++, key++)
		memcpy(b.data() + part * kShuffle[key], was.constData() + part * i, size_t(part));
}

// goes on from one sample to the next
struct Unmask
{
	int key = 0xFF;
	int bit = 0;
	void operator()(QByteArray& b)
	{
		for (char& c : b) {
			const auto was = uint8_t(c);
			if ((key << bit) & 0x80)
				c = char(~was);
			if (++bit > 7) {
				bit = 0;
				key = was;
			}
		}
	}
};

QByteArray
WavFile(const QByteArray& d, qsizetype head, const QByteArray& pcm)
{
	QByteArray w("RIFF");
	Add(w, quint32(36 + pcm.size()));
	w += "WAVEfmt ";
	Add(w, quint32(16));
	w += d.mid(head + 32, 16); // format, channels, rate, bytes a second, align, bits
	w += "data";
	Add(w, quint32(pcm.size()));
	return w + pcm;
}

std::string
KindOf(const QByteArray& b)
{
	return b.startsWith("OggS") ? "ogg" : b.startsWith("RIFF") ? "wav" : "mp3";
}

bool
ReadBank(const QString& path, std::vector<Sample>& out)
{
	QFile f(path);
	if (path.isEmpty() || !f.open(QIODevice::ReadOnly))
		return false;
	const QByteArray d = f.readAll();
	const QByteArray sig = d.left(4);
	if (sig == QByteArray("M30\0", 4)) {
		const int mode = Get<qint32>(d, 8), count = Get<qint32>(d, 12);
		qsizetype at = 28;
		for (int i = 0; i < count && at + 52 <= d.size(); i++) {
			const qsizetype size = Get<qint32>(d, at + 32);
			const bool background = Get<qint16>(d, at + 36) == 0 || Get<qint32>(d, at + 40) < 0;
			const int ref = Get<qint16>(d, at + 44);
			at += 52;
			if (size < 0 || at + size > d.size())
				break;
			QByteArray b = d.mid(at, size);
			at += size;
			if (const char* mask = mode == 16 ? "nami" : mode == 32 ? "0412" : nullptr)
				for (qsizetype j = 0; j + 3 < b.size(); j += 4)
					for (int k = 0; k < 4; k++)
						b.data()[j + k] ^= mask[k];
			out.push_back({ background ? 1000 + ref : ref, KindOf(b), b });
		}
		return true;
	}
	if (sig != QByteArray("OMC\0", 4) && sig != QByteArray("OJM\0", 4))
		return false;
	const qsizetype oggs = Get<qint32>(d, 12);
	const qsizetype end = std::min<qsizetype>(Get<qint32>(d, 16), d.size());
	Unmask unmask;
	qsizetype at = 20;
	int id = 0;
	while (at < oggs && at + 56 <= d.size()) {
		const qsizetype head = at, size = Get<qint32>(d, at + 52);
		at += 56;
		if (size > 0 && at + size <= d.size()) {
			QByteArray pcm = d.mid(at, size);
			if (sig[1] == 'M') {
				Unshuffle(pcm);
				unmask(pcm);
			}
			out.push_back({ id, "wav", WavFile(d, head, pcm) });
		}
		id++;
		at += std::max<qsizetype>(size, 0);
	}
	id = 1000;
	at = std::max(at, oggs);
	for (; at >= 0 && at + 36 <= end; id++) {
		const qsizetype size = Get<qint32>(d, at + 32);
		at += 36;
		if (size <= 0)
			continue;
		if (at + size > d.size())
			break;
		const QByteArray b = d.mid(at, size);
		out.push_back({ id, KindOf(b), b });
		at += size;
	}
	return true;
}

// ----------------------------------------------------------------- the charts

struct Package
{
	int measure;
	int channel;
	qsizetype at;
	int count;
};

QVector<Package>
Packages(const QByteArray& b)
{
	QVector<Package> out;
	for (qsizetype at = 0; at + 8 <= b.size();) {
		const Package p{ Get<qint32>(b, at), Get<qint16>(b, at + 4), at + 8, Get<qint16>(b, at + 6) };
		at += 8 + 4 * qsizetype(std::max(p.count, 0));
		if (p.measure < 0 || p.measure > 10000 || p.count <= 0 || at > b.size())
			continue;
		out.push_back(p);
	}
	return out;
}

QByteArray
Block(const QByteArray& d, int slot)
{
	const auto from = std::clamp<qsizetype>(Get<qint32>(d, kOffsets + 4 * slot), kHeader, d.size());
	const auto to = std::clamp<qsizetype>(Get<qint32>(d, kOffsets + 4 * slot + 4), kHeader, d.size());
	return to > from ? d.mid(from, to - from) : QByteArray();
}

// What two charts must share to be open together: the tempo, and when the
// backing track starts
struct Tempo
{
	std::vector<std::array<double, 3>> bpms; // measure, place in it, bpm
	std::map<int, double> lengths;
	std::set<std::array<double, 3>> songs; // number, measure, place
	bool operator==(const Tempo& o) const
	{
		auto close = [](const auto& a, const auto& b) {
			return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) {
				return std::abs(x[0] - y[0]) < 1e-6 && std::abs(x[1] - y[1]) < 1e-6 &&
					   std::abs(x[2] - y[2]) < 1e-4;
			});
		};
		return close(bpms, o.bpms) && lengths == o.lengths && close(songs, o.songs);
	}
};

Tempo
TempoOf(const QByteArray& b, double header, const QMap<int, int>& samples)
{
	Tempo t;
	std::map<int, std::vector<std::array<double, 2>>> starts;
	int biggest = 0;
	for (const int s : samples)
		biggest = std::max(biggest, s);
	for (const auto& p : Packages(b))
		for (int i = 0; i < p.count; i++) {
			const auto at = p.at + 4 * i;
			if (p.channel <= 1) {
				const double v = Get<float>(b, at);
				if (p.channel == 1 && v > 0.)
					t.bpms.push_back({ double(p.measure), double(i) / p.count, v });
				else if (p.channel == 0 && v > 0. && std::abs(v - 1.) > 1e-4)
					t.lengths[p.measure] = v;
			} else if (p.channel > 8) {
				const int value = Get<quint16>(b, at), type = Get<quint8>(b, at + 3);
				const int id = value - 1 + (type % 8 > 3 ? 1000 : 0);
				if (value && type % 4 != 3 && samples.value(id) >= std::max(kSongBytes, biggest / 4))
					starts[id].push_back({ double(p.measure), double(i) / p.count });
			}
		}
	std::stable_sort(t.bpms.begin(), t.bpms.end(), [](const auto& a, const auto& b) {
		return a[0] != b[0] ? a[0] < b[0] : a[1] < b[1];
	});
	if (t.bpms.empty() || t.bpms[0][0] > 0. || t.bpms[0][1] > 0.)
		t.bpms.insert(t.bpms.begin(), { 0., 0., header });
	t.bpms.erase(std::unique(t.bpms.begin(),
							 t.bpms.end(),
							 [](const auto& a, const auto& b) { return std::abs(a[2] - b[2]) < 1e-4; }),
				 t.bpms.end());
	for (const auto& [id, s] : starts)
		if (s.size() == 1)
			t.songs.insert({ double(id), s[0][0], s[0][1] });
	return t;
}

// The same arithmetic as in the game, single precision included, so that every
// note gets the row it has there
struct Measures
{
	std::vector<double> beat;
	int rowAt(int measure, int i, int count) const
	{
		const double len = beat[size_t(measure) + 1] - beat[size_t(measure)];
		return int(std::lround(float(beat[size_t(measure)] + len * i / count) * 48.f));
	}
};

void
ReadBlock(const QByteArray& b, double header, bool withTempo, Simfile& f, Chart& c, QVector<O2Sound>& sounds, QMap<int, double>& lengths)
{
	const auto packages = Packages(b);
	int last = 0;
	QMap<int, double> len;
	for (const auto& p : packages) {
		last = std::max(last, p.measure);
		if (p.channel == 0)
			for (int i = 0; i < p.count; i++)
				if (const double v = Get<float>(b, p.at + 4 * i); v > 0.)
					len[p.measure] = v;
	}
	Measures m;
	m.beat.assign(size_t(last) + 2, 0.);
	for (int i = 0; i <= last; i++)
		m.beat[size_t(i) + 1] = m.beat[size_t(i)] + 4. * len.value(i, 1.);

	struct Event
	{
		int row;
		int channel;
		int key;
		int type;
	};
	std::vector<Event> events;
	std::vector<std::pair<int, double>> bpms;
	for (const auto& p : packages) {
		if (p.channel == 0)
			continue;
		for (int i = 0; i < p.count; i++) {
			const auto at = p.at + 4 * i;
			const int row = m.rowAt(p.measure, i, p.count);
			if (p.channel == 1) {
				if (const double v = Get<float>(b, at); v > 0.)
					bpms.emplace_back(row, v);
				continue;
			}
			const int value = Get<quint16>(b, at), type = Get<quint8>(b, at + 3);
			if (value)
				events.push_back({ row,
								   p.channel,
								   value | Get<quint8>(b, at + 2) << 16 | (type >> 2 & 1) << 24,
								   type % 4 });
		}
	}
	// a stretch at an absurd tempo takes no time; the tempo before it goes on
	std::stable_sort(bpms.begin(), bpms.end(), [](auto& a, auto& b) { return a.first < b.first; });
	QVector<QPair<int, int>> jumps;
	std::map<int, double> tempo{ { 0, header > 0. && header < kJumpBpm ? header : 120. } };
	int from = -1;
	for (const auto& [row, bpm] : bpms) {
		if (bpm >= kJumpBpm) {
			if (from < 0)
				from = row;
			continue;
		}
		if (from >= 0 && row > from)
			jumps.push_back({ from, row - from });
		from = -1;
		tempo[row] = bpm;
	}
	if (from >= 0) {
		const int end = int(std::lround(m.beat.back() * 48.));
		if (end > from)
			jumps.push_back({ from, end - from });
	}
	if (withTempo) {
		f.bpms.clear();
		for (const auto& [row, bpm] : tempo)
			f.bpms.push_back({ row, bpm });
		f.warps = jumps;
		lengths.clear();
		for (auto it = len.begin(); it != len.end(); ++it)
			if (std::abs(it.value() - 1.) > 1e-4)
				lengths[it.key()] = it.value();
	}
	// what lies in such a stretch is hit when it is over, which is the same time
	for (auto& e : events)
		for (const auto& [row, rows] : jumps)
			if (e.row >= row && e.row < row + rows)
				e.row = row + rows;
	std::stable_sort(events.begin(), events.end(), [](auto& a, auto& b) { return a.row < b.row; });

	const Timing timing(f);
	std::map<std::pair<int, int>, Note> notes;
	int open[7];
	std::fill(open, open + 7, -1);
	for (const auto& e : events) {
		if (e.channel > 8 || e.type != 3)
			sounds.push_back({ timing.timeAt(e.row), e.key, quint8(e.type), quint8(std::min(e.channel, 255)) });
		if (e.channel < 2 || e.channel > 8)
			continue;
		const int col = e.channel - 2;
		if (e.type == 3) {
			if (open[col] >= 0 && open[col] < e.row) {
				auto& n = notes[{ open[col], col }];
				n.type = NoteType::Hold;
				n.end = e.row;
			}
			open[col] = -1;
			continue;
		}
		Note n;
		n.row = n.end = e.row;
		n.col = quint8(col);
		n.key = e.key;
		notes[{ e.row, col }] = n;
		open[col] = e.type == 2 ? e.row : -1;
	}
	for (const auto& [at, n] : notes)
		c.notes.push_back(n);
}

QString
FindBank(const QString& ojn, const QString& name)
{
	const QDir dir = QFileInfo(ojn).absoluteDir();
	const auto files = dir.entryList({ "*.ojm" }, QDir::Files); // any case
	for (const QString& want : { name, QFileInfo(ojn).completeBaseName() + ".ojm" })
		for (const auto& f : files)
			if (f.compare(want, Qt::CaseInsensitive) == 0)
				return dir.absoluteFilePath(f);
	// a song folder of its own
	return files.size() == 1 && dir.entryList({ "*.ojn" }, QDir::Files).size() == 1
			 ? dir.absoluteFilePath(files[0])
			 : QString();
}

QString
TagIn(const Tags& tags, const QString& name)
{
	Simfile s;
	s.tags = tags;
	return s.tag(name);
}

} // namespace

const char*
O2SlotName(int slot)
{
	static const char* const n[]{ "EX", "NX", "HX" };
	return n[std::clamp(slot, 0, 2)];
}

int
O2SlotOf(const QString& d)
{
	return d == "Beginner" || d == "Easy" ? 0 : d == "Medium" ? 1 : 2;
}

const QStringList&
O2Genres()
{
	static const QStringList l{ "Ballad", "Rock", "Dance",	   "Techno",	  "Hip-hop", "Soul/R&B",
								"Jazz",	  "Funk", "Classical", "Traditional", "Etc" };
	return l;
}

int
O2Source::hardest() const
{
	return slotBits & 4 ? 2 : slotBits & 2 ? 1 : 0;
}

bool
ReadOjn(const QString& path,
		const QString& home,
		int slotBits,
		Simfile& out,
		QVector<O2Group>& groups,
		QString& error)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) {
		error = f.errorString();
		return false;
	}
	auto src = std::make_shared<O2Source>();
	const QByteArray d = src->data = f.readAll();
	if (d.size() < kHeader || d.mid(kSig, 4) != QByteArray("ojn\0", 4)) {
		error = T("To nie jest chart O2Jam.", "It is not an O2Jam chart.");
		return false;
	}
	src->bank = FindBank(home.isEmpty() ? path : home, ReadText(d, kBank, 32));
	std::vector<Sample> bank;
	if (!ReadBank(src->bank, bank))
		src->bank.clear();
	for (const auto& s : bank)
		src->samples[s.id] = int(s.data.size());

	const double header = Get<float>(d, kBpm);
	QByteArray block[kO2Slots];
	Tempo tempo[kO2Slots];
	groups.clear();
	std::vector<int> firsts;
	for (int i = kO2Slots - 1; i >= 0; i--) {
		src->level[i] = Get<qint16>(d, kLevel + 2 * i);
		block[i] = Block(d, i);
		if (Packages(block[i]).isEmpty())
			block[i].clear();
		if (block[i].isEmpty())
			continue;
		tempo[i] = TempoOf(block[i], header, src->samples);
		int g = 0;
		while (g < int(firsts.size()) && !(tempo[firsts[size_t(g)]] == tempo[i]))
			g++;
		if (g == int(firsts.size())) {
			firsts.push_back(i);
			groups.push_back({});
		}
		groups[g].slotBits |= 1 << i;
		groups[g].name += QStringLiteral("%1%2 %3")
							.arg(groups[g].name.isEmpty() ? "" : ", ")
							.arg(QLatin1String(O2SlotName(i)))
							.arg(src->level[i]);
	}
	if (groups.isEmpty()) {
		error = T("W tym pliku nie ma żadnego chartu.", "There is no chart in this file.");
		return false;
	}
	src->slotBits = groups[0].slotBits;
	for (const auto& g : groups)
		if (g.slotBits & slotBits)
			src->slotBits = g.slotBits;

	out = Simfile::createNew(ReadText(d, kTitle, 64), ReadText(d, kArtist, 32), QString());
	out.setTag("CREDIT", ReadText(d, kNoter, 32));
	const int genre = Get<qint32>(d, kGenre);
	out.setTag("GENRE", O2Genres()[genre < 0 || genre > 10 ? 10 : genre]);
	src->tags = out.tags;
	out.charts.clear();
	const int main = src->hardest();
	{
		Chart c;
		QVector<O2Sound> s;
		ReadBlock(block[main], header, true, out, c, s, src->lengths);
	}
	src->bpms = out.bpms;
	src->warps = out.warps;
	// the game shows a chart once that is stored several times
	const char* const names[]{ "Easy", "Medium", "Hard" };
	for (int i = kO2Slots - 1; i >= 0; i--) {
		if (!(src->slotBits & 1 << i))
			continue;
		Chart c;
		QMap<int, double> lengths;
		ReadBlock(block[i], header, false, out, c, src->sounds[i], lengths);
		bool same = false;
		for (int j = i + 1; j < kO2Slots && !same; j++)
			if (src->slotBits & 1 << j && block[j] == block[i]) {
				for (auto& o : out.charts)
					if (o.slotBits & 1 << j)
						o.slotBits |= 1 << i;
				same = true;
			}
		if (same)
			continue;
		c.stepsType = "kb7-single";
		c.cols = 7;
		c.difficulty = names[i];
		c.meter = src->level[i];
		c.slotBits = 1 << i;
		out.charts.prepend(c);
	}
	// the biggest sample that starts once is the song
	std::map<int, int> times;
	for (const auto& s : src->sounds[main])
		if (src->plays(s))
			times[s.id()]++;
	int size = kSongBytes - 1;
	for (const auto& s : src->sounds[main])
		if (src->plays(s) && times[s.id()] == 1 && src->samples[s.id()] > size) {
			size = src->samples[s.id()];
			src->song = s.id();
			src->songAt = s.time;
		}
	out.o2 = src;
	return true;
}

// -------------------------------------------------------------------- the song

bool
MixO2(const O2Source& src, AudioData& out, std::string& error, const std::atomic<bool>* cancel)
{
	out = AudioData();
	std::vector<Sample> bank;
	if (!ReadBank(src.bank, bank)) {
		error = "no .ojm";
		return false;
	}
	const auto& sounds = src.sounds[src.hardest()];
	std::map<int, std::vector<const O2Sound*>> plays;
	for (const auto& s : sounds)
		if (src.plays(s))
			plays[s.id()].push_back(&s);
	std::map<int, AudioData> audio;
	for (const auto& s : bank) {
		if (cancel && *cancel)
			return false;
		if (!plays.count(s.id) || audio.count(s.id))
			continue;
		AudioData a;
		std::string why;
		if (DecodeAudio({ s.data.begin(), s.data.end() }, s.ext, a, why))
			audio[s.id] = std::move(a);
		else
			error = why;
	}
	if (audio.empty()) {
		if (error.empty())
			error = "the chart plays no sound";
		return false;
	}
	// the backing track keeps its rate, so it stays as it is
	out.rate = 44100;
	if (const auto it = audio.find(src.song); it != audio.end())
		out.rate = it->second.rate;
	double end = 0.;
	for (const auto& [id, a] : audio)
		for (const auto* s : plays[id])
			end = std::max(end, s->time + a.seconds());
	end = std::min(end, 3600.);
	std::vector<float> mix(size_t(std::ceil(end * out.rate) + 2) * 2, 0.f);
	const auto frames = qint64(mix.size() / 2);
	for (const auto& [id, a] : audio) {
		const auto n = qint64(a.frames());
		const double step = double(a.rate) / out.rate;
		const auto len = qint64(double(n) / step);
		for (const auto* s : plays[id]) {
			if (cancel && *cancel)
				return false;
			// volume in the upper half of the byte, pan in the lower one, 0 is
			// the usual of both
			const int vp = s->key >> 16 & 0xff;
			const float vol = vp >> 4 ? float(vp >> 4) / 16.f : 1.f;
			const float pan = vp & 15 ? float((vp & 15) - 8) / 8.f : 0.f;
			const float l = vol * std::min(1.f, 1.f - pan), r = vol * std::min(1.f, 1.f + pan);
			const qint64 at = std::llround(s->time * out.rate);
			for (qint64 i = 0; i < len && at + i < frames; i++) {
				float x[2];
				if (a.rate == out.rate) {
					x[0] = a.pcm[size_t(i * 2)];
					x[1] = a.pcm[size_t(i * 2 + 1)];
				} else {
					const double p = double(i) * step;
					const auto k = qint64(p);
					const auto u = float(p - double(k));
					for (int c = 0; c < 2; c++) {
						auto v = [&](qint64 j) {
							return float(a.pcm[size_t(std::clamp<qint64>(j, 0, n - 1) * 2 + c)]);
						};
						const float y0 = v(k - 1), y1 = v(k), y2 = v(k + 1), y3 = v(k + 2);
						x[c] = y1 + .5f * u *
									  (y2 - y0 +
									   u * (2.f * y0 - 5.f * y1 + 4.f * y2 - y3 +
											u * (3.f * (y1 - y2) + y3 - y0)));
					}
				}
				mix[size_t(at + i) * 2] += x[0] * l;
				mix[size_t(at + i) * 2 + 1] += x[1] * r;
			}
		}
	}
	// As loud as fits, but one stray bang must not make the whole song quiet:
	// a thousandth of it may clip
	std::vector<float> loud(mix.size());
	std::transform(mix.begin(), mix.end(), loud.begin(), [](float v) { return std::abs(v); });
	const auto top = loud.begin() + std::ptrdiff_t(double(loud.size()) * 0.999);
	std::nth_element(loud.begin(), top, loud.end());
	const float k = audio.size() > 1 ? 32767.f / std::max(32767.f, *top) : 1.f;
	out.pcm.resize(mix.size());
	for (size_t i = 0; i < mix.size(); i++)
		out.pcm[i] = int16_t(std::lround(std::clamp(mix[i] * k, -32768.f, 32767.f)));
	return true;
}

bool
O2Music(const O2Source& src, QByteArray& ogg, double& at, QString& error)
{
	const O2Sound* only = nullptr;
	int count = 0;
	for (const auto& s : src.sounds[src.hardest()])
		if (src.plays(s)) {
			only = &s;
			count++;
		}
	if (count == 1) {
		std::vector<Sample> bank;
		ReadBank(src.bank, bank);
		for (const auto& s : bank)
			if (s.id == only->id() && s.ext == "ogg") {
				ogg = s.data;
				at = only->time;
				return true;
			}
	}
	AudioData mix;
	std::string why;
	std::vector<unsigned char> out;
	if (!MixO2(src, mix, why) || !EncodeOgg(mix, 0.7f, out)) {
		error = QString::fromStdString(why);
		return false;
	}
	ogg = QByteArray(reinterpret_cast<const char*>(out.data()), qsizetype(out.size()));
	at = 0.;
	return true;
}

QByteArray
O2Cover(const O2Source& src, QString& ext)
{
	const auto at = Get<qint32>(src.data, kOffsets + 12), size = Get<qint32>(src.data, kCoverSize);
	if (at < kHeader || size <= 0 || qsizetype(at) + size > src.data.size())
		return {};
	const QByteArray b = src.data.mid(at, size);
	ext = b.startsWith("\xff\xd8") ? "jpg" : b.startsWith("\x89PNG") ? "png" : b.startsWith("BM") ? "bmp" : "";
	return ext.isEmpty() ? QByteArray() : b;
}

// --------------------------------------------------------------------- writing

namespace {

// How the rows of the editor go onto O2Jam's measures. O2Jam has no offset and
// no stops, only tempo, and a sound can start on a row only, so both are made
// of short tempo changes. Every note keeps its time to the music.
struct Plan
{
	Timing timing;
	double begin = 0.;	 // time of row 0
	int shift = 0;		 // rows put before it
	double leadRow = 0.; // seconds each of them takes
	std::vector<std::pair<int, float>> bpms;
	int songRow = -1;
	double songAt = 0.;

	int rowOf(double time) const
	{
		if (songRow >= 0 && std::abs(time - songAt) < 1e-6)
			return songRow;
		if (shift && time < begin)
			return std::max(0, shift - int(std::lround((begin - time) / leadRow)));
		return shift + std::max(0, int(std::lround(timing.rowAt(time))));
	}
	double start() const { return begin - shift * leadRow; }
};

bool
MakePlan(const Simfile& f, double first, double song, const std::set<int>& noteRows, Plan& p, QString& error)
{
	for (const auto& b : f.bpms)
		if (b.bpm <= 0.) {
			error = T("O2Jam nie zna ujemnego BPM.", "O2Jam has no negative BPM.");
			return false;
		}
	for (const auto* v : { &f.stops, &f.delays })
		for (const auto& s : *v)
			if (s.sec < 0.) {
				error = T("O2Jam nie zna ujemnych stopów.", "O2Jam has no negative stops.");
				return false;
			}
	constexpr double kExact = 5e-5;
	auto rowTime = [](double bpm) { return 60. / bpm / kRowsPerBeat; };
	p.timing.build(f);
	p.begin = p.timing.timeAt(0);
	p.songAt = song;
	std::map<int, double> at; // rows where the tempo can change, and their times
	at[0] = p.begin;
	if (first < p.begin - kExact) {
		// music before the first row: measures in front of it, in the song's
		// tempo or a hair off it, so that the music starts on a row
		const double back = p.begin - (song < p.begin - kExact ? song : first);
		const double usual = rowTime(p.timing.bpmAt(0));
		const int rows = std::max(1, int(std::lround(back / usual)));
		p.leadRow = back / rows;
		const int all = int(std::ceil((p.begin - first) / p.leadRow - 1e-6));
		p.shift = (all + kRowsPerMeasure - 1) / kRowsPerMeasure * kRowsPerMeasure;
	}
	if (song < p.begin - kExact)
		p.songRow = p.shift - int(std::lround((p.begin - song) / p.leadRow));
	else {
		// the row nearest to where the music starts; what is left goes into the
		// rows around it, best where no note is
		const double exact = p.timing.rowAt(song);
		int row = int(std::lround(exact));
		if (std::abs(p.timing.timeAt(row) - song) > kExact) {
			row = std::max(row, 1);
			const int other = exact > row ? row + 1 : row - 1;
			if (noteRows.count(row) && other > 0 && !noteRows.count(other))
				row = other;
			at[row - 1] = p.timing.timeAt(row - 1);
			at[row] = song;
			at[row + 1] = p.timing.timeAt(row + 1);
		}
		p.songRow = p.shift + row;
	}
	auto knot = [&](int row) {
		if (row > 0)
			at.emplace(row, p.timing.timeAt(row));
	};
	std::set<int> own; // rows with a tempo of their own
	for (const auto& b : f.bpms) {
		knot(b.row);
		own.insert(b.row);
	}
	for (const auto& s : f.stops) {
		knot(s.row);
		knot(s.row + 1);
	}
	for (const auto& s : f.delays) {
		knot(s.row - 1);
		knot(s.row);
	}
	for (const auto& [row, rows] : f.warps) {
		knot(row);
		knot(row + rows);
	}
	if (p.shift)
		p.bpms.emplace_back(0, float(60. / p.leadRow / kRowsPerBeat));
	float last = 0.f;
	for (auto it = at.begin(); it != at.end(); ++it) {
		const auto next = std::next(it);
		const double usual = p.timing.bpmAt(it->first);
		double bpm = usual;
		if (next != at.end()) {
			const double sec = next->second - it->second;
			if (sec < -1e-9) {
				error = T("Tempo w okolicy taktu %1 nie da się zapisać w .ojn.",
						  "The tempo around measure %1 can't be written to an .ojn.")
						  .arg(it->first / kRowsPerMeasure);
				return false;
			}
			bpm = sec > 1e-9 ? (next->first - it->first) * 60. / kRowsPerBeat / sec : kJumpBpm;
			if (std::abs(bpm / usual - 1.) < 1e-7)
				bpm = usual;
		}
		const float v = bpm >= kJumpBpm ? kJumpWritten : float(bpm);
		// a jump to the end of the chart has no tempo after it
		const bool over = last == kJumpWritten && next == at.end() && !own.count(it->first) &&
						  (noteRows.empty() || *noteRows.rbegin() < it->first);
		if ((v != last && !over) || own.count(it->first))
			p.bpms.emplace_back(p.shift + it->first, v);
		last = v;
	}
	return true;
}

struct Cell
{
	int row;
	int channel;
	quint32 raw;
};

quint32
Raw(int key, int type)
{
	return quint32(key & 0xffffff) | quint32((key >> 24 & 1) * 4 + type) << 24;
}

struct Written
{
	QByteArray bytes;
	int events = 0, notes = 0, measures = 0, packages = 0;
};

Written
WriteCells(const std::vector<Cell>& cells, const Plan& p, const QMap<int, double>& lengths)
{
	Written w;
	int lastRow = 0;
	for (const auto& c : cells)
		lastRow = std::max(lastRow, c.row);
	for (const auto& [row, bpm] : p.bpms)
		lastRow = std::max(lastRow, row);
	const int before = p.shift / kRowsPerMeasure;
	std::vector<double> start{ 0. };
	while (start.back() <= lastRow + 1)
		start.push_back(start.back() +
						kRowsPerMeasure * lengths.value(int(start.size()) - 1 - before, 1.));
	const int last = int(start.size()) - 2;
	struct Box
	{
		std::vector<std::pair<int, quint32>> cells;
	};
	std::map<std::pair<int, int>, Box> boxes;
	auto put = [&](int row, int channel, quint32 raw) {
		const auto it = std::upper_bound(start.begin(), start.end(), row + 0.26);
		const int m = std::clamp(int(it - start.begin()) - 1, 0, last);
		boxes[{ m, channel }].cells.emplace_back(row, raw);
		w.measures = std::max(w.measures, m);
	};
	for (const auto& [row, bpm] : p.bpms) {
		quint32 raw;
		memcpy(&raw, &bpm, 4);
		put(row, 1, raw);
	}
	for (const auto& c : cells)
		put(c.row, c.channel, c.raw);
	for (auto it = lengths.begin(); it != lengths.end(); ++it)
		if (it.key() + before <= w.measures) {
			const float v = float(it.value());
			quint32 raw;
			memcpy(&raw, &v, 4);
			boxes[{ it.key() + before, 0 }].cells = { { -1, raw } };
		}
	for (const auto& [at, box] : boxes) {
		const double from = start[size_t(at.first)], rows = start[size_t(at.first) + 1] - from;
		int count = 0;
		auto fits = [&](int n, double off) {
			for (const auto& [row, raw] : box.cells) {
				const double i = (row - from) / rows * n;
				if (std::lround(i) >= n || std::abs(i - std::round(i)) * rows / n > off)
					return false;
			}
			return true;
		};
		if (at.second == 0)
			count = 1;
		const int whole = int(std::lround(rows));
		for (int n = 1; !count && n <= whole; n++)
			if (whole % n == 0 && fits(n, 0.02))
				count = n;
		// measures of an odd length: any grid that ends up on the same rows
		for (int n = 192; !count && n <= 3840; n *= 2)
			if (fits(n, 0.3))
				count = n;
		if (!count)
			count = 3840;
		std::vector<quint32> v(size_t(count), 0);
		for (const auto& [row, raw] : box.cells) {
			const long i = at.second == 0 ? 0 : std::lround((row - from) / rows * count);
			v[size_t(std::clamp<long>(i, 0, count - 1))] = raw;
		}
		Add(w.bytes, qint32(at.first));
		Add(w.bytes, qint16(at.second));
		Add(w.bytes, qint16(count));
		w.bytes.append(reinterpret_cast<const char*>(v.data()), qsizetype(v.size()) * 4);
		w.packages++;
	}
	return w;
}

Written
WriteChart(const Chart& c, const QVector<O2Sound>& sounds, const O2Source* src, const Plan& p, O2Report& report)
{
	// a note with a number the bank doesn't have makes no sound
	auto heard = [&](int key) { return src && src->samples.contains(O2Sound{ 0., key }.id()); };
	int silent = 1;
	if (src) {
		std::map<int, int> used;
		for (const auto& s : sounds)
			if (s.channel < 9 && !src->samples.contains(s.id()))
				used[s.key]++;
		int most = 0;
		for (const auto& [key, n] : used)
			if (n > most) {
				most = n;
				silent = key;
			}
		while (heard(silent))
			silent++;
	}
	// The song must sound the way it did. A note plays the sound that was there
	// in its row, and sounds left without a note play by themselves.
	std::map<int, std::vector<int>> loose;
	for (const auto& s : sounds)
		if (s.channel < 9 && src && src->plays(s))
			loose[p.rowOf(s.time)].push_back(s.key);
	struct Out
	{
		int row, end, col, key;
	};
	std::vector<Out> notes;
	auto jumped = [&](int row) { return !src && row > 0 && p.timing.timeAt(row + 1) - p.timing.timeAt(row) < 1e-9; };
	for (const auto& n : c.notes) {
		if (n.type == NoteType::Mine || n.type == NoteType::Fake || n.type == NoteType::Keysound ||
			n.col > 6 || jumped(n.row)) {
			report.dropped++;
			continue;
		}
		report.rolls += n.type == NoteType::Roll;
		int key = n.key;
		if (src && key >= 0 && heard(key)) {
			auto& l = loose[p.shift + n.row];
			const auto it = std::find(l.begin(), l.end(), key);
			if (it != l.end())
				l.erase(it);
			else
				key = -1;
		} else if (!src)
			key = -1;
		notes.push_back({ p.shift + n.row, p.shift + (n.isLong() ? n.end : n.row), n.col, key });
	}
	for (auto& n : notes)
		if (n.key < 0) {
			auto& l = loose[n.row];
			n.key = l.empty() ? silent : l.front();
			if (!l.empty())
				l.erase(l.begin());
		}
	std::vector<Cell> cells;
	std::set<std::pair<int, int>> taken;
	for (const auto& n : notes)
		taken.insert({ n.row, n.col + 2 });
	Written w;
	int events = 0, count = 0;
	for (const auto& n : notes) {
		int end = n.end;
		while (end > n.row && taken.count({ end, n.col + 2 }))
			end--;
		const bool held = end > n.row;
		cells.push_back({ n.row, n.col + 2, Raw(n.key, held ? 2 : 0) });
		count++;
		if (held) {
			taken.insert({ end, n.col + 2 });
			cells.push_back({ end, n.col + 2, Raw(n.key, 3) });
			count++;
		}
	}
	auto play = [&](int row, int channel, quint32 raw) {
		while (!taken.insert({ row, channel }).second)
			channel++;
		cells.push_back({ row, channel, raw });
		events++;
	};
	for (const auto& s : sounds)
		if (s.channel > 8)
			play(p.rowOf(s.time), s.channel, Raw(s.key, s.type));
	for (const auto& [row, keys] : loose)
		for (const int key : keys)
			play(row, 9, Raw(key, 0));
	w = WriteCells(cells, p, src ? src->lengths : QMap<int, double>());
	w.notes = count;
	w.events = count + events;
	return w;
}

// the tempo the song is in most of the time
double
MainBpm(const Simfile& f, double end)
{
	std::map<double, double> sec;
	const Timing t(f);
	for (int i = 0; i < f.bpms.size(); i++) {
		const double from = t.timeAt(f.bpms[i].row);
		const double to = i + 1 < f.bpms.size() ? t.timeAt(f.bpms[i + 1].row) : std::max(end, from + 1e-3);
		sec[f.bpms[i].bpm] += std::max(0., to - from);
	}
	double best = 120., most = -1.;
	for (const auto& [bpm, s] : sec)
		if (s > most && bpm < kJumpBpm) {
			most = s;
			best = bpm;
		}
	return best;
}

} // namespace

bool
PlanO2Save(const Simfile& f, O2Job& job, QString& error)
{
	const auto& src = *f.o2;
	job = O2Job();
	for (const auto& c : f.charts)
		if (c.stepsType != "kb7-single") {
			error = T("W .ojn mieszczą się tylko charty 7K, a w utworze jest też %1. Usuń go albo "
					  "zapisz całość jako .sm.",
					  "An .ojn holds 7K charts only, and there is a %1 chart here. Delete it or save "
					  "everything as .sm.")
					  .arg(FindStyle(c.stepsType) ? QString::fromLatin1(FindStyle(c.stepsType)->name)
												  : c.stepsType);
			return false;
		}
	if (f.charts.isEmpty()) {
		error = T("Nie ma czego zapisać: utwór nie ma chartu.", "Nothing to save: there is no chart.");
		return false;
	}
	for (int i = 0; i < kO2Slots; i++) {
		job.slot[i].level = src.level[i];
		// charts with another tempo stay as they are
		job.slot[i].keep = !(src.slotBits & 1 << i) && !Block(src.data, i).isEmpty();
	}
	for (const auto& c : f.charts) {
		const int i = O2SlotOf(c.difficulty);
		if (job.slot[i].chart || job.slot[i].keep) {
			error = T("Dwa charty chcą być %1. W .ojn jest po jednym: Easy to EX, Medium to NX, Hard "
					  "to HX. Zmień trudność jednego w zakładce Charty.",
					  "Two charts want to be %1. An .ojn has one of each: Easy is EX, Medium is NX, "
					  "Hard is HX. Change the difficulty of one on the Charts page.")
					  .arg(QLatin1String(O2SlotName(i)));
			return false;
		}
		job.slot[i].chart = &c;
		job.slot[i].level = c.meter;
	}
	// a chart that was stored more than once still is
	for (const auto& c : f.charts)
		for (int i = 0; i < kO2Slots; i++)
			if (c.slotBits & 1 << O2SlotOf(c.difficulty) && c.slotBits & 1 << i && !job.slot[i].chart)
				job.slot[i].chart = &c;
	return true;
}

bool
WriteOjn(const Simfile& f, const O2Job& job, QByteArray& out, QString& error, O2Report* report)
{
	const O2Source* src = f.o2.get();
	O2Report local;
	const QVector<O2Sound> plain{ { 0., 1 | 1 << 24 } }; // the only .ogg of the bank
	auto soundsOf = [&](int slot) -> const QVector<O2Sound>& {
		return !src ? plain : src->sounds[src->slotBits & 1 << slot ? slot : src->hardest()];
	};
	double first = 0., song = 0., lastNote = 0.;
	std::set<int> rows;
	const Timing timing(f);
	if (src)
		first = 1e9;
	for (int i = 0; i < kO2Slots; i++) {
		if (!job.slot[i].chart)
			continue;
		for (const auto& n : job.slot[i].chart->notes) {
			rows.insert(n.row);
			lastNote = std::max(lastNote, timing.timeAt(n.end));
		}
		for (const auto& s : soundsOf(i))
			if (!src || src->plays(s))
				first = std::min(first, s.time);
	}
	if (first > 1e8)
		first = timing.timeAt(0);
	song = !src ? 0. : src->song >= 0 ? src->songAt : first;
	Plan plan;
	if (!MakePlan(f, std::min(first, song), song, rows, plan, error))
		return false;

	QByteArray head = src ? src->data.left(kHeader) : QByteArray(kHeader, '\0');
	if (!src) {
		memcpy(head.data() + kSig, "ojn", 4);
		Put(head, kVersion, 2.9f);
	}
	if (job.id >= 0)
		Put(head, kId, qint32(job.id));
	auto text = [&](const char* tag, int at, int len, const QString& value) {
		if (!src || TagIn(src->tags, tag) != value)
			WriteText(head, at, len, value);
	};
	QString title = f.tag("TITLE");
	if (!src && !f.tag("SUBTITLE").isEmpty())
		title += ' ' + f.tag("SUBTITLE");
	text("TITLE", kTitle, 64, title);
	text("ARTIST", kArtist, 32, f.tag("ARTIST"));
	text("CREDIT", kNoter, 32, f.tag("CREDIT"));
	if (!job.bankName.isEmpty())
		WriteText(head, kBank, 32, job.bankName);
	int genre = job.genre;
	if (genre < 0 && (!src || TagIn(src->tags, "GENRE") != f.tag("GENRE"))) {
		genre = 10;
		for (int i = 0; i < O2Genres().size(); i++)
			if (O2Genres()[i].compare(f.tag("GENRE").trimmed(), Qt::CaseInsensitive) == 0)
				genre = i;
	}
	if (genre >= 0)
		Put(head, kGenre, qint32(genre));
	const bool sameTempo = src && f.offset == src->offset && f.bpms == src->bpms &&
						   f.warps == src->warps && f.stops.isEmpty() && f.delays.isEmpty();
	if (!sameTempo)
		Put(head, kBpm, float(MainBpm(f, std::max(lastNote, job.seconds))));

	QByteArray body;
	int at = kHeader;
	std::map<const Chart*, Written> done;
	for (int i = 0; i < kO2Slots; i++) {
		const auto& s = job.slot[i];
		QByteArray block;
		Put(head, kOffsets + 4 * i, qint32(at));
		if (s.keep && src)
			block = Block(src->data, i);
		else {
			Written w;
			if (s.chart) {
				// the same chart twice is the same bytes twice, and shown once
				const auto it = done.find(s.chart);
				w = it != done.end() ? it->second : WriteChart(*s.chart, soundsOf(i), src, plan, local);
				done[s.chart] = w;
			}
			block = w.bytes;
			Put(head, kLevel + 2 * i, qint16(std::clamp(s.level, 0, 32767)));
			Put(head, kEvents + 4 * i, qint32(w.events));
			Put(head, kNotes + 4 * i, qint32(w.notes));
			Put(head, kMeasures + 4 * i, qint32(w.measures));
			Put(head, kPackages + 4 * i, qint32(w.packages));
			const double end = std::max(lastNote, job.seconds) - plan.start();
			int sec = s.chart ? int(std::ceil(end)) : 0;
			if (src && s.chart)
				sec = std::max(sec, int(Get<qint32>(src->data, kTime + 4 * i)));
			Put(head, kTime + 4 * i, qint32(sec));
		}
		body += block;
		at += int(block.size());
	}
	Put(head, kOffsets + 12, qint32(at));
	if (!job.cover.isEmpty()) {
		Put(head, kCoverSize, qint32(job.cover.size()));
		Put(head, kThumbSize, qint32(job.thumb.size()));
		body += job.cover + job.thumb;
	} else if (src) {
		const auto from = Get<qint32>(src->data, kOffsets + 12);
		if (from >= kHeader)
			body += src->data.mid(from);
	}
	out = head + body;
	if (report)
		*report = local;
	return true;
}

QByteArray
WriteOjm(const QByteArray& ogg, const QString& name)
{
	QByteArray d("OMC\0", 4);
	Add(d, qint16(0)); // .wav samples
	Add(d, qint16(1)); // .ogg samples
	Add(d, qint32(20));
	Add(d, qint32(20));
	Add(d, qint32(20 + 36 + ogg.size()));
	QByteArray n = name.toLatin1().left(31);
	n.resize(32, '\0');
	d += n;
	Add(d, qint32(ogg.size()));
	return d + ogg;
}
