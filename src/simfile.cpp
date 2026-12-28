#include "simfile.h"

#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>
#include <algorithm>
#include <cmath>
#include <map>

static const signed char kBeat14Order[16] = { 7, 0, 1, 2, 3, 4, 5, 6,
											  8, 9, 10, 11, 12, 13, 14, 15 };

const std::vector<ChartStyle>&
ChartStyles()
{
	static const std::vector<ChartStyle> v{
		{ "kb7-single", "7K", 7, "wbwbwbw", nullptr },
		{ "kb7-nine", "9K", 9, "wbwbwbwbw", nullptr },
		{ "kb7-double10", "10K (5+5)", 10, "wbwbwwbwbw", nullptr },
		{ "kb7-double14", "14K DP", 16, "swbwbwbwwbwbwbws", nullptr },
		{ "dance-single", "4K", 4, "wbbw", nullptr },
		{ "dance-solo", "6K", 6, "wbwwbw", nullptr },
		{ "dance-double", "8K", 8, "wbbwwbbw", nullptr },
		{ "pump-single", "5K", 5, "wbwbw", nullptr },
		{ "bm-double7", "14K DP (bm-double7)", 16, "swbwbwbwwbwbwbws", kBeat14Order },
		{ "pnm-nine", "9K (pnm-nine)", 9, "wbwbwbwbw", nullptr },
	};
	return v;
}

const ChartStyle*
FindStyle(const QString& id)
{
	for (const auto& s : ChartStyles())
		if (id == QLatin1String(s.id))
			return &s;
	return nullptr;
}

const QStringList&
Difficulties()
{
	static const QStringList l{ "Beginner", "Easy",		 "Medium",
								"Hard",		"Challenge", "Edit" };
	return l;
}

int
Chart::noteCount() const
{
	int n = 0;
	for (const auto& t : notes)
		if (t.type != NoteType::Mine && t.type != NoteType::Fake &&
			t.type != NoteType::Keysound)
			n++;
	return n;
}

int
Chart::holdCount() const
{
	int n = 0;
	for (const auto& t : notes)
		if (t.isLong())
			n++;
	return n;
}

int
RowQuant(int row)
{
	const int r = ((row % kRowsPerMeasure) + kRowsPerMeasure) % kRowsPerMeasure;
	for (const int q : { 4, 8, 12, 16, 24, 32, 48, 64, 96 })
		if (r % (kRowsPerMeasure / q) == 0)
			return q;
	return 192;
}

// ----------------------------------------------------------------- escaping

QString
EscapeTag(const QString& s)
{
	QString o;
	for (int i = 0; i < s.size(); i++) {
		const QChar c = s[i];
		if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
			o += "\\/\\/";
			i++;
			continue;
		}
		if (c == '\\' || c == ':' || c == ';')
			o += '\\';
		o += c;
	}
	return o;
}

QString
UnescapeTag(const QString& s)
{
	QString o;
	for (int i = 0; i < s.size(); i++) {
		if (s[i] == '\\' && i + 1 < s.size())
			i++;
		o += s[i];
	}
	return o;
}

// ------------------------------------------------------------------ parsing

