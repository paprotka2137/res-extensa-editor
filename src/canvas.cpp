#include "canvas.h"
#include "i18n.h"
#include "room.h"
#include "style.h"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QWheelEvent>
#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr double kMapWidth = 86.;
constexpr double kGutter = 74.;
constexpr double kStripGap = 10.;
constexpr double kStripMin = 60., kStripMax = 500.;
constexpr int kFlashMs = 1600; // how long a new note of somebody else stands out
const std::vector<int> kSnaps{ 4, 8, 12, 16, 24, 32, 48, 64, 96, 192 };

QString
ClockText(double t)
{
	const bool neg = t < 0.;
	const long ms = std::lround(std::abs(t) * 1000.);
	return QStringLiteral("%1%2:%3.%4")
	  .arg(neg ? "-" : "")
	  .arg(ms / 60000)
	  .arg(ms / 1000 % 60, 2, 10, QChar('0'))
	  .arg(ms % 1000, 3, 10, QChar('0'));
}
} // namespace

Canvas::Canvas(Document* doc, Player* player, QWidget* parent)
  : QWidget(parent)
  , doc_(doc)
  , player_(player)
{
	setMouseTracking(true);
	setFocusPolicy(Qt::StrongFocus);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setMinimumSize(420, 300);
	timer_.setTimerType(Qt::PreciseTimer);
	connect(&timer_, &QTimer::timeout, this, &Canvas::tick);
	tickTimer_.setSingleShot(true);
	tickTimer_.setInterval(0);
	connect(&tickTimer_, &QTimer::timeout, this, &Canvas::rebuildTicks);
	connect(doc, &Document::changed, this, &Canvas::onDocChanged);
	clock_.start();
	layoutLanes();
}

void
Canvas::onDocChanged(int what)
{
	if (what & Document::FileChanged) {
		stopPlay(false);
		drag_ = Drag::None;
		held_.clear();
		heldEditing_ = false;
		now_ = target_ = 0.;
		emit moved();
	}
	if (what & (Document::ChartsChanged | Document::FileChanged))
		layoutLanes();
	if (what & (Document::NotesChanged | Document::TimingChanged |
				Document::ChartsChanged | Document::FileChanged)) {
		mapDirty_ = true;
		tickTimer_.start();
	}
	update();
}

void
Canvas::rebuildTicks()
{
	const auto& tm = doc_->timing();
	std::vector<double> t;
	for (const auto& n : doc_->notes())
		if (n.type != NoteType::Mine && n.type != NoteType::Fake)
			t.push_back(tm.timeAt(n.row));
	std::sort(t.begin(), t.end());
	player_->setNoteTicks(std::move(t));
	std::vector<double> b, m;
	const double end = songEnd();
	for (int r = 0; r < 48 * 100000; r += kRowsPerBeat) {
		const double x = tm.timeAt(r);
		if (x > end)
			break;
		if (r % kRowsPerMeasure == 0)
			m.push_back(x);
		else
			b.push_back(x);
	}
	std::sort(b.begin(), b.end());
	std::sort(m.begin(), m.end());
	player_->setBeatTicks(std::move(b), std::move(m));
}

void
Canvas::setAnalysis(std::shared_ptr<const Analysis> a)
{
	analysis_ = std::move(a);
	mapDirty_ = true;
	tickTimer_.start();
	update();
}

void
Canvas::setSpectrogram(std::shared_ptr<const Spectrogram> s)
{
	spectrogram_ = std::move(s);
	update();
}

double
Canvas::songEnd() const
{
	double end = analysis_ ? analysis_->seconds : 0.;
	int last = 0;
	for (const auto& n : doc_->notes())
		last = std::max(last, n.end);
	return std::max({ end, doc_->timing().timeAt(last), 1. });
}

// ------------------------------------------------------------ state setters

void
Canvas::setTool(Tool t)
{
	if (tool_ == t)
		return;
	tool_ = t;
	updateCursor();
	update();
	emit toolChanged();
}

void
Canvas::setSnap(int q)
{
	q = std::clamp(q, 1, 192);
	if (q == snap_)
		return;
	snap_ = q;
	update();
	emit snapChanged();
}

void
Canvas::stepSnap(int dir)
{
	if (dir > 0) {
		for (const int q : kSnaps)
			if (q > snap_) {
				setSnap(q);
				return;
			}
	} else
		for (auto it = kSnaps.rbegin(); it != kSnaps.rend(); ++it)
			if (*it < snap_) {
				setSnap(*it);
				return;
			}
}

void
Canvas::setNoteType(NoteType t)
{
	noteType_ = t;
	update();
	emit toolChanged();
}

void
Canvas::setView(const View& v)
{
	view_ = v;
	view_.laneWidth = std::clamp(view_.laneWidth, 24, 120);
	for (auto& strip : view_.strips) {
		strip.width = std::clamp(strip.width, int(kStripMin), int(kStripMax));
		strip.gap = std::max(0, strip.gap);
	}
	mapDirty_ = true;
	layoutLanes();
	update();
	emit viewChanged();
}

void
Canvas::setZoom(double z)
{
	z = std::clamp(z, 60., 6000.);
	if (z == pps_)
		return;
	pps_ = z;
	update();
	emit zoomChanged();
}

void
Canvas::setWaveStyle(const WaveStyle& w)
{
	if (w.shape != wave_.shape)
		sweep_ = {};
	wave_ = w;
	update();
}

int
Canvas::snapRow(double row, bool fine) const
{
	const double step = fine ? 1. : double(kRowsPerMeasure) / snap_;
	return std::max(0, int(std::lround(std::round(row / step) * step)));
}

double
Canvas::cursorRowExact() const
{
	return doc_->timing().rowAt(isPlaying() ? now_ : target_);
}

int
Canvas::cursorRow() const
{
	return snapRow(cursorRowExact());
}

void
Canvas::seek(double t, bool smooth)
{
	const double lo = std::min(0., doc_->timing().timeAt(0));
	t = std::clamp(t, lo, std::max(lo, songEnd() + 2.));
	target_ = t;
	if (isPlaying()) {
		now_ = t;
		player_->play(t);
	} else if (!smooth)
		now_ = t;
	if (heldEditing_)
		refreshHeld();
	wake();
	update();
	emit moved();
}

void
Canvas::stepRows(int dir, double step)
{
	const double r = cursorRowExact();
	const double k = r / step;
	double n = dir > 0 ? std::floor(k + 0.02) + 1. : std::ceil(k - 0.02) - 1.;
	n = std::max(0., n);
	seekRow(double(std::lround(n * step)));
}

void
Canvas::togglePlay()
{
	if (isPlaying()) {
		stopPlay(false);
		return;
	}
	if (!doc_->isOpen())
		return;
	now_ = target_;
	if (view_.loop && doc_->hasRegion()) {
		const double a = doc_->timing().timeAt(doc_->regionFrom());
		const double b = doc_->timing().timeAt(doc_->regionTo());
		if (now_ < a - 0.01 || now_ >= b - 0.01)
			now_ = target_ = a;
	}
	playStart_ = now_;
	std::string err;
	player_->open(err); // no sound card: the player stays silent, see tick()
	player_->play(now_);
	wake();
	emit playChanged();
}

void
Canvas::stopPlay(bool back)
{
	if (!isPlaying())
		return;
	now_ = player_->position();
	player_->pause();
	target_ = back ? playStart_ : now_;
	wake();
	update();
	emit playChanged();
	emit moved();
}

void
Canvas::wake()
{
	if (timer_.isActive())
		return;
	const auto* s = screen();
	const double hz = s ? std::clamp(s->refreshRate(), 50., 360.) : 60.;
	clock_.restart();
	timer_.start(std::max(2, int(1000. / hz)));
}

void
Canvas::tick()
{
	const double dt = std::min(0.1, double(clock_.nsecsElapsed()) / 1e9);
	clock_.restart();
	bool busy = false;
	if (isPlaying()) {
		now_ = target_ = player_->position();
		busy = true;
		if (view_.loop && doc_->hasRegion() &&
			now_ >= doc_->timing().timeAt(doc_->regionTo())) {
			now_ = target_ = doc_->timing().timeAt(doc_->regionFrom());
			player_->play(now_);
		} else if (now_ > songEnd() + 1.)
			stopPlay(false);
		if (heldEditing_)
			refreshHeld();
		emit moved();
	} else {
		// dragging against the edge of the window scrolls
		const bool scrolls = drag_ == Drag::NewNote || drag_ == Drag::MoveNotes ||
							 drag_ == Drag::ResizeTail || drag_ == Drag::BoxSelect ||
							 drag_ == Drag::Region || drag_ == Drag::Brush;
		if (scrolls && dragMoved_) {
			const double zone = 56.;
			double push = 0.;
			if (mouse_.y() < zone)
				push = (mouse_.y() - zone) / zone;
			else if (mouse_.y() > height() - zone)
				push = (mouse_.y() - (height() - zone)) / zone;
			push = std::clamp(push, -1.5, 1.5);
			if (push != 0.) {
				const double lo = std::min(0., doc_->timing().timeAt(0));
				target_ = now_ = std::clamp(
				  now_ + (view_.downscroll ? -push : push) * dt * 900. / pps_ * 1.2,
				  lo,
				  songEnd() + 2.);
				busy = true;
				emit moved();
			} else
				busy = true;
		}
		const double diff = target_ - now_;
		if (std::abs(diff) * pps_ < 0.3)
			now_ = target_;
		else {
			now_ += diff * (1. - std::exp(-dt * 30.));
			busy = true;
		}
	}
	if (drag_ != Drag::None)
		updateDrag(false);
	busy = followPeople(dt) || busy;
	update();
	if (!busy)
		timer_.stop();
}

