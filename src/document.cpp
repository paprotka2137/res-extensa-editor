#include "document.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>

Document::Document(QObject* parent)
  : QObject(parent)
{
}

const Chart&
Document::chart() const
{
	static const Chart empty;
	return hasChart() ? sf_.charts[chart_] : empty;
}

void
Document::open(const Simfile& sf, const QString& path, bool dirty)
{
	shared_ = false;
	waiting_.clear();
	steps_.clear();
	undone_.clear();
	late_ = 0;
	sf_ = sf;
	for (auto& c : sf_.charts)
		if (!c.uid)
			c.uid = NewChartUid();
	path_ = path;
	open_ = true;
	chart_ = 0;
	// a file can hold several modes: start with a 7K chart when there is one
	for (int i = 0; i < sf_.charts.size(); i++)
		if (sf_.charts[i].stepsType == "kb7-single") {
			chart_ = i;
			break;
		}
	sel_.clear();
	regFrom_ = regTo_ = 0;
	undo_.clear();
	redo_.clear();
	editing_ = false;
	state_ = ++lastState_;
	savedState_ = dirty ? 0 : state_;
	timing_.build(sf_);
	emit changed(Everything);
}

void
Document::close()
{
	open(Simfile(), {}, false);
	open_ = false;
	emit changed(Everything);
}

void
Document::setPath(const QString& p)
{
	path_ = p;
	emit changed(InfoChanged);
}

void
Document::markSaved()
{
	savedState_ = state_;
	emit changed(InfoChanged);
}

void
Document::setChartIndex(int i)
{
	if (i == chart_ || i < 0 || i >= sf_.charts.size())
		return;
	chart_ = i;
	sel_.clear();
	emit changed(ChartsChanged | NotesChanged | SelectionChanged | InfoChanged);
}

// --------------------------------------------------------------------- undo

void
Document::begin(const QString& label)
{
	if (editing_)
		commit();
	before_ = { sf_, chart_, sel_, label, state_ };
	editing_ = true;
	touched_ = 0;
}

const QVector<Note>&
Document::notesBefore() const
{
	static const QVector<Note> none;
	const int c = before_.chart;
	return c >= 0 && c < before_.sf.charts.size() ? before_.sf.charts[c].notes : none;
}

void
Document::touch(int what)
{
	touched_ |= what;
	if (what & TimingChanged)
		timing_.build(sf_);
	emit changed(what);
}

Simfile&
Document::edit(int what)
{
	touched_ |= what;
	return sf_;
}

void
Document::commit()
{
	if (!editing_)
		return;
	editing_ = false;
	const int what = touched_;
	touched_ = 0;
	if (shared_) {
		commitShared(what);
		return;
	}
	if (!what)
		return;
	const bool onlyNotes = !(what & ~(NotesChanged | SelectionChanged));
	if (onlyNotes && hasChart() && chart_ == before_.chart &&
		before_.sf.charts[chart_].notes == sf_.charts[chart_].notes)
		return; // a drag that came back to where it began
	undo_.push_back(before_);
	if (undo_.size() > 1000)
		undo_.pop_front();
	redo_.clear();
	state_ = ++lastState_;
	if (what & TimingChanged)
		timing_.build(sf_);
	emit changed(what);
}

void
Document::restart()
{
	if (!editing_)
		return;
	sf_ = before_.sf;
	chart_ = before_.chart;
	if (touched_ & TimingChanged)
		timing_.build(sf_);
}

void
Document::rollback()
{
	if (!editing_)
		return;
	const int what = touched_;
	editing_ = false;
	touched_ = 0;
	if (shared_) {
		chart_ = before_.chart;
		sel_ = before_.sel;
		rebase(what | SelectionChanged);
		return;
	}
	apply(before_, what | SelectionChanged);
}

void
Document::apply(const State& s, int what)
{
	sf_ = s.sf;
	chart_ = std::clamp(s.chart, 0, std::max(0, int(sf_.charts.size()) - 1));
	sel_ = s.sel;
	state_ = s.id;
	timing_.build(sf_);
	emit changed(what);
}