namespace {

struct RawTag
{
	QString name;
	QString value; // everything after the first ':', still escaped
};

// The same rules as the game's reader: comments count only between tags, and a
// '#' at the start of a line ends a tag that has no ';'
QVector<RawTag>
SplitTags(const QString& s)
{
	QVector<RawTag> out;
	const qsizetype n = s.size();
	qsizetype i = 0;
	while (i < n) {
		if (s[i] == '/' && i + 1 < n && s[i + 1] == '/') {
			while (i < n && s[i] != '\n')
				i++;
			continue;
		}
		if (s[i] != '#') {
			i++;
			continue;
		}
		i++;
		QString name, value;
		bool inValue = false;
		while (i < n) {
			const QChar c = s[i];
			if (c == '\\' && i + 1 < n) {
				(inValue ? value : name) += c;
				(inValue ? value : name) += s[i + 1];
				i += 2;
				continue;
			}
			if (c == ';') {
				i++;
				break;
			}
			if (c == '#') {
				const QString& cur = inValue ? value : name;
				qsizetype j = cur.size();
				while (j > 0 && (cur[j - 1] == ' ' || cur[j - 1] == '\t'))
					j--;
				if (j > 0 && (cur[j - 1] == '\n' || cur[j - 1] == '\r')) {
					value = value.trimmed();
					break; // missing ';'
				}
			}
			if (c == ':' && !inValue) {
				inValue = true;
				i++;
				continue;
			}
			(inValue ? value : name) += c;
			i++;
		}
		out.push_back({ name.trimmed().toUpper(), value });
	}
	return out;
}

QStringList
SplitParams(const QString& v)
{
	QStringList out;
	QString cur;
	for (int i = 0; i < v.size(); i++) {
		if (v[i] == '\\' && i + 1 < v.size()) {
			cur += v[i];
			cur += v[++i];
		} else if (v[i] == ':') {
			out << cur;
			cur.clear();
		} else
			cur += v[i];
	}
	out << cur;
	return out;
}

QString
StripComments(const QString& v)
{
	if (!v.contains("//"))
		return v;
	QString o;
	o.reserve(v.size());
	for (qsizetype i = 0; i < v.size(); i++) {
		if (v[i] == '/' && i + 1 < v.size() && v[i + 1] == '/') {
			while (i < v.size() && v[i] != '\n')
				i++;
			if (i < v.size())
				o += '\n';
		} else
			o += v[i];
	}
	return o;
}

int
BeatToRow(double beat)
{
	return int(std::lround(beat * kRowsPerBeat));
}

QVector<QPair<double, double>>
ParsePairs(const QString& v)
{
	QVector<QPair<double, double>> out;
	for (const auto& part : StripComments(v).split(',')) {
		const auto kv = part.split('=');
		if (kv.size() != 2)
			continue;
		bool a = false, b = false;
		QString first = kv[0].trimmed();
		double scale = 1.;
		if (first.endsWith('r', Qt::CaseInsensitive)) {
			first.chop(1);
			scale = 1. / kRowsPerBeat;
		}
		const double x = first.toDouble(&a) * scale;
		const double y = kv[1].trimmed().toDouble(&b);
		if (a && b)
			out.push_back({ x, y });
	}
	return out;
}

void
ReadPauses(const QString& v, QVector<Pause>& out)
{
	out.clear();
	std::map<int, double> m;
	for (const auto& [beat, sec] : ParsePairs(v))
		if (sec != 0.)
			m[BeatToRow(beat)] += sec;
	for (const auto& [row, sec] : m)
		out.push_back({ row, sec });
}

void
ReadBpms(const QString& v, QVector<BpmChange>& out, QStringList& warnings)
{
	out.clear();
	std::map<int, double> m;
	bool negative = false;
	for (const auto& [beat, bpm] : ParsePairs(v)) {
		if (bpm == 0.)
			continue;
		if (bpm < 0.)
			negative = true;
		m[std::max(0, BeatToRow(beat))] = bpm;
	}
	for (const auto& [row, bpm] : m)
		out.push_back({ row, bpm });
	if (negative)
		warnings << "negative-bpm";
	if (out.isEmpty())
		out.push_back({ 0, 120. });
	out[0].row = 0;
}

void
ReadNotes(const QString& raw, Chart& c, QStringList& warnings)
{
	const QString data = StripComments(raw);
	c.notes.clear();
	const auto* style = FindStyle(c.stepsType);
	c.cols = style ? style->cols : 0;
	std::map<int, int> open; // column -> index of a hold without its end yet
	int measure = 0;
	bool broken = false;
	for (const auto& block : data.split(',')) {
		if (block.isEmpty())
			continue; // the game skips these without moving on
		QStringList lines;
		for (const auto& l : block.split('\n')) {
			const auto t = l.trimmed();
			if (!t.isEmpty())
				lines << t;
		}
		for (int i = 0; i < lines.size(); i++) {
			const int row =
			  BeatToRow((measure + double(float(i) / float(lines.size()))) * 4.);
			const QString& l = lines[i];
			int col = 0;
			for (int p = 0; p < l.size(); p++) {
				const QChar ch = l[p];
				if (c.cols && col >= c.cols)
					break;
				Note n;
				n.row = n.end = row;
				n.col = quint8(std::min(col, 255));
				bool put = true;
				if (ch == '1')
					n.type = NoteType::Tap;
				else if (ch == '2')
					n.type = NoteType::Hold;
				else if (ch == '4')
					n.type = NoteType::Roll;
				else if (ch == 'M')
					n.type = NoteType::Mine;
				else if (ch == 'L')
					n.type = NoteType::Lift;
				else if (ch == 'F')
					n.type = NoteType::Fake;
				else if (ch == 'K')
					n.type = NoteType::Keysound;
				else
					put = false;
				if (ch == '3') {
					const auto it = open.find(col);
					if (it != open.end()) {
						c.notes[it->second].end = row;
						open.erase(it);
					}
				}
				if (p + 1 < l.size() && l[p + 1] == '[') {
					const auto close = l.indexOf(']', p);
					if (close > 0) {
						n.key = l.mid(p + 2, close - p - 2).toInt();
						c.keysounds = true;
						p = int(close);
					}
				}
				if (put) {
					// a hold that never ended before the next note of its lane
					if (const auto it = open.find(col); it != open.end()) {
						c.notes[it->second].type = NoteType::Tap;
						open.erase(it);
						broken = true;
					}
					if (n.isLong())
						open[col] = int(c.notes.size());
					c.notes.push_back(n);
				}
				col++;
			}
			if (!style)
				c.cols = std::max(c.cols, col);
		}
		measure++;
	}
	for (const auto& [col, i] : open) {
		c.notes[i].type = NoteType::Tap;
		broken = true;
	}
	for (auto& n : c.notes)
		if (n.isLong() && n.end <= n.row) {
			n.type = NoteType::Tap;
			n.end = n.row;
			broken = true;
		}
	std::sort(c.notes.begin(), c.notes.end());
	c.notes.erase(std::unique(c.notes.begin(),
							  c.notes.end(),
							  [](const Note& a, const Note& b) {
								  return a.row == b.row && a.col == b.col;
							  }),
				  c.notes.end());
	if (c.cols < 1)
		c.cols = 4;
	if (broken)
		warnings << "open-hold";
}

QString
WriteNotes(const Chart& c, const char* nl)
{
	struct Cell
	{
		int row;
		int col;
		char ch;
		int key;
	};
	std::vector<Cell> cells;
	cells.reserve(size_t(c.notes.size()) * 2);
	for (const auto& n : c.notes) {
		char ch = '1';
		switch (n.type) {
			case NoteType::Tap: ch = '1'; break;
			case NoteType::Hold: ch = '2'; break;
			case NoteType::Roll: ch = '4'; break;
			case NoteType::Mine: ch = 'M'; break;
			case NoteType::Lift: ch = 'L'; break;
			case NoteType::Fake: ch = 'F'; break;
			case NoteType::Keysound: ch = 'K'; break;
		}
		cells.push_back({ n.row, n.col, ch, n.key });
		if (n.isLong())
			cells.push_back({ n.end, n.col, '3', -1 });
	}
	std::sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) {
		return a.row != b.row ? a.row < b.row : a.col < b.col;
	});
	const int last = cells.empty() ? 0 : cells.back().row / kRowsPerMeasure;
	QString out;
	size_t i = 0;
	for (int m = 0; m <= last; m++) {
		if (m)
			out += QLatin1String(",") + nl;
		size_t j = i;
		int lines = 4;
		for (; j < cells.size() && cells[j].row / kRowsPerMeasure == m; j++) {
		}
		for (const int q : { 4, 8, 12, 16, 24, 32, 48, 64, 96, 192 }) {
			bool fits = true;
			for (size_t k = i; fits && k < j; k++)
				fits = (cells[k].row % kRowsPerMeasure) % (kRowsPerMeasure / q) == 0;
			lines = q;
			if (fits)
				break;
		}
		const int step = kRowsPerMeasure / lines;
		for (int l = 0; l < lines; l++) {
			const int row = m * kRowsPerMeasure + l * step;
			int col = 0;
			for (; i < j && cells[i].row == row; i++) {
				if (cells[i].col < col)
					continue; // two things in one place can't be written
				for (; col < cells[i].col; col++)
					out += '0';
				out += QLatin1Char(cells[i].ch);
				if (cells[i].key >= 0)
					out += '[' + QString::number(cells[i].key) + ']';
				col++;
			}
			for (; col < c.cols; col++)
				out += '0';
			out += nl;
		}
		i = j;
	}
	return out;
}