// ----------------------------------------------------------------- geometry

void
Canvas::layoutLanes()
{
	const int cols = std::max(1, doc_->hasChart() ? doc_->cols() : 7);
	const auto* style = doc_->hasChart() ? FindStyle(doc_->chart().stepsType)
										 : FindStyle("kb7-single");
	laneX_.assign(size_t(cols), 0.);
	laneW_.assign(size_t(cols), 0.);
	laneCol_.assign(size_t(cols), 0);
	colLane_.assign(size_t(cols), 0);
	const double map = view_.minimap ? kMapWidth : 0.;
	auto isScratch = [&](int l) { return style && l < style->cols && style->lanes[l] == 's'; };
	// double play has a gap between the hands
	const bool gap = style && cols >= 10 && cols % 2 == 0;
	double units = gap ? 0.35 : 0.;
	for (int l = 0; l < cols; l++)
		units += isScratch(l) ? 1.5 : 1.;
	// room for the strips beside the lanes; in a small window they give way first
	const double room = width() - map - kGutter - 6.;
	double wanted = 0., gaps = 0.;
	for (const auto& strip : view_.strips)
		if (strip.on) {
			wanted += strip.width;
			gaps += kStripGap;
		}
	const double shrink =
	  wanted > 0. ? std::clamp((room - gaps - units * std::min(30., double(view_.laneWidth))) / wanted, 0., 1.) : 1.;
	double left = 0., right = 0.;
	for (int i = 0; i < kStrips; i++) {
		const auto& strip = view_.strips[i];
		stripW_[i] = strip.on ? std::max(kStripMin, std::floor(strip.width * shrink)) : 0.;
		if (strip.on)
			(strip.left ? left : right) += stripW_[i] + kStripGap;
	}
	// many lanes in a small window: narrower ones, so that all of them show
	lane_ = std::max(12., std::min(double(view_.laneWidth), std::floor((room - left - right) / units)));
	double x = 0.;
	for (int l = 0; l < cols; l++) {
		const double w = lane_ * (isScratch(l) ? 1.5 : 1.);
		if (gap && l == cols / 2)
			x += lane_ * 0.35;
		laneX_[size_t(l)] = x;
		laneW_[size_t(l)] = w;
		const int col = style && style->order ? style->order[l] : l;
		laneCol_[size_t(l)] = col;
		colLane_[size_t(col)] = l;
		x += w;
	}
	fieldW_ = x;
	fieldX_ = std::min((width() - map - fieldW_) / 2., width() - map - 6. - right - fieldW_);
	fieldX_ = std::round(std::max(kGutter + left, fieldX_));
	layoutStrips();
	recY_ = view_.downscroll ? std::round(height() * 0.8) : std::round(height() * 0.2);
}

void
Canvas::layoutStrips()
{
	const int order[kStrips] = { view_.inner, kStrips - 1 - view_.inner };
	for (const bool left : { false, true }) {
		// distances from the lanes outwards
		const double from = left ? fieldX_ - kGutter : fieldX_ + fieldW_;
		const double space = left ? from : width() - (view_.minimap ? kMapWidth : 0.) - 6. - from;
		double taken = 0., later = 0.;
		for (const int i : order)
			if (view_.strips[i].on && view_.strips[i].left == left)
				later += kStripGap + stripW_[i];
		for (const int i : order) {
			if (!view_.strips[i].on || view_.strips[i].left != left)
				continue;
			// not over the one before it, and with room for the one after it
			later -= kStripGap + stripW_[i];
			const double at = std::max(taken + kStripGap, std::min(kStripGap + view_.strips[i].gap,
																   space - later - stripW_[i]));
			taken = at + stripW_[i];
			stripX_[i] = std::round(left ? from - taken : from + at);
		}
	}
}

QRectF
Canvas::stripRect(int i) const
{
	return stripW_[i] > 0. ? QRectF(stripX_[i], 0., stripW_[i], height()) : QRectF();
}

int
Canvas::stripAt(QPointF p) const
{
	for (int i = 0; i < kStrips; i++)
		if (stripW_[i] > 0. && p.x() >= stripX_[i] - 3. && p.x() <= stripX_[i] + stripW_[i] + 3.)
			return i;
	return -1;
}

bool
Canvas::onStripEdge(int i, QPointF p) const
{
	return std::abs(p.x() - stripX_[i] - (view_.strips[i].left ? 0. : stripW_[i])) <= 6.;
}

double
Canvas::stripsEnd(bool left) const
{
	double end = left ? fieldX_ - kGutter : fieldX_ + fieldW_;
	for (int i = 0; i < kStrips; i++)
		if (stripW_[i] > 0. && view_.strips[i].left == left)
			end = left ? std::min(end, stripX_[i]) : std::max(end, stripX_[i] + stripW_[i]);
	return end;
}

void
Canvas::resizeEvent(QResizeEvent*)
{
	mapDirty_ = true;
	layoutLanes();
}

double
Canvas::pxPerRow() const
{
	const double bpm = std::max(1., doc_->file().bpms.isEmpty()
									  ? 120.
									  : std::abs(doc_->file().bpms[0].bpm));
	return pps_ * 60. / bpm / kRowsPerBeat;
}

double
Canvas::yOfTime(double t) const
{
	if (!view_.timeBased)
		return yOfRow(doc_->timing().rowAt(t));
	const double d = (t - now_) * pps_;
	return view_.downscroll ? recY_ - d : recY_ + d;
}

double
Canvas::timeOfY(double y) const
{
	const double d = view_.downscroll ? recY_ - y : y - recY_;
	if (view_.timeBased)
		return now_ + d / pps_;
	return doc_->timing().timeAt(doc_->timing().rowAt(now_) + d / pxPerRow());
}

double
Canvas::yOfRow(double row) const
{
	if (view_.timeBased)
		return yOfTime(doc_->timing().timeAt(row));
	const double d = (row - doc_->timing().rowAt(now_)) * pxPerRow();
	return view_.downscroll ? recY_ - d : recY_ + d;
}

double
Canvas::rowOfY(double y) const
{
	if (view_.timeBased)
		return doc_->timing().rowAt(timeOfY(y));
	const double d = view_.downscroll ? recY_ - y : y - recY_;
	return doc_->timing().rowAt(now_) + d / pxPerRow();
}

int
Canvas::colOfX(double x, bool clamp) const
{
	const double r = x - fieldX_;
	const int n = int(laneX_.size());
	for (int l = 0; l < n; l++)
		if (r >= laneX_[size_t(l)] && r < laneX_[size_t(l)] + laneW_[size_t(l)])
			return laneCol_[size_t(l)];
	if (!clamp)
		return -1;
	if (r < 0.)
		return laneCol_.front();
	if (r >= fieldW_)
		return laneCol_.back();
	return laneCol_[size_t(n / 2)];
}

int
Canvas::laneOf(int col) const
{
	return col >= 0 && col < int(colLane_.size()) ? colLane_[size_t(col)] : 0;
}

QPointF
Canvas::pointAt(double row, int col) const
{
	const size_t l = size_t(laneOf(col));
	return { fieldX_ + laneX_[l] + laneW_[l] / 2., yOfRow(row) };
}

double
Canvas::noteHeight() const
{
	return std::clamp(lane_ * 0.32, 10., 26.);
}

Canvas::Hit
Canvas::hitNote(QPointF pt) const
{
	const int col = colOfX(pt.x());
	Hit h;
	if (col < 0 || !doc_->hasChart())
		return h;
	const double nh = noteHeight();
	const double half = nh / 2. + 1.;
	const double r0 = rowOfY(pt.y() - half), r1 = rowOfY(pt.y() + half);
	const int lo = int(std::floor(std::min(r0, r1))) - 1;
	const int hi = int(std::ceil(std::max(r0, r1))) + 1;
	const auto& v = doc_->notes();
	double best = 1e9;
	int body = -1;
	for (int i = 0; i < v.size() && v[i].row <= hi; i++) {
		const Note& n = v[i];
		if (n.col != col || n.end < lo)
			continue;
		const double y = yOfRow(n.row);
		const double d = std::abs(y - pt.y());
		if (d <= half && d < best) {
			best = d;
			h.index = i;
			h.tail = false;
		}
		if (n.isLong()) {
			const double e = yOfRow(n.end);
			if (pt.y() >= std::min(y, e) - 4. && pt.y() <= std::max(y, e) + 4.) {
				body = i;
				if (std::abs(e - pt.y()) <= 8. && std::abs(e - pt.y()) < d) {
					h.index = i;
					h.tail = true;
					best = 0.;
				}
			}
		}
	}
	if (h.index >= 0 && !h.tail) {
		// Close snap lines: when the line next to the note is nearer to the
		// mouse, that line is meant, not the note
		const int row = snapRow(rowOfY(pt.y()));
		if (row != v[h.index].row && doc_->covering(row, col) < 0 &&
			std::abs(yOfRow(row) - pt.y()) + 0.5 < best)
			return {};
	}
	if (h.index < 0 && body >= 0)
		h.index = body;
	return h;
}

