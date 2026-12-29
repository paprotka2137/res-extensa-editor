#include "patch.h"
#include "document.h"

#include <QJsonArray>
#include <QRandomGenerator>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kMaxRow = 1 << 24;
constexpr int kMaxNotes = 300000, kMaxCharts = 100, kMaxCols = 64, kMaxTags = 2000, kMaxEvents = 100000;
const QString kLocalTag = "MUSIC"; // never travels

bool
IntOf(const QJsonValue& v, int lo, int hi, int& out)
{
	const double d = v.toDouble(std::nan(""));
	if (!(d >= lo && d <= hi) || d != std::floor(d))
		return false;
	out = int(d);
	return true;
}

bool
UidOf(const QJsonValue& v, quint32& out)
{
	const double d = v.toDouble(-1.);
	if (!(d >= 1. && d <= 4294967295.) || d != std::floor(d))
		return false;
	out = quint32(d);
	return true;
}

// ----- notes: row, length, lane + 64 * type, one after another

void
PutNotes(QJsonObject& o, const QVector<Note>& v)
{
	QJsonArray p, k;
	bool sounds = false;
	for (const auto& n : v) {
		p.append(n.row);
		p.append(n.end - n.row);
		p.append(int(n.col) + 64 * int(n.type));
		k.append(n.key);
		sounds = sounds || n.key != -1;
	}
	o["p"] = p;
	if (sounds)
		o["k"] = k;
}

bool
GetNotes(const QJsonObject& o, QVector<Note>& v)
{
	const auto p = o["p"].toArray(), k = o["k"].toArray();
	if (p.size() % 3 || p.size() / 3 > kMaxNotes || (!k.isEmpty() && k.size() != p.size() / 3))
		return false;
	v.reserve(p.size() / 3);
	for (qsizetype i = 0; i < p.size(); i += 3) {
		Note n;
		int len = 0, kind = 0;
		if (!IntOf(p[i], 0, kMaxRow, n.row) || !IntOf(p[i + 1], 0, kMaxRow, len) ||
			!IntOf(p[i + 2], 0, 64 * int(NoteType::Keysound) + 63, kind))
			return false;
		n.col = quint8(kind % 64);
		n.type = NoteType(kind / 64);
		if (n.isLong() != (len > 0))
			return false;
		n.end = n.row + len;
		if (!k.isEmpty() && !IntOf(k[i / 3], -1, 1 << 30, n.key))
			return false;
		v.push_back(n);
	}
	std::sort(v.begin(), v.end());
	for (qsizetype i = 1; i < v.size(); i++)
		if (v[i].row == v[i - 1].row && v[i].col == v[i - 1].col)
			return false;
	return true;
}

// ----- tags

// a name that would break the file it is written to
bool
NameOk(const QString& s)
{
	return !s.isEmpty() && s.size() < 100 && !s.contains(':') && !s.contains(';') && !s.contains('\n');
}

// a value may not end its tag early, or it could bring in tags of its own
bool
ValueOk(const QString& s)
{
	if (s.contains("\n#"))
		return false;
	bool escaped = false;
	for (const QChar c : s) {
		if (c == ';' && !escaped)
			return false;
		escaped = c == '\\' && !escaped;
	}
	return !escaped;
}

QJsonArray
TagsToJson(const Tags& t, bool song)
{
	QJsonArray a;
	for (const auto& x : t)
		if ((!song || x.first != kLocalTag) && NameOk(x.first) && ValueOk(x.second))
			a.append(QJsonArray{ x.first, x.second });
	return a;
}

bool
TagOf(const QJsonValue& v, QString& name, QJsonValue& value)
{
	const auto a = v.toArray();
	if (a.size() != 2 || !a[0].isString())
		return false;
	name = a[0].toString();
	value = a[1];
	return NameOk(name);
}

bool
TagsFromJson(const QJsonValue& v, Tags& t)
{
	const auto a = v.toArray();
	if (!v.isArray() || a.size() > kMaxTags)
		return false;
	for (const auto& x : a) {
		QString name;
		QJsonValue value;
		if (!TagOf(x, name, value) || !value.isString() || !ValueOk(value.toString()))
			return false;
		t.push_back({ name, value.toString() });
	}
	return true;
}

// ----- the fields of a chart besides its notes

// texts that go between colons in an .sm, as they are
QString
Plain(const QString& s)
{
	QString o;
	for (const QChar c : s.left(1000))
		if (!QStringLiteral(":;#\\\r\n").contains(c))
			o += c;
	return o;
}
bool
FieldOk(const QString& s)
{
	return Plain(s) == s;
}