QString
Num(double v, int digits)
{
	return QString::number(v, 'f', digits);
}

QString
Beat(int row)
{
	return Num(double(row) / kRowsPerBeat, 6);
}

const char* const kTimingTags[] = { "OFFSET", "BPMS",	"STOPS",
									"FREEZES", "DELAYS", "WARPS" };

bool
IsTimingTag(const QString& n)
{
	for (const auto* t : kTimingTags)
		if (n == QLatin1String(t))
			return true;
	return false;
}

} // namespace

// ------------------------------------------------------------------ simfile

QString
Simfile::tag(const QString& name) const
{
	for (const auto& t : tags)
		if (t.first == name)
			return UnescapeTag(t.second);
	return {};
}

bool
Simfile::hasTag(const QString& name) const
{
	for (const auto& t : tags)
		if (t.first == name)
			return true;
	return false;
}

void
Simfile::setTag(const QString& name, const QString& value)
{
	const QString v = EscapeTag(value);
	for (auto& t : tags)
		if (t.first == name) {
			t.second = v;
			return;
		}
	tags.push_back({ name, v });
}

void
Simfile::removeTag(const QString& name)
{
	tags.removeIf([&](const auto& t) { return t.first == name; });
}

Simfile
Simfile::createNew(const QString& title, const QString& artist, const QString& music)
{
	Simfile s;
	for (const char* t : { "TITLE", "SUBTITLE", "ARTIST", "GENRE", "CREDIT",
						   "BANNER", "BACKGROUND", "MUSIC", "OFFSET",
						   "SAMPLESTART", "SAMPLELENGTH", "SELECTABLE", "BPMS",
						   "STOPS" })
		s.tags.push_back({ QLatin1String(t), QString() });
	s.setTag("TITLE", title);
	s.setTag("ARTIST", artist);
	s.setTag("MUSIC", music);
	s.setTag("SELECTABLE", "YES");
	s.setTag("SAMPLELENGTH", "15");
	Chart c;
	s.charts.push_back(c);
	return s;
}