std::vector<Canvas::Chip>
Canvas::visibleChips() const
{
	std::vector<Chip> out;
	const QFontMetricsF fm(font());
	// beside the lanes, or behind the strips when they stand there
	double x = fieldX_ + fieldW_ + 10.;
	for (int i = 0; i < kStrips; i++)
		if (stripW_[i] > 0. && !view_.strips[i].left && stripX_[i] < x + 90.)
			x = stripsEnd(false) + 10.;
	const double end = width() - (view_.minimap ? kMapWidth : 0.) - 4.;
	const auto& f = doc_->file();
	double last = -1e9;
	// crowded tempo changes: only as many as fit are shown
	auto add = [&](int row, bool stop, int slot, auto text) {
		const double y = yOfRow(row) - 10. + slot * 23.;
		if (y < -30. || y > height() + 30. || std::abs(y - last) < 22.)
			return;
		last = y;
		const QString t = text();
		const double w = fm.horizontalAdvance(t) + 14.;
		// no room behind the strips: over their edge, never under the overview
		const double at = std::max(fieldX_ + fieldW_ + 10., std::min(x, end - w));
		out.push_back({ row, QRectF(at, y, w, 20.), t, stop });
	};
	for (const auto& b : f.bpms)
		add(b.row, false, 0, [&] { return Style::number(b.bpm, 3) + " BPM"; });
	last = -1e9;
	for (const auto& p : f.stops) {
		bool shared = false;
		for (const auto& b : f.bpms)
			shared = shared || b.row == p.row;
		add(p.row, true, shared ? 1 : 0, [&] {
			return "stop " + Style::number(p.sec, 3) + " s";
		});
	}
	return out;
}

int
Canvas::hitTempoEvent(QPointF p) const
{
	for (const auto& c : visibleChips())
		if (c.rect.contains(p))
			return c.row;
	return -1;
}

// ----------------------------------------------------------------- painting

QColor
Canvas::laneColor(int col) const
{
	const auto* s = FindStyle(doc_->chart().stepsType);
	const int l = laneOf(col);
	char k = l % 2 ? 'b' : 'w';
	if (s && l < s->cols)
		k = s->lanes[l];
	if (k == 's')
		return Style::kScratch;
	return k == 'b' ? Style::kBlue : k == 'y' ? Style::kYellow : Style::kWhite;
}

void
Canvas::paintEvent(QPaintEvent*)
{
	QPainter p(this);
	p.fillRect(rect(), Style::kBack);
	if (!doc_->isOpen()) {
		p.setPen(Style::kDim);
		QFont f = font();
		f.setPointSizeF(f.pointSizeF() * 1.25);
		p.setFont(f);
		p.drawText(rect(),
				   Qt::AlignCenter,
				   T("Przeciągnij tu utwór (mp3, ogg, wav) albo chart (.sm, .ssc)\n"
					 "lub wybierz Plik → Nowy chart",
					 "Drop a song (mp3, ogg, wav) or a chart (.sm, .ssc) here\n"
					 "or pick File → New chart"));
		return;
	}
	p.fillRect(QRectF(fieldX_, 0, fieldW_, height()), Style::kField);
	if (view_.spectrogram && spectrogram_)
		paintSpectrogram(p, backImage(backImg_, fieldW_), fieldX_, false);
	else if (view_.waveform && analysis_)
		// dark, because the notes go on top
		paintWave(p, backImage(backImg_, fieldW_), fieldX_,
				  { qRgb(74, 28, 34), qRgb(52, 56, 64), qRgb(92, 104, 52) });
	for (int i = 0; i < kStrips; i++)
		if (stripW_[i] > 0.)
			paintStrip(p, i);
	paintGrid(p);
	if (doc_->hasChart()) {
		paintNotes(p);
		paintFlashes(p);
		paintGhost(p);
	}
	paintChips(p);
	paintPeople(p);
	if (drag_ == Drag::BoxSelect && dragMoved_) {
		const QRectF r = QRectF(QPointF(press_.x(), yOfRow(pressRow_)), mouse_).normalized();
		p.setPen(QPen(Style::kSelect, 1.));
		p.setBrush(QColor(77, 195, 255, 36));
		p.drawRect(r);
	}
	if (view_.minimap)
		paintMinimap(p);
}

QImage&
Canvas::backImage(QImage& img, double w)
{
	const double dpr = devicePixelRatioF();
	const QSize size(std::max(1, int(w * dpr)), std::max(1, int(height() * dpr)));
	if (img.size() != size)
		img = QImage(size, QImage::Format_RGB32);
	img.setDevicePixelRatio(dpr);
	img.fill(Style::kField.rgb());
	return img;
}

void
Canvas::paintWave(QPainter& p, QImage& img, double x, const QRgb (&colours)[3])
{
	const double dpr = img.devicePixelRatio();
	const int w = img.width(), h = img.height();
	const auto [low, mid, high] = colours;
	const auto& wave = analysis_->wave;
	const double cx = w / 2.;
	double prev = timeOfY(0.);
	for (int y = 0; y < h; y++) {
		const double next = timeOfY((y + 1) / dpr);
		const double a = std::min(prev, next), b = std::max(prev, next);
		prev = next;
		if (b < 0. || a > analysis_->seconds)
			continue;
		const WavePoint pk = wave.peak(a, b);
		auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
		auto bar = [&](int v, double scale, QRgb c) {
			const int half = int(v / 255. * cx * scale);
			const int x0 = std::max(0, int(cx) - half), x1 = std::min(w, int(cx) + half);
			std::fill(line + x0, line + x1, c);
		};
		// widest first, so every band stays visible
		struct Band
		{
			int v;
			double s;
			QRgb c;
		} bands[3] = { { pk.low, 0.98, low }, { pk.mid, 0.9, mid }, { pk.high, 0.8, high } };
		std::sort(bands, bands + 3, [](const Band& x, const Band& z) {
			return x.v * x.s > z.v * z.s;
		});
		for (const auto& band : bands)
			bar(band.v, band.s, band.c);
	}
	p.drawImage(QPointF(x, 0.), img);
}

// Beside the lanes: no notes cover these, so they can be brighter
void
Canvas::paintStrip(QPainter& p, int i)
{
	const double x = stripX_[i], w = stripW_[i];
	if (i == WaveStrip && analysis_)
		paintWave(p, backImage(stripImg_[i], w), x,
				  { qRgb(150, 48, 58), qRgb(98, 106, 122), qRgb(168, 192, 84) });
	else if (i == SpectrumStrip && spectrogram_)
		paintSpectrogram(p, backImage(stripImg_[i], w), x, true);
	else
		p.fillRect(QRectF(x, 0, w, height()), Style::kField);
	const bool held = drag_ == Drag::StripMove || drag_ == Drag::StripResize;
	const bool lit = held ? strip_ == i : hover_ && drag_ == Drag::None && stripAt(mouse_) == i;
	p.setPen(QPen(lit ? Style::kDim : Style::kLaneLine, 1.));
	p.drawLine(QPointF(x, 0), QPointF(x, height()));
	p.drawLine(QPointF(x + w, 0), QPointF(x + w, height()));
}

// Time runs along the lanes, so a sound starts on the line it belongs to;
// across the lanes it goes from the bass on the left to the highs on the right.
void
Canvas::paintSpectrogram(QPainter& p, QImage& img, double x0, bool bright)
{
	const double dpr = img.devicePixelRatio();
	const int w = img.width(), h = img.height();
	const auto& spec = *spectrogram_;
	constexpr int kBins = Spectrogram::kBins;
	auto ramp = [](const QColor(&stops)[5]) {
		std::array<QRgb, 256> c;
		for (int i = 0; i < 256; i++) {
			const double at = i / 255. * (std::size(stops) - 1);
			const int k = std::min(int(at), int(std::size(stops)) - 2);
			const double f = at - k;
			auto mix = [f](int a, int b) { return int(std::lround(a + (b - a) * f)); };
			c[size_t(i)] = qRgb(mix(stops[k].red(), stops[k + 1].red()),
								mix(stops[k].green(), stops[k + 1].green()),
								mix(stops[k].blue(), stops[k + 1].blue()));
		}
		return c;
	};
	// one hue; behind the lanes always darker than the notes and lines on top
	static const auto dark = ramp({ Style::kField, QColor(25, 26, 42), QColor(35, 39, 76), QColor(54, 61, 122), QColor(88, 99, 182) });
	static const auto light = ramp({ Style::kField, QColor(32, 34, 66), QColor(56, 64, 138), QColor(98, 112, 214), QColor(196, 206, 255) });
	const auto& colours = bright ? light : dark;
	// what every column shows, in 1/256 of a bin
	std::vector<int> bin(static_cast<size_t>(w));
	for (int x = 0; x < w; x++)
		bin[size_t(x)] = std::clamp(int(((x + 0.5) / w * kBins - 0.5) * 256.), 0, (kBins - 1) * 256 - 1);
	std::array<int, kBins> row;
	double prev = timeOfY(0.);
	for (int y = 0; y < h; y++) {
		const double next = timeOfY((y + 1) / dpr);
		const double mid = (prev + next) / 2., span = std::abs(next - prev);
		prev = next;
		if (mid < 0. || mid > spec.seconds)
			continue;
		const uint8_t *a, *b;
		const int f = spec.at(mid, span, a, b);
		for (size_t i = 0; i < kBins; i++)
			row[i] = a[i] * (256 - f) + b[i] * f;
		auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
		for (int x = 0; x < w; x++) {
			const int k = bin[size_t(x)], g = k & 255;
			const auto i = size_t(k >> 8);
			line[x] = colours[size_t((row[i] * (256 - g) + row[i + 1] * g) >> 16)];
		}
	}
	p.drawImage(QPointF(x0, 0.), img);
}