QJsonObject
InfoOf(const Chart& c)
{
	QJsonObject o;
	o["st"] = Plain(c.stepsType);
	o["name"] = c.description;
	o["diff"] = Plain(c.difficulty);
	o["meter"] = c.meter;
	o["radar"] = Plain(c.radar);
	o["tags"] = TagsToJson(c.tags, false);
	o["ks"] = c.keysounds;
	return o;
}

bool
SetInfo(Chart& c, const QJsonObject& o)
{
	for (auto it = o.begin(); it != o.end(); ++it) {
		const QString k = it.key();
		const QJsonValue v = it.value();
		if (k == "st" && v.isString() && FieldOk(v.toString()))
			c.stepsType = v.toString();
		else if (k == "name" && v.isString() && v.toString().size() < 10000)
			c.description = v.toString();
		else if (k == "diff" && v.isString() && FieldOk(v.toString()))
			c.difficulty = v.toString();
		else if (k == "radar" && v.isString() && FieldOk(v.toString()))
			c.radar = v.toString();
		else if (k == "ks" && v.isBool())
			c.keysounds = v.toBool();
		else if (k == "tags") {
			Tags t;
			if (!TagsFromJson(v, t))
				return false;
			c.tags = t;
		} else if (k != "meter" || !IntOf(v, -1000000, 1000000, c.meter))
			return false;
	}
	return true;
}

QJsonObject
ChartToJson(const Chart& c)
{
	QJsonObject o;
	o["uid"] = double(c.uid);
	o["cols"] = c.cols;
	o["info"] = InfoOf(c);
	PutNotes(o, c.notes);
	return o;
}

bool
ChartFromJson(const QJsonObject& o, Chart& c)
{
	if (!UidOf(o["uid"], c.uid) || !IntOf(o["cols"], 1, kMaxCols, c.cols) || !SetInfo(c, o["info"].toObject()) ||
		!GetNotes(o, c.notes))
		return false;
	return std::all_of(c.notes.begin(), c.notes.end(), [&](const Note& n) { return n.col < c.cols; });
}

// ----- lists by row

template<class List, class Value>
void
DiffRows(const List& a, const List& b, QMap<int, std::optional<double>>& out, Value value)
{
	QMap<int, double> x, y;
	for (const auto& e : a)
		x[e.row] = value(e);
	for (const auto& e : b)
		y[e.row] = value(e);
	for (auto it = x.begin(); it != x.end(); ++it)
		if (!y.contains(it.key()))
			out[it.key()] = std::nullopt;
	for (auto it = y.begin(); it != y.end(); ++it)
		if (!x.contains(it.key()) || x[it.key()] != it.value())
			out[it.key()] = it.value();
}

template<class List, class Make>
void
ApplyRows(List& l, const QMap<int, std::optional<double>>& p, Make make)
{
	if (p.isEmpty())
		return;
	l.removeIf([&](const auto& e) { return p.contains(e.row); });
	for (auto it = p.begin(); it != p.end(); ++it)
		if (it.value())
			l.push_back(make(it.key(), *it.value()));
	std::stable_sort(l.begin(), l.end(), [](const auto& a, const auto& b) { return a.row < b.row; });
}

template<class T>
QJsonArray
RowsToJson(const QMap<int, std::optional<T>>& m)
{
	QJsonArray a;
	for (auto it = m.begin(); it != m.end(); ++it) {
		a.append(it.key());
		a.append(it.value() ? QJsonValue(*it.value()) : QJsonValue());
	}
	return a;
}

bool
ValidBpm(double x)
{
	return std::isfinite(x) && std::abs(x) > 1e-4 && std::abs(x) < 1e8;
}

bool
ValidPause(double x)
{
	return std::isfinite(x) && std::abs(x) < 1e6;
}

template<class T, class Valid>
bool
RowsFromJson(const QJsonValue& v, QMap<int, std::optional<T>>& m, Valid valid)
{
	if (v.isUndefined())
		return true;
	const auto a = v.toArray();
	if (!v.isArray() || a.size() % 2 || a.size() > 2 * kMaxEvents)
		return false;
	for (qsizetype i = 0; i < a.size(); i += 2) {
		int row;
		if (!IntOf(a[i], 0, kMaxRow, row))
			return false;
		if (a[i + 1].isNull())
			m[row] = std::nullopt;
		else if (a[i + 1].isDouble() && valid(a[i + 1].toDouble()))
			m[row] = T(a[i + 1].toDouble());
		else
			return false;
	}
	return true;
}