bool
Simfile::load(const QString& path, QString& error, QStringList& warnings)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) {
		error = f.errorString();
		return false;
	}
	return parse(f.readAll(),
				 QFileInfo(path).suffix().compare("ssc", Qt::CaseInsensitive) == 0,
				 error,
				 warnings);
}

bool
Simfile::parse(const QByteArray& data, bool ssc, QString& error, QStringList& warnings)
{
	QStringDecoder utf8(QStringDecoder::Utf8);
	QString text = utf8(data);
	if (utf8.hasError()) {
		QStringDecoder sjis("Shift_JIS");
		QString t;
		bool ok = false;
		if (sjis.isValid()) {
			t = sjis(data);
			ok = !sjis.hasError();
		}
		text = ok ? t : QString::fromLatin1(data);
		warnings << "encoding";
	}
	text.replace("\r\n", "\n");
	text.replace('\r', '\n');

	*this = Simfile();
	bool any = false;
	Chart cur;
	bool inChart = false;
	QString notes;
	auto finish = [&] {
		if (!inChart)
			return;
		if (cur.stepsType.isEmpty())
			cur.stepsType = "kb7-single";
		ReadNotes(notes, cur, warnings);
		charts.push_back(cur);
		inChart = false;
	};
	for (const auto& t : SplitTags(text)) {
		any = true;
		if (ssc && t.name == "NOTEDATA") {
			finish();
			cur = Chart();
			cur.stepsType.clear();
			cur.difficulty = "Edit";
			notes.clear();
			inChart = true;
			continue;
		}
		if (ssc && inChart) {
			if (t.name == "STEPSTYPE")
				cur.stepsType = t.value.trimmed();
			else if (t.name == "DESCRIPTION")
				cur.description = UnescapeTag(t.value);
			else if (t.name == "DIFFICULTY")
				cur.difficulty = t.value.trimmed();
			else if (t.name == "METER")
				cur.meter = t.value.trimmed().toInt();
			else if (t.name == "RADARVALUES")
				cur.radar = t.value.trimmed();
			else if (t.name == "NOTES" || t.name == "NOTES2") {
				notes = t.value;
				finish();
			} else {
				if (t.name == "BPMS")
					warnings << "split-timing";
				cur.tags.push_back({ t.name, t.value });
			}
			continue;
		}
		if (t.name == "NOTES" || t.name == "NOTES2") {
			const auto p = SplitParams(t.value);
			if (p.size() < 6)
				continue;
			Chart c;
			c.stepsType = p[0].trimmed();
			c.description = UnescapeTag(p[1].trimmed());
			c.difficulty = p[2].trimmed();
			c.meter = p[3].trimmed().toInt();
			c.radar = p[4].trimmed();
			ReadNotes(p[5], c, warnings);
			charts.push_back(c);
			continue;
		}
		if (t.name == "OFFSET")
			offset = t.value.trimmed().toDouble();
		else if (t.name == "BPMS")
			ReadBpms(t.value, bpms, warnings);
		else if (t.name == "STOPS" || t.name == "FREEZES")
			ReadPauses(t.value, stops);
		else if (t.name == "DELAYS")
			ReadPauses(t.value, delays);
		else if (t.name == "WARPS") {
			for (const auto& [beat, len] : ParsePairs(t.value))
				if (len > 0.)
					warps.push_back({ BeatToRow(beat), BeatToRow(len) });
		}
		if (t.name == "FREEZES")
			tags.push_back({ "STOPS", QString() });
		else
			tags.push_back({ t.name, t.value });
	}
	finish();
	for (auto& c : charts) {
		for (const auto& d : Difficulties())
			if (c.difficulty.compare(d, Qt::CaseInsensitive) == 0)
				c.difficulty = d;
		if (!Difficulties().contains(c.difficulty))
			c.difficulty = "Edit";
	}
	warnings.removeDuplicates();
	if (!any) {
		error = "empty";
		return false;
	}
	return true;
}