void
Canvas::paintGrid(QPainter& p)
{
	const double x0 = fieldX_, x1 = fieldX_ + fieldW_;
	p.setRenderHint(QPainter::Antialiasing, false);
	// region
	if (doc_->hasRegion()) {
		const double a = yOfRow(doc_->regionFrom()), b = yOfRow(doc_->regionTo());
		const QRectF r = QRectF(QPointF(x0 - kGutter + 6, a), QPointF(x1, b)).normalized();
		p.fillRect(r, QColor(77, 195, 255, 26));
		p.setPen(QPen(Style::kSelect, 1.));
		p.drawLine(QPointF(r.left(), a), QPointF(x1, a));
		p.drawLine(QPointF(r.left(), b), QPointF(x1, b));
	}
	// lanes
	p.setPen(QPen(Style::kLaneLine, 1.));
	for (size_t l = 0; l < laneX_.size(); l++) {
		p.drawLine(QPointF(x0 + laneX_[l], 0), QPointF(x0 + laneX_[l], height()));
		p.drawLine(QPointF(x0 + laneX_[l] + laneW_[l], 0),
				   QPointF(x0 + laneX_[l] + laneW_[l], height()));
	}
	// rows
	const double ra = rowOfY(0.), rb = rowOfY(height());
	const double lo = std::max(0., std::min(ra, rb) - 1.);
	const double hi = std::max(ra, rb) + 1.;
	const double perBeat = std::abs(yOfRow(std::max(0., cursorRowExact()) + 48.) -
									yOfRow(std::max(0., cursorRowExact())));
	double step = double(kRowsPerMeasure) / snap_;
	if (perBeat / 48. * step < 7.)
		step = kRowsPerBeat;
	if ((hi - lo) / step > 3000.)
		step = kRowsPerBeat;
	if ((hi - lo) / step > 3000.)
		step = kRowsPerMeasure;
	const bool lines = (hi - lo) / step <= 3000.;
	double lastLabel = -1e9;
	if (lines) {
		auto drawLine = [&](int row, int kind) {
			const double y = std::round(yOfRow(row)) + 0.5;
			// through the strips beside the lanes too, thinner
			for (int i = 0; i < kStrips && kind < 2; i++)
				if (stripW_[i] > 0.)
					p.fillRect(QRectF(stripX_[i], y - 0.5 - (kind == 0), stripW_[i], kind == 0 ? 2. : 1.),
							   kind == 0 ? Style::kMeasure : Style::kBeat);
			if (kind == 0) {
				p.fillRect(QRectF(x0 - 14, y - 1.5, x1 - x0 + 14, 3.), Style::kMeasure);
				if (std::abs(y - lastLabel) > 15.) {
					lastLabel = y;
					p.setPen(Style::kText);
					p.drawText(QRectF(x0 - kGutter, y - 9, kGutter - 20, 18),
							   Qt::AlignRight | Qt::AlignVCenter,
							   QString::number(row / kRowsPerMeasure));
				}
			} else if (kind == 1) {
				p.fillRect(QRectF(x0 - 7, y - 1.5, x1 - x0 + 7, 2.), Style::kBeat);
			} else {
				QColor c = Style::quant(RowQuant(row));
				c.setAlpha(70);
				p.setPen(QPen(c, 1.));
				p.drawLine(QPointF(x0, y), QPointF(x1, y));
			}
		};
		for (double k = std::floor(lo / step); k * step <= hi; k += 1.) {
			const int row = int(std::lround(k * step));
			if (row < 0 || row % kRowsPerBeat == 0)
				continue;
			drawLine(row, 2);
		}
		if (step <= kRowsPerBeat)
			for (int row = int(lo) / kRowsPerBeat * kRowsPerBeat; row <= hi;
				 row += kRowsPerBeat)
				if (row % kRowsPerMeasure)
					drawLine(row, 1);
		for (int row = int(lo) / kRowsPerMeasure * kRowsPerMeasure; row <= hi;
			 row += kRowsPerMeasure)
			drawLine(row, 0);
	}
	// before the song and after it
	auto shade = [&](double from, double to) {
		const double a = yOfTime(from), b = yOfTime(to);
		p.fillRect(QRectF(QPointF(x0, std::clamp(std::min(a, b), 0., double(height()))),
						  QPointF(x1, std::clamp(std::max(a, b), 0., double(height())))),
				   QColor(0, 0, 0, 110));
	};
	if (view_.timeBased && analysis_) {
		shade(-1000., 0.);
		shade(analysis_->seconds, analysis_->seconds + 1000.);
	}
	// where sounds start
	if ((view_.onsets || tool_ == Tool::Tempo) && analysis_) {
		const double ta = std::min(timeOfY(0.), timeOfY(height()));
		const double tb = std::max(timeOfY(0.), timeOfY(height()));
		auto it = std::lower_bound(
		  analysis_->onsets.begin(), analysis_->onsets.end(), ta, [](const Onset& o, double t) {
			  return o.time < t;
		  });
		for (; it != analysis_->onsets.end() && it->time < tb; ++it) {
			const double y = yOfTime(it->time);
			const double len = std::clamp(double(it->strength) * 60., 8., 40.);
			p.fillRect(QRectF(x1 - len, y - 1., len, 2.), QColor(255, 170, 60, 200));
		}
	}
	// receptors: light up while a note passes
	const double nh = noteHeight();
	std::vector<double> glow(laneX_.size(), 0.);
	if (isPlaying()) {
		const auto& tm = doc_->timing();
		for (const auto& n : doc_->notes()) {
			const double t = tm.timeAt(n.row);
			if (t > now_)
				break;
			const double e = n.isLong() ? tm.timeAt(n.end) : t;
			if (e < now_ - 0.12 || n.type == NoteType::Mine)
				continue;
			auto& g = glow[size_t(laneOf(n.col))];
			g = std::max(g, now_ <= e ? 1. : 1. - (now_ - e) / 0.12);
		}
	}
	for (size_t l = 0; l < laneX_.size(); l++) {
		const QRectF r(x0 + laneX_[l] + 2, recY_ - nh / 2, laneW_[l] - 4, nh);
		if (glow[l] > 0.) {
			QColor c = laneColor(laneCol_[l]);
			c.setAlphaF(float(glow[l] * 0.45));
			p.fillRect(r, c);
		}
		p.setPen(QPen(QColor(237, 237, 237, 110), 1.));
		p.setBrush(Qt::NoBrush);
		p.drawRect(r);
	}
	p.setPen(QPen(Style::kLime, 1.));
	p.drawLine(QPointF(x0 - 20, recY_ + .5), QPointF(x0, recY_ + .5));
	p.drawLine(QPointF(x1, recY_ + .5), QPointF(x1 + 8, recY_ + .5));
	for (int i = 0; i < kStrips; i++)
		if (stripW_[i] > 0.)
			p.drawLine(QPointF(stripX_[i], recY_ + .5), QPointF(stripX_[i] + stripW_[i], recY_ + .5));
}

void
Canvas::paintNote(QPainter& p, const Note& n, bool selected, double alpha)
{
	const size_t l = size_t(laneOf(n.col));
	const double x = fieldX_ + laneX_[l] + 1.5, w = laneW_[l] - 3.;
	const double nh = noteHeight();
	const double y = yOfRow(n.row);
	p.setOpacity(alpha);
	QColor c = view_.colorByRhythm ? Style::quant(RowQuant(n.row)) : laneColor(n.col);
	const bool scratch = laneColor(n.col) == Style::kScratch;
	if (n.isLong()) {
		const double e = yOfRow(n.end);
		const QRectF body(QPointF(x + 3, std::min(y, e)), QPointF(x + w - 3, std::max(y, e)));
		// a darker shade of the note's own colour
		p.fillRect(body, scratch				? QColor(140, 26, 26)
						 : view_.colorByRhythm ? QColor(96, 96, 96)
											   : laneColor(n.col).darker(240));
		if (n.type == NoteType::Roll)
			p.fillRect(body, QBrush(QColor(255, 170, 60, 150), Qt::BDiagPattern));
		// grip for changing the length
		p.fillRect(QRectF(x + 3, e - 2., w - 6, 4.),
				   selected ? Style::kSelect : QColor(190, 190, 190));
		if (selected) {
			p.setPen(QPen(Style::kSelect, 1.5));
			p.setBrush(Qt::NoBrush);
			p.drawRect(body);
		}
	}
	const QRectF head(x, y - nh / 2, w, nh);
	switch (n.type) {
		case NoteType::Mine:
			p.fillRect(head, QColor(30, 6, 6));
			p.fillRect(head, QBrush(QColor(230, 40, 40), Qt::BDiagPattern));
			p.setPen(QPen(Style::kScratch, 1.5));
			p.setBrush(Qt::NoBrush);
			p.drawRect(head.adjusted(1, 1, -1, -1));
			break;
		case NoteType::Lift:
			p.setPen(QPen(c, 2.));
			p.setBrush(QColor(20, 20, 20));
			p.drawRect(head.adjusted(1, 1, -1, -1));
			break;
		case NoteType::Fake:
		case NoteType::Keysound:
			c.setAlpha(80);
			p.fillRect(head, c);
			p.setPen(Style::kText);
			p.drawText(head, Qt::AlignCenter, n.type == NoteType::Fake ? "F" : "K");
			break;
		default:
			p.fillRect(head, c);
	}
	if (selected) {
		// a white frame, because blue notes are close to the colour of the selection
		p.setPen(QPen(Qt::white, 2.));
		p.setBrush(QColor(77, 195, 255, 150));
		p.drawRect(head.adjusted(-0.5, -0.5, 0.5, 0.5));
	}
	p.setOpacity(1.);
}