void
Document::undo()
{
	if (editing_)
		commit();
	if (shared_ && !steps_.empty()) {
		undone_.push_back(steps_.back());
		steps_.pop_back();
		send(undone_.back().back);
		return;
	}
	if (shared_ || undo_.empty())
		return;
	const State s = undo_.back();
	undo_.pop_back();
	redo_.push_back({ sf_, chart_, sel_, s.label, state_ });
	apply(s, Everything & ~FileChanged & ~RegionChanged);
}

void
Document::redo()
{
	if (editing_)
		commit();
	if (shared_ && !undone_.empty()) {
		steps_.push_back(undone_.back());
		undone_.pop_back();
		send(steps_.back().forth);
		return;
	}
	if (shared_ || redo_.empty())
		return;
	const State s = redo_.back();
	redo_.pop_back();
	undo_.push_back({ sf_, chart_, sel_, s.label, state_ });
	apply(s, Everything & ~FileChanged & ~RegionChanged);
}

QString
Document::undoLabel() const
{
	return !canUndo() ? QString() : shared_ ? steps_.back().label : undo_.back().label;
}

QString
Document::redoLabel() const
{
	return !canRedo() ? QString() : shared_ ? undone_.back().label : redo_.back().label;
}

// ----------------------------------------------------------------- together

void
Document::startShared()
{
	if (editing_)
		commit();
	if (shared_ || !open_)
		return;
	// steps of undo are whole songs until now, from now on what they changed
	steps_.clear();
	undone_.clear();
	for (size_t i = 0; i < undo_.size(); i++) {
		const Simfile& a = undo_[i].sf;
		const Simfile& b = i + 1 < undo_.size() ? undo_[i + 1].sf : sf_;
		steps_.push_back({ undo_[i].label, Diff(a, b), Diff(b, a) });
	}
	undo_.clear();
	redo_.clear();
	agreed_ = sf_;
	waiting_.clear();
	late_ = 0;
	shared_ = true;
	emit changed(InfoChanged);
}

void
Document::stopShared()
{
	if (editing_)
		commit();
	if (!shared_)
		return;
	shared_ = false;
	waiting_.clear();
	Simfile at = sf_;
	for (int n = 0; !steps_.empty() && n < 200; n++) {
		Apply(at, steps_.back().back);
		undo_.push_front({ at, chart_, {}, steps_.back().label, ++lastState_ });
		steps_.pop_back();
	}
	steps_.clear();
	undone_.clear();
	redo_.clear();
	agreed_ = Simfile();
	emit changed(InfoChanged);
}

void
Document::commitShared(int what)
{
	Step s{ before_.label, Diff(before_.sf, sf_), {} };
	if (sf_.tag("MUSIC") != agreed_.tag("MUSIC")) {
		// the name of the file with the music is this computer's own
		agreed_.setTag("MUSIC", sf_.tag("MUSIC"));
		state_ = ++lastState_;
	}
	if (s.forth.isEmpty()) {
		if (what || late_)
			rebase(what);
		return;
	}
	s.back = Diff(sf_, before_.sf);
	steps_.push_back(s);
	if (steps_.size() > 1000)
		steps_.pop_front();
	undone_.clear();
	waiting_.push_back({ ++lastPatch_, s.forth });
	state_ = ++lastState_;
	rebase(what);
	emit localPatch(lastPatch_, s.forth);
}

void
Document::send(const Patch& p)
{
	waiting_.push_back({ ++lastPatch_, p });
	state_ = ++lastState_;
	// show the chart it happens in
	if (p.charts.size() == 1 && hasChart() && p.charts[0].uid != chart().uid)
		for (int i = 0; i < sf_.charts.size(); i++)
			if (sf_.charts[i].uid == p.charts[0].uid)
				setChartIndex(i);
	rebase(p.changes());
	emit localPatch(lastPatch_, p);
}