Chart*
FindChart(Simfile& f, quint32 uid)
{
	for (auto& c : f.charts)
		if (c.uid == uid)
			return &c;
	return nullptr;
}

// Puts notes down and makes room for them the way Document::insert does: what
// they lie on goes, a hold they land in ends an eighth of a beat before them.
void
Put(QVector<Note>& v, const QVector<Note>& add, int cols)
{
	struct Last
	{
		qsizetype at = -1; // in `o`
		bool mine = false;
	} last[256];
	QVector<Note> o;
	o.reserve(v.size() + add.size());
	auto a = v.cbegin();
	auto b = add.cbegin();
	while (a != v.cend() || b != add.cend()) {
		const bool mine = a == v.cend() || (b != add.cend() && !(*a < *b));
		const Note n = mine ? *b++ : *a++;
		Last& l = last[n.col];
		if (mine && n.col >= cols)
			continue;
		if (l.at >= 0 && o[l.at].end >= n.row) {
			Note& p = o[l.at];
			if (mine) {
				p.end = n.row - kRowsPerBeat / 8;
				if (p.end <= p.row) {
					p.end = p.row;
					p.type = NoteType::Tap;
				}
			} else if (l.mine)
				continue;
		}
		l = { o.size(), mine };
		o.push_back(n);
	}
	v = o;
}
} // namespace

quint32
NewChartUid()
{
	return QRandomGenerator::global()->bounded(1u, 0xffffffffu);
}

bool
Patch::isEmpty() const
{
	return !changes();
}

int
Patch::changes() const
{
	int w = 0;
	if (offset || !bpms.isEmpty() || !stops.isEmpty() || !delays.isEmpty() || !warps.isEmpty())
		w |= Document::TimingChanged;
	if (!tags.isEmpty())
		w |= Document::InfoChanged;
	for (const auto& c : charts) {
		if (c.touchesNotes())
			w |= Document::NotesChanged;
		if (!c.info.isEmpty())
			w |= Document::InfoChanged;
	}
	if (!newCharts.isEmpty() || !goneCharts.isEmpty())
		w |= Document::ChartsChanged | Document::NotesChanged | Document::InfoChanged;
	return w;
}

Patch
Diff(const Simfile& a, const Simfile& b)
{
	Patch p;
	if (a.offset != b.offset)
		p.offset = b.offset;
	DiffRows(a.bpms, b.bpms, p.bpms, [](const BpmChange& e) { return e.bpm; });
	DiffRows(a.stops, b.stops, p.stops, [](const Pause& e) { return e.sec; });
	DiffRows(a.delays, b.delays, p.delays, [](const Pause& e) { return e.sec; });
	QMap<int, int> wa, wb;
	for (const auto& w : a.warps)
		wa[w.first] = w.second;
	for (const auto& w : b.warps)
		wb[w.first] = w.second;
	for (auto it = wa.begin(); it != wa.end(); ++it)
		if (!wb.contains(it.key()))
			p.warps[it.key()] = std::nullopt;
	for (auto it = wb.begin(); it != wb.end(); ++it)
		if (!wa.contains(it.key()) || wa[it.key()] != it.value())
			p.warps[it.key()] = it.value();

	if (a.tags != b.tags) {
		QMap<QString, QString> ta, tb;
		auto fill = [](const Tags& t, QMap<QString, QString>& m) {
			for (const auto& x : t)
				if (!m.contains(x.first)) // the first one counts
					m[x.first] = x.second;
			m.remove(kLocalTag);
		};
		fill(a.tags, ta);
		fill(b.tags, tb);
		for (const auto& x : a.tags)
			if (ta.contains(x.first) && !tb.contains(x.first)) {
				p.tags.push_back({ x.first, std::nullopt });
				ta.remove(x.first);
			}
		for (const auto& x : b.tags)
			if (tb.contains(x.first) && (!ta.contains(x.first) || ta[x.first] != tb[x.first])) {
				p.tags.push_back({ x.first, tb[x.first] });
				tb.remove(x.first);
			}
	}

	QMap<quint32, const Chart*> old;
	for (const auto& c : a.charts)
		old[c.uid] = &c;
	for (int i = 0; i < b.charts.size(); i++) {
		const Chart& y = b.charts[i];
		const Chart* x = old.take(y.uid);
		if (!x) {
			p.newCharts.push_back({ i, y });
			continue;
		}
		ChartPatch c;
		c.uid = y.uid;
		const QJsonObject ia = InfoOf(*x), ib = InfoOf(y);
		for (auto it = ib.begin(); it != ib.end(); ++it)
			if (ia[it.key()] != it.value())
				c.info[it.key()] = it.value();
		if (x->notes.constData() != y.notes.constData()) {
			auto m = x->notes.begin(), n = y.notes.begin();
			const auto me = x->notes.end(), ne = y.notes.end();
			while (m != me || n != ne) {
				if (n == ne || (m != me && *m < *n))
					c.gone.push_back({ m->row, m->col }), ++m;
				else if (m == me || *n < *m)
					c.put.push_back(*n), ++n;
				else {
					if (!(*m == *n))
						c.put.push_back(*n);
					++m, ++n;
				}
			}
		}
		if (!c.isEmpty())
			p.charts.push_back(c);
	}
	for (auto it = old.begin(); it != old.end(); ++it)
		p.goneCharts.push_back(it.key());
	return p;
}