void
Canvas::paintNotes(QPainter& p)
{
	const double ra = rowOfY(-40.), rb = rowOfY(height() + 40.);
	const double lo = std::min(ra, rb) - 1., hi = std::max(ra, rb) + 1.;
	const auto& sel = doc_->selection();
	const auto& v = doc_->notes();
	// bodies are drawn with their heads; heads of later notes go on top
	for (const auto& n : v) {
		if (n.row > hi)
			break;
		if (n.end < lo)
			continue;
		paintNote(p, n, !sel.isEmpty() && sel.contains(NoteKey(n)), 1.);
	}
}

void
Canvas::paintGhost(QPainter& p)
{
	if (!hover_ || drag_ == Drag::Minimap || drag_ == Drag::Pan)
		return;
	const int col = colOfX(mouse_.x());
	const bool onField = col >= 0;
	const bool putting = tool_ == Tool::Pen || tool_ == Tool::Brush;
	const int row = snapRow(rowOfY(mouse_.y()), mods_ & Qt::AltModifier);
	const double y = yOfRow(row);
	if (tool_ == Tool::Tempo) {
		if (!onField)
			return;
		const double t = timeOfY(mouse_.y());
		p.setPen(QPen(Style::kSelect, 1., Qt::DashLine));
		p.drawLine(QPointF(fieldX_ - 20, mouse_.y()), QPointF(fieldX_ + fieldW_, mouse_.y()));
		p.setPen(Style::kText);
		p.drawText(QPointF(fieldX_ - kGutter - 60, mouse_.y() - 6), ClockText(t));
		return;
	}
	if (!onField)
		return;
	// what is being drawn, or would be
	if (drag_ == Drag::None && putting) {
		if (hitNote(mouse_).index < 0) {
			Note n;
			n.row = n.end = row;
			n.col = quint8(col);
			n.type = noteType_ == NoteType::Hold || noteType_ == NoteType::Roll ? NoteType::Tap
																				: noteType_;
			paintNote(p, n, false, 0.45);
		}
	}
	if (drag_ == Drag::None && tool_ == Tool::Wave && !(mods_ & (Qt::ShiftModifier | Qt::ControlModifier)))
		for (const auto& n : waveAt(mouse_, rowOfY(mouse_.y()), mouse_, rowOfY(mouse_.y())))
			paintNote(p, n, false, 0.3);
	// place in the song, next to the field
	const QString text =
	  QStringLiteral("1/%1   %2.%3   %4")
		.arg(RowQuant(row))
		.arg(row / kRowsPerMeasure)
		.arg((row % kRowsPerMeasure) / kRowsPerBeat + 1)
		.arg(ClockText(doc_->timing().timeAt(row)));
	const QFontMetricsF fm(font());
	const double w = fm.horizontalAdvance(text) + 14.;
	// left of everything, or right of it when there is no room
	double left = stripsEnd(true) - w - 4.;
	if (left <= 0.)
		left = stripsEnd(false) + 14.;
	if (left + w < width() - (view_.minimap ? kMapWidth : 0.)) {
		const QRectF r(left, y - 10, w, 20);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(24, 24, 24, 235));
		p.drawRoundedRect(r, 4, 4);
		p.setPen(Style::quant(RowQuant(row)));
		p.drawText(r, Qt::AlignCenter, text);
	}
}

void
Canvas::paintChips(QPainter& p)
{
	p.setRenderHint(QPainter::Antialiasing, true);
	for (const auto& c : visibleChips()) {
		const double y = yOfRow(c.row);
		p.setPen(QPen(c.stop ? QColor(255, 170, 60) : Style::kSelect, 1.));
		p.drawLine(QPointF(fieldX_ + fieldW_, y), QPointF(c.rect.left(), y));
		p.setBrush(c.rect.contains(mouse_) ? QColor(52, 52, 52) : QColor(24, 24, 24, 235));
		p.drawRoundedRect(c.rect, 4, 4);
		p.setPen(Style::kText);
		p.drawText(c.rect, Qt::AlignCenter, c.text);
	}
	p.setRenderHint(QPainter::Antialiasing, false);
}

void
Canvas::paintMinimap(QPainter& p)
{
	const double x0 = width() - kMapWidth;
	const double end = songEnd();
	const double dpr = devicePixelRatioF();
	if (mapDirty_ || map_.isNull()) {
		mapDirty_ = false;
		map_ = QPixmap(int(kMapWidth * dpr), std::max(1, int(height() * dpr)));
		map_.setDevicePixelRatio(dpr);
		map_.fill(QColor(8, 8, 8));
		QPainter m(&map_);
		const int h = height();
		std::vector<int> density(size_t(h) + 1, 0), longs(size_t(h) + 1, 0);
		for (const auto& n : doc_->notes()) {
			const double t = doc_->timing().timeAt(n.row);
			const int i = std::clamp(int(t / end * h), 0, h);
			density[size_t(i)]++;
			if (n.isLong())
				longs[size_t(i)]++;
		}
		const int win = std::max(1, int(1. / end * h));
		std::vector<double> smooth(size_t(h) + 1, 0.), smoothL(size_t(h) + 1, 0.);
		double best = 1e-6;
		for (int i = 0; i <= h; i++) {
			double s = 0., sl = 0.;
			for (int k = std::max(0, i - win); k <= std::min(h, i + win); k++) {
				s += density[size_t(k)];
				sl += longs[size_t(k)];
			}
			const double secs = (2. * win + 1.) * end / h;
			smooth[size_t(i)] = s / secs;
			smoothL[size_t(i)] = sl / secs;
			best = std::max(best, s / secs);
		}
		for (int i = 0; i <= h; i++) {
			const double y = view_.downscroll ? h - i : i;
			if (analysis_) {
				const auto pk = analysis_->wave.peak(i * end / h, (i + 1) * end / h);
				const double lw = std::max(pk.low, pk.mid) / 255. * (kMapWidth - 8);
				m.fillRect(QRectF(kMapWidth - lw, y, lw, 1.), QColor(30, 30, 30));
			}
			const double w = smooth[size_t(i)] / best * (kMapWidth - 14);
			const double wl = smoothL[size_t(i)] / best * (kMapWidth - 14);
			m.fillRect(QRectF(4, y, w, 1.), QColor(150, 180, 44));
			m.fillRect(QRectF(4, y, wl, 1.), QColor(200, 200, 200));
		}
	}
	p.drawPixmap(QPointF(x0, 0), map_);
	auto yMap = [&](double t) {
		const double f = std::clamp(t / end, 0., 1.) * height();
		return view_.downscroll ? height() - f : f;
	};
	if (doc_->hasRegion()) {
		const double a = yMap(doc_->timing().timeAt(doc_->regionFrom()));
		const double b = yMap(doc_->timing().timeAt(doc_->regionTo()));
		p.fillRect(QRectF(QPointF(x0, std::min(a, b)), QPointF(width(), std::max(a, b))),
				   QColor(77, 195, 255, 50));
	}
	const double a = yMap(timeOfY(0.)), b = yMap(timeOfY(height()));
	p.setPen(QPen(QColor(237, 237, 237, 120), 1.));
	p.setBrush(QColor(255, 255, 255, 22));
	p.drawRect(QRectF(QPointF(x0 + .5, std::min(a, b)), QPointF(width() - 1.5, std::max(a, b))));
	if (room_ && doc_->hasChart())
		for (const auto& s : seen_)
			if (const Peer* who = room_->peer(s.id); who && who->chart == doc_->chart().uid)
				p.fillRect(QRectF(x0, yMap(s.time) - 1.5, kMapWidth, 3), who->color);
	p.fillRect(QRectF(x0, yMap(now_) - 1, kMapWidth, 2), Style::kLime);
	p.fillRect(QRectF(x0 - 1, 0, 1, height()), Style::kLine);
}

// ------------------------------------------------------------------- people

void
Canvas::setRoom(const Room* room)
{
	room_ = room;
	flashClock_.start();
	connect(room, &Room::moved, this, &Canvas::wake);
	connect(room, &Room::changed, this, &Canvas::wake);
	connect(room, &Room::patched, this, [this](int id, const Patch& patch) {
		const Peer* who = room_->peer(id);
		if (!who || !doc_->hasChart())
			return;
		for (const auto& c : patch.charts)
			if (c.uid == doc_->chart().uid)
				for (const auto& n : c.put)
					if (flashes_.size() < 500)
						flashes_.push_back({ n.row, n.end, n.col, who->color, flashClock_.elapsed() + kFlashMs });
		wake();
	});
}

bool
Canvas::pointer(double& row, double& lane) const
{
	const int col = hover_ && doc_->hasChart() ? colOfX(mouse_.x()) : -1;
	if (col < 0)
		return false;
	const size_t l = size_t(laneOf(col));
	row = rowOfY(mouse_.y());
	lane = col + std::clamp((mouse_.x() - fieldX_ - laneX_[l]) / laneW_[l], 0., 0.99);
	return true;
}

bool
Canvas::followPeople(double dt)
{
	const qint64 now = flashClock_.isValid() ? flashClock_.elapsed() : 0;
	std::erase_if(flashes_, [now](const Flash& f) { return f.until <= now; });
	bool busy = !flashes_.empty();
	if (!room_)
		return busy;
	std::erase_if(seen_, [this](const Seen& s) { return !room_->peer(s.id); });
	const double k = 1. - std::exp(-dt * 14.);
	for (const auto& p : room_->peers()) {
		if (!p.here)
			continue;
		auto it = std::find_if(seen_.begin(), seen_.end(), [&](const Seen& s) { return s.id == p.id; });
		if (it == seen_.end()) {
			seen_.push_back({ p.id, p.now(), p.row, p.lane });
			busy = true;
			continue;
		}
		const double dTime = p.now() - it->time, dRow = p.row - it->row, dLane = p.lane - it->lane;
		// far away: there at once
		it->time += std::abs(dTime) > 8. ? dTime : dTime * k;
		it->row += std::abs(dRow) > 8 * kRowsPerMeasure ? dRow : dRow * k;
		it->lane += dLane * k;
		if (p.rate > 0. || std::abs(dTime) > 0.001 || std::abs(dRow) > 0.3 || std::abs(dLane) > 0.01)
			busy = true;
	}
	return busy;
}