void
Document::applyShared(const Patch& p, quint64 id)
{
	if (!shared_)
		return;
	Apply(agreed_, p);
	if (id && !waiting_.isEmpty() && waiting_.front().first == id) {
		waiting_.pop_front(); // it is on screen already
		return;
	}
	state_ = ++lastState_;
	if (editing_)
		late_ |= p.changes(); // shown when the edit is over
	else
		rebase(p.changes());
}

void
Document::resync(const Simfile& agreed)
{
	if (!shared_)
		return;
	agreed_ = agreed;
	// the name of the music is this computer's own
	agreed_.setTag("MUSIC", sf_.tag("MUSIC"));
	state_ = ++lastState_;
	const int all = Everything & ~FileChanged & ~RegionChanged;
	if (editing_)
		late_ |= all;
	else
		rebase(all);
}

void
Document::takeOver()
{
	for (const auto& w : waiting_)
		Apply(agreed_, w.second);
	waiting_.clear();
}

// The song on screen anew from what is agreed and what is on its way
void
Document::rebase(int what)
{
	what |= late_;
	late_ = 0;
	const quint32 uid = hasChart() ? chart().uid : 0;
	const int cols = hasChart() ? chart().cols : 0;
	sf_ = agreed_;
	for (const auto& w : waiting_)
		Apply(sf_, w.second);
	int at = -1;
	for (int i = 0; i < sf_.charts.size(); i++)
		if (sf_.charts[i].uid == uid)
			at = i;
	if (at < 0) {
		at = std::clamp(chart_, 0, std::max(0, int(sf_.charts.size()) - 1));
		sel_.clear();
		what |= ChartsChanged | NotesChanged | InfoChanged | SelectionChanged;
	}
	if (at != chart_ || (hasChart() && chart().cols != cols))
		what |= ChartsChanged;
	chart_ = at;
	if (!sel_.isEmpty() && (what & NotesChanged)) {
		QSet<qint64> there;
		for (const auto& n : notes())
			if (sel_.contains(NoteKey(n)))
				there.insert(NoteKey(n));
		if (there.size() != sel_.size()) {
			sel_ = there;
			what |= SelectionChanged;
		}
	}
	if (what & TimingChanged)
		timing_.build(sf_);
	emit changed(what);
}

// -------------------------------------------------------------------- notes

static int
LowerBound(const QVector<Note>& v, int row, int col)
{
	Note n;
	n.row = row;
	n.col = quint8(col);
	return int(std::lower_bound(v.begin(), v.end(), n) - v.begin());
}

int
Document::find(int row, int col) const
{
	const auto& v = notes();
	const int i = LowerBound(v, row, col);
	return i < v.size() && v[i].row == row && v[i].col == col ? i : -1;
}

int
Document::covering(int row, int col) const
{
	const auto& v = notes();
	for (int i = LowerBound(v, row, col + 1) - 1; i >= 0; i--)
		if (v[i].col == col)
			return v[i].end >= row ? i : -1; // the nearest one before decides
	return -1;
}

// Makes room for n in its lane. A hold that n lands in ends an eighth of a
// beat before it, or turns into a tap when there is no room for that.
static void
MakeRoom(QVector<Note>& v, const Note& n)
{
	for (int i = 0; i < v.size();) {
		Note& o = v[i];
		if (o.row > n.end)
			break;
		if (o.col != n.col || o.end < n.row) {
			i++;
			continue;
		}
		if (o.row < n.row) {
			o.end = n.row - kRowsPerBeat / 8;
			if (o.end <= o.row) {
				o.end = o.row;
				o.type = NoteType::Tap;
			}
			i++;
			continue;
		}
		v.removeAt(i);
	}
}

void
Document::insert(Note n)
{
	if (!hasChart() || n.row < 0 || n.col >= cols())
		return;
	if (!n.isLong() || n.end <= n.row) {
		if (n.isLong())
			n.type = NoteType::Tap;
		n.end = n.row;
	}
	auto& v = sf_.charts[chart_].notes;
	MakeRoom(v, n);
	v.insert(LowerBound(v, n.row, n.col), n);
	touch(NotesChanged);
}