QByteArray
Simfile::toBytes(bool ssc) const
{
	const char* nl = "\n";
	QString o;
	auto pauses = [&](const QVector<Pause>& v) {
		QStringList l;
		for (const auto& p : v)
			l << Beat(p.row) + '=' + Num(p.sec, 6);
		return l.join(QLatin1String(",") + nl);
	};
	auto timing = [&](const QString& name) -> QString {
		if (name == "OFFSET")
			return Num(offset, 6);
		if (name == "BPMS") {
			QStringList l;
			for (const auto& b : bpms)
				l << Beat(b.row) + '=' + Num(b.bpm, 6);
			return l.join(QLatin1String(",") + nl);
		}
		if (name == "STOPS")
			return pauses(stops);
		if (name == "DELAYS")
			return pauses(delays);
		QStringList l;
		for (const auto& w : warps)
			l << Beat(w.first) + '=' + Beat(w.second);
		return l.join(QLatin1String(",") + nl);
	};
	QStringList written;
	auto put = [&](const QString& name, const QString& value) {
		o += '#' + name + ':' + value + ';' + nl;
	};
	if (ssc && !hasTag("VERSION"))
		put("VERSION", "0.83");
	for (const auto& t : tags) {
		if (IsTimingTag(t.first)) {
			if (written.contains(t.first))
				continue;
			written << t.first;
			put(t.first, timing(t.first));
		} else if (!ssc && t.first == "VERSION") {
			continue;
		} else
			put(t.first, t.second);
	}
	// timing the file had no tag for
	if (!written.contains("OFFSET"))
		put("OFFSET", timing("OFFSET"));
	if (!written.contains("BPMS"))
		put("BPMS", timing("BPMS"));
	if (!written.contains("STOPS"))
		put("STOPS", timing("STOPS"));
	if (!written.contains("DELAYS") && !delays.isEmpty())
		put("DELAYS", timing("DELAYS"));
	if (!written.contains("WARPS") && !warps.isEmpty())
		put("WARPS", timing("WARPS"));

	for (const auto& c : charts) {
		const char* tagName = c.keysounds ? "NOTES2" : "NOTES";
		if (ssc) {
			o += QString(nl) + "#NOTEDATA:;" + nl;
			put("STEPSTYPE", c.stepsType);
			put("DESCRIPTION", EscapeTag(c.description));
			put("DIFFICULTY", c.difficulty);
			put("METER", QString::number(c.meter));
			put("RADARVALUES", c.radar);
			for (const auto& t : c.tags)
				put(t.first, t.second);
			o += '#' + QLatin1String(tagName) + ':' + nl + WriteNotes(c, nl) + ';' + nl;
		} else {
			o += QString(nl) + '#' + tagName + ':' + nl;
			o += "     " + c.stepsType + ':' + nl;
			o += "     " + EscapeTag(c.description) + ':' + nl;
			o += "     " + c.difficulty + ':' + nl;
			o += "     " + QString::number(c.meter) + ':' + nl;
			o += "     " + c.radar + ':' + nl;
			o += WriteNotes(c, nl) + ';' + nl;
		}
	}
	return o.toUtf8();
}