void
Canvas::paintFlashes(QPainter& p)
{
	const qint64 now = flashClock_.isValid() ? flashClock_.elapsed() : 0;
	for (const auto& f : flashes_) {
		if (f.col >= doc_->cols() || f.until <= now)
			continue;
		const size_t l = size_t(laneOf(f.col));
		const double h = noteHeight(), a = yOfRow(f.row), b = yOfRow(f.end);
		QColor c = f.color;
		c.setAlphaF(float(std::min(1., double(f.until - now) / (kFlashMs * 0.7))));
		p.setPen(QPen(c, 3.));
		p.setBrush(Qt::NoBrush);
		p.drawRect(QRectF(QPointF(fieldX_ + laneX_[l] + 1., std::min(a, b) - h / 2. - 2.),
						  QPointF(fieldX_ + laneX_[l] + laneW_[l] - 1., std::max(a, b) + h / 2. + 2.)));
	}
}

void
Canvas::paintPeople(QPainter& p)
{
	if (!room_ || !doc_->hasChart())
		return;
	p.setRenderHint(QPainter::Antialiasing, true);
	const QFontMetricsF fm(font());
	auto tag = [&](const QString& name, const QColor& color, QPointF at) {
		const QRectF r(at.x(), at.y(), fm.horizontalAdvance(name) + 12., fm.height() + 3.);
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawRoundedRect(r, 4, 4);
		p.setPen(QColor(12, 12, 12));
		p.drawText(r, Qt::AlignCenter, name);
	};
	for (const auto& s : seen_) {
		const Peer* who = room_->peer(s.id);
		if (!who || who->chart != doc_->chart().uid)
			continue;
		const QString name = fm.elidedText(who->name, Qt::ElideRight, 130.);
		const double y = yOfTime(s.time);
		if (y > -20. && y < height() + 20.) {
			QColor c = who->color;
			if (std::abs(y - recY_) > 2.) // or it would hide my own
				p.fillRect(QRectF(fieldX_, y - 1., fieldW_, 2.), c);
			// in the first lane, away from the notes when it stands on a line
			tag(name, c, { fieldX_ + 3., y + (view_.downscroll ? 4. : -fm.height() - 7.) });
		}
		const int col = int(s.lane);
		if (!who->pointing || col < 0 || col >= doc_->cols())
			continue;
		const size_t l = size_t(laneOf(col));
		const QPointF at(fieldX_ + laneX_[l] + (s.lane - col) * laneW_[l], yOfRow(s.row));
		if (at.y() < -30. || at.y() > height() + 30.)
			continue;
		const QPolygonF arrow({ at, at + QPointF(0., 17.), at + QPointF(4.6, 13.2), at + QPointF(12.2, 12.6) });
		p.setPen(QPen(QColor(12, 12, 12), 1.5));
		p.setBrush(who->color);
		p.drawPolygon(arrow);
		tag(name, who->color, at + QPointF(11., 15.));
	}
	p.setRenderHint(QPainter::Antialiasing, false);
}

// -------------------------------------------------------------------- mouse

void
Canvas::updateCursor()
{
	Qt::CursorShape s = Qt::ArrowCursor;
	const int col = colOfX(mouse_.x());
	if (drag_ == Drag::Pan || drag_ == Drag::StripMove)
		s = Qt::ClosedHandCursor;
	else if (drag_ == Drag::StripResize)
		s = Qt::SizeHorCursor;
	else if (drag_ == Drag::ResizeTail || drag_ == Drag::TempoLine)
		s = Qt::SizeVerCursor;
	else if (drag_ == Drag::MoveNotes && dragMoved_)
		s = Qt::ClosedHandCursor;
	else if (col >= 0 && doc_->hasChart()) {
		if (tool_ == Tool::Tempo)
			s = Qt::SizeVerCursor;
		else if (tool_ == Tool::Eraser)
			s = Qt::CrossCursor;
		else if (tool_ != Tool::Brush && tool_ != Tool::Wave) {
			const Hit h = hitNote(mouse_);
			if (h.index >= 0)
				s = h.tail ? Qt::SizeVerCursor : Qt::OpenHandCursor;
			else if (tool_ == Tool::Select)
				s = Qt::CrossCursor;
		}
	} else if (hitTempoEvent(mouse_) >= 0)
		s = Qt::PointingHandCursor;
	else if (const int i = stripAt(mouse_); drag_ == Drag::None && i >= 0)
		s = onStripEdge(i, mouse_) ? Qt::SizeHorCursor : Qt::OpenHandCursor;
	if (cursor().shape() != s)
		setCursor(s);
}

void
Canvas::mousePressEvent(QMouseEvent* e)
{
	setFocus();
	if (!doc_->isOpen())
		return;
	mouse_ = e->position();
	mods_ = e->modifiers();
	if (drag_ != Drag::None) {
		// the other button cancels what is being dragged
		if (doc_->editing())
			doc_->rollback();
		drag_ = Drag::None;
		doc_->select(baseSel_);
		update();
		return;
	}
	if (heldEditing_) {
		doc_->commit();
		held_.clear();
		heldEditing_ = false;
	}
	pressClock_.start();
	press_ = lastPos_ = mouse_;
	pressRow_ = lastRow_ = rowOfY(mouse_.y());
	dragMoved_ = false;
	baseSel_ = doc_->selection();
	const bool left = e->button() == Qt::LeftButton;
	const bool right = e->button() == Qt::RightButton;
	const bool shift = mods_ & Qt::ShiftModifier, ctrl = mods_ & Qt::ControlModifier;

	if (e->button() == Qt::MiddleButton) {
		drag_ = Drag::Pan;
		updateCursor();
		return;
	}
	if (view_.minimap && mouse_.x() >= width() - kMapWidth && (left || right)) {
		drag_ = Drag::Minimap;
		updateDrag(true);
		return;
	}
	const int event = hitTempoEvent(mouse_);
	if (event >= 0) {
		if (left)
			emit tempoEditRequested(event);
		else if (right) {
			bool stop = false;
			for (const auto& c : visibleChips())
				if (c.rect.contains(mouse_))
					stop = c.stop;
			if (stop)
				doc_->setStopAt(event, 0.);
			else
				doc_->removeBpmAt(event);
		}
		return;
	}
	if (left && mouse_.x() < fieldX_ && mouse_.x() > fieldX_ - kGutter) {
		drag_ = Drag::Region;
		wake();
		return;
	}
	const int col = colOfX(mouse_.x());
	if (col < 0) {
		if (left)
			doc_->clearSelection();
		if (const int i = stripAt(mouse_); left && i >= 0) {
			strip_ = i;
			drag_ = onStripEdge(i, mouse_) ? Drag::StripResize : Drag::StripMove;
			stripGrab_ = mouse_.x() - stripX_[i];
			// it may stand elsewhere than it was put: a small window, the other strip
			auto& strip = view_.strips[i];
			strip.gap = std::max(0, int(std::lround((strip.left ? fieldX_ - kGutter - stripX_[i] - stripW_[i]
																: stripX_[i] - fieldX_ - fieldW_) - kStripGap)));
			updateCursor();
			return;
		}
		if (right)
			doc_->setRegion(0, 0);
		return;
	}
	if (tool_ == Tool::Tempo) {
		if (left || right) {
			stretch_ = right || ctrl;
			// the beat line nearest to the mouse
			const int row = std::max(0, int(std::lround(pressRow_ / kRowsPerBeat)) * kRowsPerBeat);
			grabbed_.row = row;
			drag_ = Drag::TempoLine;
			doc_->begin(T("Przeciągnięcie siatki", "Drag the grid"));
			updateCursor();
		}
		return;
	}
	if (!doc_->hasChart())
		return;
	if (right || (left && tool_ == Tool::Eraser)) {
		drag_ = Drag::Erase;
		doc_->begin(T("Gumka", "Erase"));
		eraseAlong(mouse_, mouse_);
		return;
	}
	if (!left)
		return;
	if (tool_ == Tool::Brush) {
		drag_ = Drag::Brush;
		doc_->begin(T("Pędzel", "Brush"));
		if (!doc_->selection().isEmpty())
			doc_->clearSelection();
		brushAlong(pressRow_, press_.x(), pressRow_, press_.x());
		wake();
		return;
	}
	if (tool_ == Tool::Wave && !shift && !ctrl) {
		drag_ = Drag::Wave;
		doc_->begin(T("Fala z LN", "LN wave"));
		updateDrag(true);
		wake();
		return;
	}
	const Hit h = hitNote(mouse_);
	if (h.index >= 0) {
		grabbed_ = doc_->notes()[h.index];
		const qint64 key = NoteKey(grabbed_);
		if (h.tail || (shift && tool_ == Tool::Pen)) {
			// the end of a hold, or Shift on a note: change the length
			drag_ = Drag::ResizeTail;
			doc_->begin(T("Długość holda", "Hold length"));
			doc_->clearSelection();
			wake();
			updateCursor();
			return;
		}
		if (shift || (ctrl && tool_ == Tool::Select)) {
			auto s = doc_->selection();
			if (s.contains(key))
				s.remove(key);
			else
				s.insert(key);
			doc_->select(s);
			return;
		}
		if (!doc_->selection().contains(key))
			doc_->select({ key });
		dragSel_ = doc_->selection();
		drag_ = Drag::MoveNotes;
		doc_->begin(ctrl ? T("Kopia nut", "Copy notes") : T("Przesunięcie nut", "Move notes"));
		wake();
		return;
	}
	if (tool_ == Tool::Select || shift || ctrl) {
		drag_ = Drag::BoxSelect;
		if (!ctrl && !shift)
			doc_->clearSelection();
		if (tool_ == Tool::Pen && !ctrl)
			doc_->clearSelection();
		baseSel_ = doc_->selection();
		wake();
		return;
	}
	// pen on an empty place
	doc_->clearSelection();
	drag_ = Drag::NewNote;
	newCol_ = col;
	grabbed_ = Note();
	grabbed_.row = grabbed_.end = snapRow(pressRow_, mods_ & Qt::AltModifier);
	grabbed_.col = quint8(col);
	doc_->begin(T("Nowa nuta", "New note"));
	updateDrag(true);
	wake();
}