void
Document::insertMany(QVector<Note> add)
{
	if (!hasChart())
		return;
	auto& v = sf_.charts[chart_].notes;
	std::sort(add.begin(), add.end());
	for (const auto& n : add) {
		if (n.row < 0 || n.col >= cols())
			continue;
		MakeRoom(v, n);
		v.insert(LowerBound(v, n.row, n.col), n);
	}
	touch(NotesChanged);
}

void
Document::removeKeys(const QSet<qint64>& keys)
{
	if (!hasChart() || keys.isEmpty())
		return;
	sf_.charts[chart_].notes.removeIf(
	  [&](const Note& n) { return keys.contains(NoteKey(n)); });
	touch(NotesChanged);
}

void
Document::removeNoteAt(int index)
{
	auto& v = sf_.charts[chart_].notes;
	if (index < 0 || index >= v.size())
		return;
	sel_.remove(NoteKey(v[index]));
	v.removeAt(index);
	touch(NotesChanged);
}

void
Document::setNotes(QVector<Note> n)
{
	if (!hasChart())
		return;
	sf_.charts[chart_].notes = std::move(n);
	touch(NotesChanged);
}

// ---------------------------------------------------------------- selection

void
Document::select(const QSet<qint64>& keys)
{
	if (keys == sel_)
		return;
	sel_ = keys;
	emit changed(SelectionChanged);
}

QVector<Note>
Document::selectedNotes() const
{
	QVector<Note> out;
	if (sel_.isEmpty())
		return out;
	for (const auto& n : notes())
		if (sel_.contains(NoteKey(n)))
			out.push_back(n);
	return out;
}

void
Document::setRegion(int from, int to)
{
	if (from > to)
		std::swap(from, to);
	regFrom_ = std::max(0, from);
	regTo_ = std::max(0, to);
	emit changed(RegionChanged);
}

// -------------------------------------------------------------- whole edits

static QSet<qint64>
KeysOf(const QVector<Note>& v)
{
	QSet<qint64> s;
	for (const auto& n : v)
		s.insert(NoteKey(n));
	return s;
}

void
Document::deleteSelection()
{
	if (sel_.isEmpty())
		return;
	begin(T("Usunięcie nut", "Delete notes"));
	removeKeys(sel_);
	sel_.clear();
	touch(SelectionChanged);
	commit();
}

void
Document::mirrorSelection(bool horizontal, bool vertical)
{
	auto v = selectedNotes();
	if (v.isEmpty())
		return;
	int lo = v.front().row, hi = 0;
	for (const auto& n : v)
		hi = std::max(hi, n.end);
	begin(T("Odbicie", "Mirror"));
	removeKeys(sel_);
	for (auto& n : v) {
		if (horizontal)
			n.col = quint8(cols() - 1 - n.col);
		if (vertical) {
			const int a = lo + hi - n.end, b = lo + hi - n.row;
			n.row = a;
			n.end = b;
		}
	}
	insertMany(v);
	sel_ = KeysOf(v);
	touch(SelectionChanged);
	commit();
}

void
Document::shiftSelection(int rows, int dcol)
{
	auto v = selectedNotes();
	if (v.isEmpty())
		return;
	int lo = 1 << 30, cmin = 255, cmax = 0;
	for (const auto& n : v) {
		lo = std::min(lo, n.row);
		cmin = std::min(cmin, int(n.col));
		cmax = std::max(cmax, int(n.col));
	}
	rows = std::max(rows, -lo);
	dcol = std::clamp(dcol, -cmin, cols() - 1 - cmax);
	if (!rows && !dcol)
		return;
	begin(T("Przesunięcie nut", "Move notes"));
	removeKeys(sel_);
	for (auto& n : v) {
		n.row += rows;
		n.end += rows;
		n.col = quint8(int(n.col) + dcol);
	}
	insertMany(v);
	sel_ = KeysOf(v);
	touch(SelectionChanged);
	commit();
}