// ------------------------------------------------------------------- timing

void
Timing::build(const Simfile& s)
{
	struct Event
	{
		double bpm = 0.;
		double stop = 0.;
		double delay = 0.;
	};
	std::map<int, Event> ev;
	for (const auto& b : s.bpms)
		ev[b.row].bpm = b.bpm;
	for (const auto& p : s.stops)
		ev[p.row].stop += p.sec;
	for (const auto& p : s.delays)
		ev[p.row].delay += p.sec;
	for (const auto& w : s.warps) {
		ev[w.first];
		ev[w.first + w.second];
	}
	auto warped = [&](int row) {
		for (const auto& w : s.warps)
			if (row >= w.first && row < w.first + w.second)
				return true;
		return false;
	};
	segs_.clear();
	double bpm = s.bpms.isEmpty() ? 120. : s.bpms[0].bpm;
	double time = -s.offset;
	double last = 0., spr = 0.;
	if (ev.empty() || ev.begin()->first > 0)
		ev[0];
	bool first = true;
	for (const auto& [row, e] : ev) {
		if (!first)
			time += (row - last) * spr;
		if (e.bpm != 0.)
			bpm = e.bpm;
		Seg g;
		g.row = row;
		g.arrive = time;
		g.note = time + e.delay;
		time += e.delay + e.stop;
		g.leave = time;
		g.bpm = bpm;
		spr = warped(row) ? 0. : 60. / bpm / kRowsPerBeat;
		g.spr = spr;
		segs_.push_back(g);
		last = row;
		first = false;
	}
}

double
Timing::timeAt(double row) const
{
	auto it = std::upper_bound(segs_.begin(),
							   segs_.end(),
							   row + 1e-7,
							   [](double r, const Seg& g) { return r < g.row; });
	if (it == segs_.begin()) {
		const auto& g = segs_.front();
		return g.arrive + (row - g.row) * (60. / g.bpm / kRowsPerBeat);
	}
	--it;
	if (std::abs(row - it->row) < 1e-6)
		return it->note;
	return it->leave + (row - it->row) * it->spr;
}

double
Timing::rowAt(double time) const
{
	auto it = std::upper_bound(segs_.begin(),
							   segs_.end(),
							   time,
							   [](double t, const Seg& g) { return t < g.arrive; });
	if (it == segs_.begin()) {
		const auto& g = segs_.front();
		return g.row + (time - g.arrive) / (60. / g.bpm / kRowsPerBeat);
	}
	--it;
	if (time <= it->leave || it->spr <= 0.)
		return it->row;
	return it->row + (time - it->leave) / it->spr;
}

double
Timing::bpmAt(double row) const
{
	double b = segs_.front().bpm;
	for (const auto& g : segs_) {
		if (g.row > row + 1e-7)
			break;
		b = g.bpm;
	}
	return b;
}