void
Canvas::mouseMoveEvent(QMouseEvent* e)
{
	mouse_ = e->position();
	mods_ = e->modifiers();
	hover_ = true;
	if (drag_ != Drag::None) {
		if (!dragMoved_ && (mouse_ - press_).manhattanLength() > 4.)
			dragMoved_ = true;
		updateDrag(true);
	}
	updateCursor();
	update();
	emit pointed();
}

void
Canvas::leaveEvent(QEvent*)
{
	hover_ = false;
	update();
	emit pointed();
}

void
Canvas::mouseDoubleClickEvent(QMouseEvent* e)
{
	mousePressEvent(e);
}

void
Canvas::updateDrag(bool moved)
{
	const auto& tm = doc_->timing();
	const bool fine = mods_ & Qt::AltModifier;
	// while the song plays the field moves under a still mouse
	if (!moved && !isPlaying() && !(dragMoved_ && timer_.isActive()))
		return;
	switch (drag_) {
		case Drag::None:
			break;
		case Drag::Pan: {
			const double d = mouse_.y() - lastPos_.y();
			lastPos_ = mouse_;
			if (d != 0. && !isPlaying())
				seek(target_ + (view_.downscroll ? d : -d) / pps_, false);
			break;
		}
		case Drag::Minimap: {
			if (!moved)
				break;
			double f = std::clamp(mouse_.y() / std::max(1, height()), 0., 1.);
			if (view_.downscroll)
				f = 1. - f;
			seek(f * songEnd(), false);
			break;
		}
		case Drag::StripMove: {
			if (!moved || !dragMoved_)
				break;
			auto& strip = view_.strips[strip_];
			const int other = kStrips - 1 - strip_;
			// it goes to the other side when its middle passes the middle of the lanes
			const double x = mouse_.x() - stripGrab_, mid = x + stripW_[strip_] / 2.;
			strip.left = mid < fieldX_ + fieldW_ / 2.;
			// and past the other strip in the same way
			if (view_.strips[other].on && view_.strips[other].left == strip.left)
				view_.inner = (mid < stripX_[other] + stripW_[other] / 2.) == strip.left ? other : strip_;
			layoutLanes();
			const double gap = strip.left ? fieldX_ - kGutter - x - stripW_[strip_] : x - fieldX_ - fieldW_;
			strip.gap = std::max(0, int(std::lround(gap - kStripGap)));
			layoutStrips();
			break;
		}
		case Drag::StripResize: {
			if (!moved || !dragMoved_)
				break;
			// the edge at the lanes stays where it is
			auto& strip = view_.strips[strip_];
			const double w = strip.left ? stripX_[strip_] + stripW_[strip_] - mouse_.x() : mouse_.x() - stripX_[strip_];
			strip.width = int(std::lround(std::clamp(w, kStripMin, kStripMax)));
			layoutLanes();
			break;
		}
		case Drag::Region: {
			if (!dragMoved_)
				break;
			const int a = int(std::lround(pressRow_ / kRowsPerBeat)) * kRowsPerBeat;
			const int b =
			  int(std::lround(rowOfY(mouse_.y()) / kRowsPerBeat)) * kRowsPerBeat;
			if (doc_->regionFrom() != std::min(a, b) || doc_->regionTo() != std::max(a, b))
				doc_->setRegion(a, b);
			break;
		}
		case Drag::NewNote: {
			const int row = snapRow(rowOfY(mouse_.y()), fine);
			const int from = grabbed_.row;
			doc_->restart();
			Note n;
			n.type = noteType_;
			// a quick click while the song plays is a tap, though the field
			// has moved on under the mouse
			const bool quick = isPlaying() && !dragMoved_ && pressClock_.elapsed() < 300;
			if (!quick && std::abs(mouse_.y() - yOfRow(from)) > 6. && row != from) {
				n.row = std::min(from, row);
				n.end = std::max(from, row);
				if (noteType_ != NoteType::Roll)
					n.type = NoteType::Hold;
			} else {
				// no length yet: the note follows the mouse to other lanes
				const int c = colOfX(mouse_.x());
				if (c >= 0)
					newCol_ = c;
				n.row = n.end = from;
				if (n.isLong())
					n.type = NoteType::Tap;
			}
			n.col = quint8(newCol_);
			doc_->insert(n);
			break;
		}
		case Drag::MoveNotes: {
			if (!dragMoved_)
				break;
			const double want = grabbed_.row + (rowOfY(mouse_.y()) - pressRow_);
			int dr = snapRow(want, fine) - grabbed_.row;
			// a note off the grid stays off it until it really moves
			if (std::abs(want - grabbed_.row) < kRowsPerMeasure / double(snap_) * 0.5 && !fine)
				dr = 0;
			int dl = laneOf(colOfX(mouse_.x(), true)) - laneOf(grabbed_.col);
			QVector<Note> v;
			int lmin = 1000, lmax = -1, rmin = 1 << 30;
			for (const auto& n : doc_->notesBefore())
				if (dragSel_.contains(NoteKey(n))) {
					v.push_back(n);
					lmin = std::min(lmin, laneOf(n.col));
					lmax = std::max(lmax, laneOf(n.col));
					rmin = std::min(rmin, n.row);
				}
			dl = std::clamp(dl, -lmin, int(laneX_.size()) - 1 - lmax);
			dr = std::max(dr, -rmin);
			doc_->restart();
			const bool copy = mods_ & Qt::ControlModifier;
			if (dr || dl) {
				if (!copy)
					doc_->removeKeys(dragSel_);
				QSet<qint64> keys;
				for (auto& n : v) {
					n.row += dr;
					n.end += dr;
					n.col = quint8(laneCol_[size_t(laneOf(n.col) + dl)]);
					keys.insert(NoteKey(n));
				}
				doc_->insertMany(v);
				doc_->select(keys);
			} else {
				doc_->setNotes(doc_->notesBefore());
				doc_->select(dragSel_);
			}
			break;
		}
		case Drag::ResizeTail: {
			if (!dragMoved_)
				break;
			const int row = snapRow(rowOfY(mouse_.y()), fine);
			doc_->restart();
			const int i = doc_->find(grabbed_.row, grabbed_.col);
			if (i < 0)
				break;
			doc_->removeNoteAt(i);
			Note n = grabbed_;
			if (!n.isLong())
				n.type = noteType_ == NoteType::Roll ? NoteType::Roll : NoteType::Hold;
			n.end = std::max(row, n.row);
			doc_->insert(n);
			break;
		}
		case Drag::BoxSelect: {
			if (!dragMoved_)
				break;
			const double row = rowOfY(mouse_.y());
			const double lo = std::min(row, pressRow_), hi = std::max(row, pressRow_);
			const double xa = std::min(press_.x(), mouse_.x()) - fieldX_;
			const double xb = std::max(press_.x(), mouse_.x()) - fieldX_;
			auto s = baseSel_;
			for (const auto& n : doc_->notes()) {
				if (n.row > hi)
					break;
				if (n.row < lo)
					continue;
				const size_t l = size_t(laneOf(n.col));
				if (laneX_[l] + laneW_[l] > xa && laneX_[l] < xb)
					s.insert(NoteKey(n));
			}
			doc_->select(s);
			break;
		}
		case Drag::Erase:
			eraseAlong(lastPos_, mouse_);
			lastPos_ = mouse_;
			break;
		case Drag::Brush: {
			const double row = rowOfY(mouse_.y());
			brushAlong(lastRow_, lastPos_.x(), row, mouse_.x());
			lastRow_ = row;
			lastPos_ = mouse_;
			break;
		}
		case Drag::Wave: {
			// while the song plays a click stays where it was made
			const bool still = !dragMoved_;
			const auto v = waveAt(press_, pressRow_, still ? press_ : mouse_,
								  still ? pressRow_ : rowOfY(mouse_.y()));
			doc_->restart();
			doc_->insertMany(v);
			QSet<qint64> keys;
			for (const auto& n : v)
				keys.insert(NoteKey(n));
			doc_->select(keys);
			break;
		}
		case Drag::TempoLine: {
			if (!dragMoved_ || !moved)
				break;
			doc_->restart();
			// the time under the mouse, pulled to a sound that starts there
			double t = timeOfY(mouse_.y());
			if (analysis_ && !fine) {
				double best = 9. / pps_;
				for (const auto& o : analysis_->onsets)
					if (std::abs(o.time - t) < best) {
						best = std::abs(o.time - t);
						t = o.time;
						break;
					}
			}
			const int row = grabbed_.row;
			const auto& bpms = doc_->file().bpms;
			int base = 0;
			for (const auto& b : bpms)
				if (b.row < row)
					base = b.row;
			const bool move = !stretch_ || row == 0;
			if (move) {
				// slide the whole grid
				doc_->setOffset(doc_->file().offset - (t - tm.timeAt(row)));
			} else {
				// the last tempo change stays, the tempo after it gives
				const double from = tm.timeAt(base + 1e-3);
				const double len = t - from;
				const double bpm = 60. * (row - base) / kRowsPerBeat / len;
				if (len > 0.02 && bpm > 10. && bpm < 2000.)
					doc_->setBpmAt(base, bpm);
			}
			break;
		}
	}
}