void
Document::quantizeSelection(int quant)
{
	auto v = selectedNotes();
	if (v.isEmpty() || quant < 1)
		return;
	const double step = double(kRowsPerMeasure) / quant;
	auto snap = [&](int r) { return int(std::lround(std::round(r / step) * step)); };
	begin(T("Wyrównanie do siatki", "Snap to grid"));
	removeKeys(sel_);
	for (auto& n : v) {
		const int len = n.end - n.row;
		n.row = snap(n.row);
		n.end = n.isLong() ? std::max(snap(n.row + len), n.row + int(step)) : n.row;
	}
	insertMany(v);
	sel_ = KeysOf(v);
	touch(SelectionChanged);
	commit();
}

void
Document::convertSelection(NoteType type, int holdRows)
{
	if (sel_.isEmpty() || !hasChart())
		return;
	auto v = selectedNotes();
	begin(T("Zmiana rodzaju nut", "Change note type"));
	removeKeys(sel_);
	const bool lng = type == NoteType::Hold || type == NoteType::Roll;
	for (auto& n : v) {
		const bool was = n.isLong();
		n.type = type;
		if (!lng)
			n.end = n.row;
		else if (!was)
			n.end = n.row + std::max(1, holdRows);
	}
	insertMany(v);
	sel_ = KeysOf(v);
	touch(SelectionChanged);
	commit();
}

int
Document::fillSelection(int gap)
{
	if (sel_.isEmpty() || !hasChart())
		return 0;
	int last = 0;
	for (const auto& n : selectedNotes())
		last = std::max(last, n.row);
	const int stop = (last / kRowsPerMeasure + 1) * kRowsPerMeasure;
	begin("Full LN");
	auto& v = edit(NotesChanged).charts[chart_].notes;
	std::vector<int> next(size_t(cols()), stop);
	int count = 0;
	for (qsizetype i = v.size() - 1; i >= 0; i--) {
		Note& n = v[i];
		int& nx = next[n.col];
		if (sel_.contains(NoteKey(n)) &&
			(n.type == NoteType::Tap || n.type == NoteType::Hold || n.type == NoteType::Roll)) {
			// close notes: half of the way, there is no room for the whole gap
			const int way = std::min(nx, stop) - n.row;
			const int len = std::max(way - gap, way / 2);
			if (len > 0) {
				n.end = n.row + len;
				if (n.type == NoteType::Tap)
					n.type = NoteType::Hold;
				count++;
			}
		}
		nx = n.row;
	}
	commit();
	return count;
}

void
Document::swapHalves()
{
	auto v = selectedNotes();
	const int half = cols() / 2;
	if (v.isEmpty() || cols() % 2)
		return;
	begin(T("Zamiana stron", "Swap sides"));
	removeKeys(sel_);
	for (auto& n : v)
		n.col = quint8((n.col + half) % cols());
	insertMany(v);
	sel_ = KeysOf(v);
	touch(SelectionChanged);
	commit();
}

QString
Document::copySelection() const
{
	const auto v = selectedNotes();
	if (v.isEmpty())
		return {};
	QString o = QStringLiteral("res-extensa-notes 1 %1\n").arg(cols());
	const int base = v.front().row;
	// the snap the first note is on goes along, so a paste keeps the rhythm
	o += QStringLiteral("%1\n").arg(base % kRowsPerMeasure);
	for (const auto& n : v)
		o += QStringLiteral("%1 %2 %3 %4\n")
			   .arg(n.row - base)
			   .arg(n.end - base)
			   .arg(n.col)
			   .arg(int(n.type));
	return o;
}