void
Apply(Simfile& f, const Patch& p)
{
	if (p.offset)
		f.offset = *p.offset;
	auto bpms = p.bpms;
	if (bpms.contains(0) && !bpms[0])
		bpms.remove(0); // there is always a tempo at the start
	ApplyRows(f.bpms, bpms, [](int row, double x) { return BpmChange{ row, x }; });
	ApplyRows(f.stops, p.stops, [](int row, double x) { return Pause{ row, x }; });
	ApplyRows(f.delays, p.delays, [](int row, double x) { return Pause{ row, x }; });
	if (!p.warps.isEmpty()) {
		f.warps.removeIf([&](const auto& w) { return p.warps.contains(w.first); });
		for (auto it = p.warps.begin(); it != p.warps.end(); ++it)
			if (it.value())
				f.warps.push_back({ it.key(), *it.value() });
		std::sort(f.warps.begin(), f.warps.end());
	}
	for (const auto& t : p.tags) {
		if (!t.second) {
			f.removeTag(t.first);
			continue;
		}
		auto it = std::find_if(f.tags.begin(), f.tags.end(), [&](const auto& x) { return x.first == t.first; });
		if (it != f.tags.end())
			it->second = *t.second;
		else
			f.tags.push_back({ t.first, *t.second });
	}
	if (!p.goneCharts.isEmpty())
		f.charts.removeIf([&](const Chart& c) { return p.goneCharts.contains(c.uid); });
	for (const auto& c : p.newCharts)
		if (!FindChart(f, c.second.uid) && f.charts.size() < kMaxCharts)
			f.charts.insert(std::min(c.first, int(f.charts.size())), c.second);
	for (const auto& c : p.charts) {
		Chart* x = FindChart(f, c.uid);
		if (!x)
			continue; // somebody has deleted it
		SetInfo(*x, c.info);
		if (!c.gone.isEmpty()) {
			QSet<qint64> keys;
			for (const auto& g : c.gone)
				keys.insert(NoteKey(g.first, g.second));
			x->notes.removeIf([&](const Note& n) { return keys.contains(NoteKey(n)); });
		}
		if (!c.put.isEmpty())
			Put(x->notes, c.put, x->cols);
	}
}

QJsonObject
Patch::toJson() const
{
	QJsonObject o;
	if (offset)
		o["off"] = *offset;
	if (!bpms.isEmpty())
		o["bpms"] = RowsToJson(bpms);
	if (!stops.isEmpty())
		o["stops"] = RowsToJson(stops);
	if (!delays.isEmpty())
		o["delays"] = RowsToJson(delays);
	if (!warps.isEmpty())
		o["warps"] = RowsToJson(warps);
	if (!tags.isEmpty()) {
		QJsonArray a;
		for (const auto& t : tags)
			a.append(QJsonArray{ t.first, t.second ? QJsonValue(*t.second) : QJsonValue() });
		o["tags"] = a;
	}
	if (!charts.isEmpty()) {
		QJsonArray a;
		for (const auto& c : charts) {
			QJsonObject x;
			x["uid"] = double(c.uid);
			if (!c.gone.isEmpty()) {
				QJsonArray g;
				for (const auto& k : c.gone) {
					g.append(k.first);
					g.append(k.second);
				}
				x["g"] = g;
			}
			if (!c.put.isEmpty())
				PutNotes(x, c.put);
			if (!c.info.isEmpty())
				x["info"] = c.info;
			a.append(x);
		}
		o["charts"] = a;
	}
	if (!newCharts.isEmpty()) {
		QJsonArray a;
		for (const auto& c : newCharts) {
			QJsonObject x = ChartToJson(c.second);
			x["at"] = c.first;
			a.append(x);
		}
		o["new"] = a;
	}
	if (!goneCharts.isEmpty()) {
		QJsonArray a;
		for (const quint32 u : goneCharts)
			a.append(double(u));
		o["del"] = a;
	}
	return o;
}