void
Canvas::endDrag()
{
	const Drag d = drag_;
	if (d == Drag::Wave && wave_.shape == WaveStyle::Sweep)
		sweep_ = sweepNow();
	drag_ = Drag::None;
	switch (d) {
		case Drag::NewNote:
		case Drag::Erase:
		case Drag::Brush:
		case Drag::Wave:
		case Drag::ResizeTail:
		case Drag::TempoLine:
			doc_->commit();
			break;
		case Drag::MoveNotes:
			if (dragMoved_)
				doc_->commit();
			else {
				doc_->rollback();
				doc_->select({ NoteKey(grabbed_) });
			}
			break;
		case Drag::Region:
			if (!dragMoved_) {
				// a plain click on the measure numbers goes there
				doc_->setRegion(0, 0);
				seekRow(snapRow(pressRow_));
			}
			break;
		default:
			break;
	}
	updateCursor();
	update();
}

void
Canvas::mouseReleaseEvent(QMouseEvent* e)
{
	mouse_ = e->position();
	mods_ = e->modifiers();
	if (drag_ == Drag::None || e->buttons() != Qt::NoButton)
		return;
	if (dragMoved_)
		updateDrag(true);
	endDrag();
}

void
Canvas::wheelEvent(QWheelEvent* e)
{
	if (!doc_->isOpen())
		return;
	const QPoint a = e->angleDelta();
	static int acc = 0;
	acc += a.y() ? a.y() : a.x();
	const int steps = acc / 120;
	acc -= steps * 120;
	if (!steps)
		return;
	const auto m = e->modifiers();
	if (m & Qt::ControlModifier) {
		setZoom(pps_ * std::pow(1.15, steps));
		return;
	}
	if (m & (Qt::ShiftModifier | Qt::AltModifier)) {
		stepSnap(steps);
		return;
	}
	const int dir = (steps > 0) == view_.downscroll ? 1 : -1;
	// 24ths and finer would crawl: at least an eighth of a beat per notch
	double step = double(kRowsPerMeasure) / snap_;
	step *= std::max(1., std::ceil(kRowsPerBeat / 4. / step - 1e-6));
	if (isPlaying())
		step = kRowsPerBeat;
	for (int i = 0; i < std::abs(steps); i++)
		stepRows(dir, step);
}

void
Canvas::eraseAlong(QPointF from, QPointF to)
{
	const double len = std::hypot(to.x() - from.x(), to.y() - from.y());
	const int n = std::max(1, int(len / 4.));
	for (int i = 0; i <= n; i++) {
		const QPointF p = from + (to - from) * (double(i) / n);
		const Hit h = hitNote(p);
		if (h.index >= 0)
			doc_->removeNoteAt(h.index);
	}
}

// Puts a tap on every snap line the brush crosses, in the lane it is in then
void
Canvas::brushAlong(double fromRow, double fromX, double toRow, double toX)
{
	const double step = double(kRowsPerMeasure) / snap_;
	const double ka = fromRow / step, kb = toRow / step;
	const int dir = kb >= ka ? 1 : -1;
	auto put = [&](double k, double x) {
		const int row = int(std::lround(k * step));
		const int col = colOfX(x);
		if (row < 0 || col < 0 || doc_->covering(row, col) >= 0)
			return;
		Note n;
		n.row = n.end = row;
		n.col = quint8(col);
		n.type = noteType_ == NoteType::Hold || noteType_ == NoteType::Roll ? NoteType::Tap
																			: noteType_;
		doc_->insert(n);
	};
	const double first = std::round(ka), last = std::round(kb);
	if (first == last) {
		// sideways along one line: every lane that was crossed
		const int n = std::max(1, int(std::abs(toX - fromX) / 6.));
		for (int i = 0; i <= n; i++)
			put(last, fromX + (toX - fromX) * i / n);
		return;
	}
	for (double k = first; dir > 0 ? k <= last : k >= last; k += dir) {
		const double f = std::clamp((k - ka) / (kb - ka), 0., 1.);
		put(k, fromX + (toX - fromX) * f);
	}
}

// The waves of a stroke: as many whole ones as fit best, one for a click. They
// start on the side the stroke begins at. A stroke across three lanes or more
// keeps to those, any other takes the whole hand.
QVector<Note>
Canvas::waveAt(QPointF from, double fromRow, QPointF to, double toRow) const
{
	const bool fine = mods_ & Qt::AltModifier;
	const int r0 = snapRow(fromRow, fine), r1 = snapRow(toRow, fine);
	int a = laneOf(colOfX(from.x(), true)), b = laneOf(colOfX(to.x(), true));
	const int n = int(laneCol_.size());
	QVector<int> lanes;
	if (std::abs(a - b) < 2) {
		const auto* style = FindStyle(doc_->chart().stepsType);
		int lo = 0, hi = n - 1;
		if (n >= 10 && n % 2 == 0)
			(a < n / 2 ? hi : lo) = a < n / 2 ? n / 2 - 1 : n / 2;
		// not over the scratch, unless it is asked for
		if (style && int(qstrlen(style->lanes)) >= n) {
			while (lo < hi && style->lanes[lo] == 's')
				lo++;
			while (hi > lo && style->lanes[hi] == 's')
				hi--;
		}
		const bool right = 2 * a >= lo + hi;
		a = right ? hi : lo;
		b = right ? lo : hi;
	}
	for (int l = a; a <= b ? l <= b : l >= b; l += a <= b ? 1 : -1)
		lanes.push_back(laneCol_[size_t(l)]);
	const auto type = noteType_ == NoteType::Roll ? NoteType::Roll : NoteType::Hold;
	if (wave_.shape == WaveStyle::Sweep)
		return MakeSweep(sweepNow(), wave_.fill, r0, lanes, type);
	const int len = std::abs(r1 - r0);
	int rows = wave_.rows, count = 1;
	if (rows > 0)
		count = std::max(1, int(std::lround(double(len) / rows)));
	else
		rows = len > 0 ? len : kRowsPerMeasure / 2;
	const int start = r1 < r0 ? std::max(0, r0 - rows * count) : r0;
	return MakeWaves(wave_, start, rows, count, lanes, type);
}

// A sweep grows and shrinks with the way the mouse went since the press. That
// is measured on the screen, so it does not run off while the song plays.
SweepSize
Canvas::sweepNow() const
{
	if (drag_ != Drag::Wave || !dragMoved_)
		return sweep_;
	return StretchSweep(sweep_, rowOfY(mouse_.y()) - rowOfY(press_.y()), mods_ & Qt::ShiftModifier);
}

void
Canvas::selectRegionNotes()
{
	QSet<qint64> s;
	const bool all = !doc_->hasRegion();
	for (const auto& n : doc_->notes())
		if (all || (n.row >= doc_->regionFrom() && n.row < doc_->regionTo()))
			s.insert(NoteKey(n));
	doc_->select(s);
}

// ---------------------------------------------------------- lane keys

void
Canvas::laneKey(int lane, bool down)
{
	if (!doc_->hasChart() || lane < 0 || lane >= int(laneCol_.size()) ||
		drag_ != Drag::None)
		return;
	const int col = laneCol_[size_t(lane)];
	if (down) {
		const int row = cursorRow();
		if (!isPlaying() && !heldEditing_) {
			const int i = doc_->find(row, col);
			if (i >= 0) {
				doc_->begin(T("Usunięcie nuty", "Delete note"));
				doc_->removeNoteAt(i);
				doc_->commit();
				return;
			}
		}
		if (!heldEditing_ || !doc_->editing()) {
			held_.clear();
			doc_->begin(T("Nuty z klawiatury", "Notes from the keyboard"));
			heldEditing_ = true;
		}
		held_.push_back({ col, row, row, now_, true });
		refreshHeld();
		return;
	}
	bool any = false;
	for (auto& h : held_) {
		if (h.col == col)
			h.down = false;
		any = any || h.down;
	}
	if (heldEditing_ && !any) {
		doc_->commit();
		held_.clear();
		heldEditing_ = false;
	}
}

void
Canvas::refreshHeld()
{
	if (!heldEditing_ || !doc_->editing())
		return;
	const int row = cursorRow();
	for (auto& h : held_)
		if (h.down) {
			// while playing a normal key press is a tap, however long it felt
			const bool isLong = !isPlaying() || now_ - h.time > 0.3;
			h.end = isLong ? std::max(h.row, row) : h.row;
		}
	doc_->restart();
	for (const auto& h : held_) {
		Note n;
		n.row = h.row;
		n.end = h.end;
		n.col = quint8(h.col);
		n.type = h.end > h.row ? (noteType_ == NoteType::Roll ? NoteType::Roll : NoteType::Hold)
							   : (noteType_ == NoteType::Hold || noteType_ == NoteType::Roll
									? NoteType::Tap
									: noteType_);
		doc_->insert(n);
	}
}