int
Document::paste(const QString& text, int row)
{
	const auto lines = text.split('\n', Qt::SkipEmptyParts);
	if (lines.size() < 3 || !lines[0].startsWith("res-extensa-notes 1") || !hasChart())
		return 0;
	QVector<Note> v;
	for (int i = 2; i < lines.size() && i < 200000; i++) {
		const auto p = lines[i].split(' ', Qt::SkipEmptyParts);
		if (p.size() < 4)
			continue;
		Note n;
		n.row = row + p[0].toInt();
		n.end = row + p[1].toInt();
		const int col = p[2].toInt(), type = p[3].toInt();
		if (col < 0 || col >= cols() || type < 0 || type > int(NoteType::Keysound) ||
			n.row < 0 || n.end < n.row)
			continue;
		n.col = quint8(col);
		n.type = NoteType(type);
		if (n.isLong() && n.end == n.row)
			n.type = NoteType::Tap;
		if (!n.isLong())
			n.end = n.row;
		v.push_back(n);
	}
	if (v.isEmpty())
		return 0;
	begin(T("Wklejenie nut", "Paste notes"));
	insertMany(v);
	sel_ = KeysOf(v);
	touch(SelectionChanged);
	commit();
	return int(v.size());
}

// ------------------------------------------------------------------- timing

void
Document::shiftGrid(int rows)
{
	if (!rows)
		return;
	// Notes and tempo changes must not end up before beat 0. Whole measures
	// more or less leave the lines where they are.
	int first = 1 << 30;
	for (const auto& c : sf_.charts)
		if (!c.notes.isEmpty())
			first = std::min(first, c.notes.front().row);
	for (const auto& b : sf_.bpms)
		if (b.row > 0)
			first = std::min(first, b.row);
	for (const auto& p : sf_.stops)
		first = std::min(first, p.row);
	while (rows > first)
		rows -= kRowsPerMeasure;
	begin(T("Przesunięcie siatki", "Move the grid"));
	const double at = timing_.timeAt(rows);
	const double bpm = timing_.bpmAt(std::max(0, rows));
	sf_.offset = -at;
	QVector<BpmChange> b{ { 0, bpm } };
	for (const auto& x : sf_.bpms) {
		if (x.row == 0 && rows < 0)
			continue;
		if (x.row - rows > 0)
			b.push_back({ x.row - rows, x.bpm });
	}
	sf_.bpms = b;
	for (auto* list : { &sf_.stops, &sf_.delays })
		for (auto& p : *list)
			p.row = std::max(0, p.row - rows);
	for (auto& w : sf_.warps)
		w.first = std::max(0, w.first - rows);
	for (auto& c : sf_.charts)
		for (auto& n : c.notes) {
			n.row -= rows;
			n.end -= rows;
		}
	sel_.clear();
	touch(TimingChanged | NotesChanged | SelectionChanged);
	commit();
}

void
Document::scaleTempo(double k)
{
	if (k <= 0. || k == 1.)
		return;
	auto s = [&](int r) { return int(std::lround(r * k)); };
	begin(T("Zmiana tempa", "Scale tempo"));
	for (auto& b : sf_.bpms) {
		b.row = s(b.row);
		b.bpm *= k;
	}
	for (auto* list : { &sf_.stops, &sf_.delays })
		for (auto& p : *list)
			p.row = s(p.row);
	for (auto& w : sf_.warps) {
		w.first = s(w.first);
		w.second = s(w.second);
	}
	for (auto& c : sf_.charts) {
		for (auto& n : c.notes) {
			n.row = s(n.row);
			n.end = s(n.end);
			if (n.isLong() && n.end <= n.row)
				n.type = NoteType::Tap;
		}
		c.notes.erase(std::unique(c.notes.begin(),
								  c.notes.end(),
								  [](const Note& a, const Note& b) {
									  return a.row == b.row && a.col == b.col;
								  }),
					  c.notes.end());
	}
	sel_.clear();
	touch(TimingChanged | NotesChanged | SelectionChanged);
	commit();
}

void
Document::setBpmAt(int row, double bpm)
{
	if (bpm <= 0. || row < 0)
		return;
	const bool own = !editing_;
	if (own)
		begin(T("Zmiana BPM", "BPM change"));
	auto& v = sf_.bpms;
	auto it = std::lower_bound(
	  v.begin(), v.end(), row, [](const BpmChange& a, int r) { return a.row < r; });
	if (it != v.end() && it->row == row)
		it->bpm = bpm;
	else
		v.insert(it, { row, bpm });
	touch(TimingChanged);
	if (own)
		commit();
}