bool
Patch::fromJson(const QJsonObject& o, Patch& p)
{
	p = Patch();
	if (o.contains("off")) {
		const double x = o["off"].toDouble(std::nan(""));
		if (!ValidPause(x))
			return false;
		p.offset = x;
	}
	if (!RowsFromJson(o["bpms"], p.bpms, ValidBpm) || !RowsFromJson(o["stops"], p.stops, ValidPause) ||
		!RowsFromJson(o["delays"], p.delays, ValidPause) ||
		!RowsFromJson(o["warps"], p.warps, [](double x) { return x >= 0. && x <= kMaxRow && x == std::floor(x); }))
		return false;
	const auto tags = o["tags"].toArray();
	if (tags.size() > kMaxTags)
		return false;
	for (const auto& t : tags) {
		QString name;
		QJsonValue v;
		if (!TagOf(t, name, v) || name == kLocalTag || !(v.isNull() || (v.isString() && ValueOk(v.toString()))))
			return false;
		p.tags.push_back({ name, v.isNull() ? std::nullopt : std::optional(v.toString()) });
	}
	const auto charts = o["charts"].toArray(), added = o["new"].toArray(), gone = o["del"].toArray();
	if (charts.size() > kMaxCharts || added.size() > kMaxCharts || gone.size() > kMaxCharts)
		return false;
	for (const auto& v : charts) {
		const auto x = v.toObject();
		ChartPatch c;
		if (!UidOf(x["uid"], c.uid) || !GetNotes(x, c.put))
			return false;
		const auto g = x["g"].toArray();
		if (g.size() % 2 || g.size() > 2 * kMaxNotes)
			return false;
		for (qsizetype i = 0; i < g.size(); i += 2) {
			int row, col;
			if (!IntOf(g[i], 0, kMaxRow, row) || !IntOf(g[i + 1], 0, kMaxCols, col))
				return false;
			c.gone.push_back({ row, col });
		}
		c.info = x["info"].toObject();
		Chart probe;
		if (!SetInfo(probe, c.info))
			return false;
		p.charts.push_back(c);
	}
	for (const auto& v : added) {
		Chart c;
		int at;
		if (!ChartFromJson(v.toObject(), c) || !IntOf(v.toObject()["at"], 0, kMaxCharts, at))
			return false;
		p.newCharts.push_back({ at, c });
	}
	for (const auto& v : gone) {
		quint32 uid;
		if (!UidOf(v, uid))
			return false;
		p.goneCharts.push_back(uid);
	}
	return true;
}

QJsonObject
SongToJson(const Simfile& f)
{
	QJsonObject o;
	o["tags"] = TagsToJson(f.tags, true);
	o["off"] = f.offset;
	auto rows = [](const auto& l, auto value) {
		QJsonArray a;
		for (const auto& e : l) {
			a.append(e.row);
			a.append(value(e));
		}
		return a;
	};
	o["bpms"] = rows(f.bpms, [](const BpmChange& e) { return e.bpm; });
	o["stops"] = rows(f.stops, [](const Pause& e) { return e.sec; });
	o["delays"] = rows(f.delays, [](const Pause& e) { return e.sec; });
	QJsonArray w, c;
	for (const auto& x : f.warps) {
		w.append(x.first);
		w.append(x.second);
	}
	o["warps"] = w;
	for (const auto& x : f.charts)
		c.append(ChartToJson(x));
	o["charts"] = c;
	return o;
}

bool
SongFromJson(const QJsonObject& o, Simfile& f)
{
	f = Simfile();
	Patch p;
	QJsonObject timing;
	for (const char* k : { "off", "bpms", "stops", "delays", "warps" })
		timing[k] = o[k];
	if (!TagsFromJson(o["tags"], f.tags) || !Patch::fromJson(timing, p) || !p.offset || !p.bpms.contains(0))
		return false;
	f.tags.removeIf([](const auto& t) { return t.first == kLocalTag; });
	Apply(f, p);
	const auto charts = o["charts"].toArray();
	if (charts.size() > kMaxCharts)
		return false;
	QSet<quint32> seen;
	for (const auto& v : charts) {
		Chart c;
		if (!ChartFromJson(v.toObject(), c) || seen.contains(c.uid))
			return false;
		seen.insert(c.uid);
		f.charts.push_back(c);
	}
	return true;
}