void
Document::removeBpmAt(int row)
{
	if (row <= 0)
		return;
	begin(T("Usunięcie zmiany BPM", "Remove BPM change"));
	if (sf_.bpms.removeIf([&](const BpmChange& b) { return b.row == row; }))
		touch(TimingChanged);
	commit();
}

void
Document::setStopAt(int row, double sec)
{
	begin(T("Zmiana stopu", "Stop"));
	sf_.stops.removeIf([&](const Pause& p) { return p.row == row; });
	if (sec > 0.) {
		auto it =
		  std::lower_bound(sf_.stops.begin(),
						   sf_.stops.end(),
						   row,
						   [](const Pause& a, int r) { return a.row < r; });
		sf_.stops.insert(it, { row, sec });
	}
	touch(TimingChanged);
	commit();
}

void
Document::setOffset(double sec)
{
	if (std::abs(sec - sf_.offset) < 5e-7)
		return;
	const bool own = !editing_;
	if (own)
		begin(T("Zmiana offsetu", "Offset"));
	sf_.offset = sec;
	touch(TimingChanged);
	if (own)
		commit();
}

void
Document::setTempo(double bpm, double beat0)
{
	begin(T("Ustawienie tempa", "Set tempo"));
	sf_.bpms = { { 0, bpm } };
	sf_.stops.clear();
	sf_.delays.clear();
	sf_.warps.clear();
	sf_.offset = -beat0;
	touch(TimingChanged);
	commit();
}

void
Document::setTempoFrom(int row, double bpm, double beatTime, int keepFrom)
{
	if (row <= 0) {
		begin(T("Ustawienie tempa", "Set tempo"));
		sf_.bpms[0].bpm = bpm;
		sf_.offset = -beatTime;
		touch(TimingChanged);
		commit();
		return;
	}
	begin(T("Ustawienie tempa", "Set tempo"));
	// The tempo before the row is bent so that the row lands on the beat. That
	// is done over the last measure before it (or less, when a change is
	// nearer), so everything earlier stays as it was.
	int bend = std::max(0, row - kRowsPerMeasure);
	for (const auto& b : sf_.bpms)
		if (b.row < row)
			bend = std::max(bend, b.row);
	const double from = timing_.timeAt(bend);
	const double old = timing_.bpmAt(bend);
	const double len = beatTime - from;
	const double beats = double(row - bend) / kRowsPerBeat;
	auto put = [&](int r, double v) {
		auto& l = sf_.bpms;
		auto it = std::lower_bound(l.begin(), l.end(), r, [](const BpmChange& a, int x) {
			return a.row < x;
		});
		if (it != l.end() && it->row == r)
			it->bpm = v;
		else
			l.insert(it, { r, v });
	};
	sf_.bpms.removeIf([&](const BpmChange& b) {
		return b.row >= row && (keepFrom <= row || b.row < keepFrom);
	});
	if (len > 0.05 && std::abs(60. * beats / len - old) > 1e-4)
		put(bend, 60. * beats / len);
	put(row, bpm);
	touch(TimingChanged);
	commit();
}

int
Document::addChart(const Chart& c)
{
	begin(T("Nowy chart", "New chart"));
	sf_.charts.push_back(c);
	sf_.charts.back().uid = NewChartUid();
	chart_ = int(sf_.charts.size()) - 1;
	sel_.clear();
	touch(ChartsChanged | NotesChanged | InfoChanged | SelectionChanged);
	commit();
	return chart_;
}

void
Document::removeChart(int i)
{
	if (i < 0 || i >= sf_.charts.size())
		return;
	begin(T("Usunięcie chartu", "Delete chart"));
	sf_.charts.removeAt(i);
	chart_ = std::clamp(chart_ > i ? chart_ - 1 : chart_,
						0,
						std::max(0, int(sf_.charts.size()) - 1));
	sel_.clear();
	touch(ChartsChanged | NotesChanged | InfoChanged | SelectionChanged);
	commit();
}
