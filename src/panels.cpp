#include "panels.h"
#include "i18n.h"
#include "o2jam.h"
#include "style.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

namespace {
QLabel*
Head(const QString& t)
{
	auto* l = new QLabel(t);
	l->setObjectName("head");
	return l;
}

QLabel*
Hint(const QString& t)
{
	auto* l = new QLabel(t);
	l->setObjectName("hint");
	l->setWordWrap(true);
	return l;
}

// Clicks leave the keyboard with the note field
QPushButton*
Button(const QString& t, const QString& tip = {})
{
	auto* b = new QPushButton(t);
	b->setFocusPolicy(Qt::TabFocus);
	b->setToolTip(tip);
	return b;
}

QVBoxLayout*
Page(QWidget* w)
{
	auto* v = new QVBoxLayout(w);
	v->setContentsMargins(14, 8, 14, 14);
	v->setSpacing(7);
	return v;
}

QHBoxLayout*
Row(std::initializer_list<QWidget*> l)
{
	auto* h = new QHBoxLayout;
	h->setSpacing(6);
	for (auto* w : l)
		h->addWidget(w);
	return h;
}

// Somebody else's change must not wipe what is being typed here
bool
Typing(const Document* doc, const QWidget* w)
{
	auto* e = qobject_cast<const QLineEdit*>(w);
	if (!e)
		e = w->findChild<const QLineEdit*>();
	return doc->isShared() && w->hasFocus() && e && e->isModified();
}

int
BeatRow(double row)
{
	return int(std::lround(row / kRowsPerBeat)) * kRowsPerBeat;
}

QString
Place(int row)
{
	return QStringLiteral("%1.%2")
	  .arg(row / kRowsPerMeasure)
	  .arg(Style::number(double(row % kRowsPerMeasure) / kRowsPerBeat + 1., 3));
}
} // namespace

// --------------------------------------------------------------------- sync

SyncPanel::SyncPanel(Document* doc, Canvas* canvas, QWidget* parent)
  : QWidget(parent)
  , doc_(doc)
  , canvas_(canvas)
{
	auto* v = Page(this);
	v->addWidget(Head(T("Szukanie BPM", "Find the BPM")));
	min_ = new QSpinBox;
	max_ = new QSpinBox;
	min_->setRange(30, 400);
	max_->setRange(40, 600);
	min_->setValue(89);
	max_->setValue(205);
	auto* range = new QHBoxLayout;
	range->addWidget(new QLabel(T("Zakres", "Range")));
	range->addStretch();
	range->addWidget(min_);
	range->addWidget(new QLabel("–"));
	range->addWidget(max_);
	range->addWidget(new QLabel("BPM"));
	v->addLayout(range);
	find_ = Button(T("Znajdź BPM", "Find BPM"));
	find_->setObjectName("accent");
	v->addWidget(find_);
	scope_ = Hint({});
	v->addWidget(scope_);
	list_ = new QListWidget;
	list_->setFocusPolicy(Qt::ClickFocus);
	list_->setFixedHeight(132);
	v->addWidget(list_);
	apply_ = Button(T("Ustaw BPM i offset", "Use this BPM and offset"));
	apply_->setEnabled(false);
	v->addWidget(apply_);

	v->addSpacing(4);
	v->addWidget(Head(T("Teraz w charcie", "In the chart now")));
	bpm_ = new QLabel;
	bpm_->setObjectName("big");
	v->addWidget(bpm_);
	auto* half = Button("÷2", T("Tempo o połowę mniejsze. Nuty zostają w tych samych miejscach muzyki.",
								"Half the tempo. The notes stay where they are in the music."));
	auto* twice = Button("×2", T("Tempo dwa razy większe. Nuty zostają w tych samych miejscach muzyki.",
								 "Twice the tempo. The notes stay where they are in the music."));
	tap_ = Button(T("Wystukaj", "Tap"),
				  T("Klikaj w rytm muzyki, pokaże się tempo", "Click along with the music to get its tempo"));
	v->addLayout(Row({ half, twice, tap_ }));

	offset_ = new QDoubleSpinBox;
	offset_->setRange(-3600., 3600.);
	offset_->setDecimals(4);
	offset_->setSingleStep(0.001);
	offset_->setKeyboardTracking(false);
	auto* off = new QHBoxLayout;
	off->addWidget(new QLabel(T("Offset", "Offset")));
	off->addStretch();
	offset_->setFixedWidth(110);
	off->addWidget(offset_);
	off->addWidget(new QLabel("s"));
	v->addLayout(off);
	auto* grid = new QHBoxLayout;
	grid->setSpacing(6);
	for (const int ms : { -10, -1, 1, 10 }) {
		auto* b = Button((ms > 0 ? "+" : "−") + QString::number(std::abs(ms)) + " ms",
						 T("Przesuń siatkę względem muzyki", "Move the grid against the music"));
		connect(b, &QPushButton::clicked, this, [this, ms] {
			// a later grid is a smaller #OFFSET
			doc_->setOffset(doc_->file().offset - ms / 1000.);
		});
		grid->addWidget(b);
	}
	v->addLayout(grid);

	v->addWidget(Head(T("Beat i takt", "Beat and measure")));
	auto* beats = new QHBoxLayout;
	beats->setSpacing(6);
	for (const int half2 : { -2, -1, 1, 2 }) {
		auto* b = Button(half2 == -2   ? "−1 beat"
						 : half2 == -1 ? "−½"
						 : half2 == 1  ? "+½"
									   : "+1 beat",
						 T("Przesuń linie siatki. Nuty zostają przy muzyce.",
						   "Move the grid lines. The notes stay with the music."));
		connect(b, &QPushButton::clicked, this, [this, half2] {
			doc_->shiftGrid(half2 * kRowsPerBeat / 2);
		});
		beats->addWidget(b);
	}
	v->addLayout(beats);
	auto* measure = Button(T("Takt zaczyna się na playheadzie", "Measure starts at the playhead"),
						   T("Najbliższy beat staje się pierwszym beatem taktu",
							 "The nearest beat becomes the first of its measure"));
	v->addWidget(measure);
	auto* here = Button(T("Beat dokładnie na playheadzie", "Beat exactly at the playhead"),
						T("Przesuwa całą siatkę tak, żeby najbliższy beat trafił w to miejsce",
						  "Moves the whole grid so the nearest beat is right here"));
	v->addWidget(here);
	onsets_ = new QCheckBox(T("Pokaż początki dźwięków", "Show where sounds start"));
	v->addWidget(onsets_);
	v->addWidget(Hint(
	  T("Narzędzie Siatka (S): lewy przycisk przesuwa całą siatkę, prawy rozciąga tempo od "
		"ostatniej zmiany BPM. Linia przyciąga się do dźwięków.",
		"Grid tool (S): the left button moves the whole grid, the right one stretches the "
		"tempo from the last BPM change. The line snaps to sounds.")));
	v->addStretch();

	connect(find_, &QPushButton::clicked, this, &SyncPanel::findBpm);
	connect(apply_, &QPushButton::clicked, this, [this] { applyResult(list_->currentRow()); });
	connect(list_, &QListWidget::itemDoubleClicked, this, [this] {
		applyResult(list_->currentRow());
	});
	connect(list_, &QListWidget::currentRowChanged, this, [this](int i) {
		apply_->setEnabled(i >= 0);
	});
	connect(half, &QPushButton::clicked, this, [this] { doc_->scaleTempo(0.5); });
	connect(twice, &QPushButton::clicked, this, [this] { doc_->scaleTempo(2.); });
	connect(tap_, &QPushButton::pressed, this, &SyncPanel::tap);
	connect(offset_, &QDoubleSpinBox::valueChanged, this, [this](double x) {
		if (!filling_)
			doc_->setOffset(x);
	});
	connect(measure, &QPushButton::clicked, this, [this] {
		doc_->shiftGrid(BeatRow(canvas_->cursorRowExact()) % kRowsPerMeasure);
	});
	connect(here, &QPushButton::clicked, this, [this] {
		const int r = BeatRow(canvas_->cursorRowExact());
		doc_->setOffset(doc_->file().offset -
						(canvas_->targetTime() - doc_->timing().timeAt(r)));
	});
	connect(onsets_, &QCheckBox::toggled, this, [this](bool on) {
		auto view = canvas_->view();
		view.onsets = on;
		canvas_->setView(view);
	});
	connect(doc_, &Document::changed, this, [this](int what) {
		if (what & Document::FileChanged) {
			results_.clear();
			list_->clear();
			apply_->setEnabled(false);
		}
		if (what & (Document::TimingChanged | Document::RegionChanged | Document::FileChanged))
			refresh();
	});
	songLoading();
	refresh();
}

void
SyncPanel::songLoading()
{
	find_->setEnabled(false);
}

void
SyncPanel::analysisReady()
{
	find_->setEnabled(canvas_->analysis() && !canvas_->analysis()->onsets.empty());
}

void
SyncPanel::refresh()
{
	filling_ = true;
	const auto& f = doc_->file();
	if (!Typing(doc_, offset_))
		offset_->setValue(f.offset);
	QString t = Style::number(f.bpms.isEmpty() ? 120. : f.bpms[0].bpm, 3) + " BPM";
	if (f.bpms.size() > 1)
		t += T(" + zmiany", " + changes");
	bpm_->setText(t);
	scope_->setText(
	  doc_->hasRegion()
		? T("Szuka tylko w zaznaczonym fragmencie i ustawi tempo od jego początku.",
			"Looks only at the marked part and sets the tempo from its start.")
		: T("Szuka w całym utworze. Tempo się zmienia? Zaznacz fragment, przeciągając po "
			"numerach taktów.",
			"Looks at the whole song. If the tempo changes, mark a part by dragging over "
			"the measure numbers."));
	filling_ = false;
}

void
SyncPanel::findBpm()
{
	const auto* a = canvas_->analysis();
	if (!a || a->onsets.empty())
		return;
	TempoOptions opt;
	opt.minBpm = std::min(min_->value(), max_->value() - 5);
	opt.maxBpm = max_->value();
	double from = 0., to = a->seconds + 1.;
	regionResults_ = doc_->hasRegion();
	if (regionResults_) {
		from = doc_->timing().timeAt(doc_->regionFrom()) - 0.03;
		to = doc_->timing().timeAt(doc_->regionTo()) - 0.03;
	}
	setCursor(Qt::WaitCursor);
	results_ = FindTempo(a->onsets, from, to, opt);
	unsetCursor();
	list_->clear();
	for (const auto& r : results_)
		list_->addItem(QStringLiteral("%1 BPM   ·   %2%")
						 .arg(Style::number(r.bpm, 3))
						 .arg(std::lround(r.fitness * 100.)));
	if (results_.empty()) {
		emit message(T("Za mało wyraźnych dźwięków, żeby znaleźć tempo",
					   "Not enough clear sounds to find a tempo"));
		return;
	}
	list_->setCurrentRow(0);
}

void
SyncPanel::applyResult(int i)
{
	const auto* a = canvas_->analysis();
	if (i < 0 || i >= int(results_.size()) || !a)
		return;
	const auto& r = results_[size_t(i)];
	const double beat = 60. / r.bpm;
	if (regionResults_ && doc_->hasRegion()) {
		const int row = BeatRow(doc_->regionFrom());
		const double want = doc_->timing().timeAt(row);
		const double at = r.beat + std::round((want - r.beat) / beat) * beat;
		if (row > 0) {
			doc_->setTempoFrom(row, r.bpm, at, doc_->regionTo());
			emit message(T("Ustawiono %1 BPM od taktu %2", "Set %1 BPM from measure %2")
						   .arg(Style::number(r.bpm, 3))
						   .arg(Place(row)));
			return;
		}
	}
	bool notes = false;
	for (const auto& c : doc_->file().charts)
		notes = notes || !c.notes.isEmpty();
	double beat0;
	if (notes) {
		// there is a chart already: stay with the beat it is on
		const double old = -doc_->file().offset;
		beat0 = r.beat + std::round((old - r.beat) / beat) * beat;
	} else {
		// the last measure line before the first sound
		const double first = a->onsets.front().time + 0.03;
		beat0 = r.downbeat + std::floor((first - r.downbeat) / (beat * 4.)) * beat * 4.;
	}
	doc_->setTempo(r.bpm, beat0);
	emit message(T("Ustawiono %1 BPM, offset %2 s", "Set %1 BPM, offset %2 s")
				   .arg(Style::number(r.bpm, 3))
				   .arg(doc_->file().offset, 0, 'f', 3));
}

void
SyncPanel::tap()
{
	const double t = tapClock_.isValid() ? tapClock_.elapsed() / 1000. : 1e9;
	if (!tapClock_.isValid() || (!taps_.empty() && t - taps_.back() > 2.5)) {
		taps_.clear();
		tapClock_.start();
	}
	taps_.push_back(tapClock_.elapsed() / 1000.);
	if (taps_.size() < 4) {
		tap_->setText(QStringLiteral("%1…").arg(taps_.size()));
		return;
	}
	// straight line through the taps
	const double n = double(taps_.size());
	double sx = 0, sy = 0, sxx = 0, sxy = 0;
	for (size_t i = 0; i < taps_.size(); i++) {
		sx += double(i);
		sy += taps_[i];
		sxx += double(i) * double(i);
		sxy += double(i) * taps_[i];
	}
	const double beat = (n * sxy - sx * sy) / (n * sxx - sx * sx);
	// at a changed speed the taps are for the speed that was heard
	tap_->setText(QString::number(60. / beat, 'f', 1));
}

// -------------------------------------------------------------------- tempo

TempoPanel::TempoPanel(Document* doc, Canvas* canvas, QWidget* parent)
  : QWidget(parent)
  , doc_(doc)
  , canvas_(canvas)
{
	auto* v = Page(this);
	v->addWidget(Head(T("Na playheadzie", "At the playhead")));
	where_ = new QLabel;
	v->addWidget(where_);
	auto* f = new QGridLayout;
	f->setHorizontalSpacing(6);
	bpm_ = new QDoubleSpinBox;
	bpm_->setRange(1., 100000.);
	bpm_->setDecimals(3);
	stop_ = new QDoubleSpinBox;
	stop_->setRange(0., 600.);
	stop_->setDecimals(3);
	stop_->setSingleStep(0.01);
	auto* setBpm = Button(T("Wstaw", "Set"),
						  T("BPM od tego miejsca", "BPM from here on"));
	removeBpm_ = Button(T("Usuń", "Remove"));
	auto* setStop = Button(T("Wstaw", "Set"),
						   T("Zatrzymanie po nutach w tym miejscu; 0 usuwa",
							 "A stop after the notes here; 0 removes it"));
	f->addWidget(new QLabel("BPM"), 0, 0);
	f->addWidget(bpm_, 0, 1);
	f->addWidget(setBpm, 0, 2);
	f->addWidget(removeBpm_, 0, 3);
	f->addWidget(new QLabel("Stop (s)"), 1, 0);
	f->addWidget(stop_, 1, 1);
	f->addWidget(setStop, 1, 2);
	f->setColumnStretch(1, 1);
	v->addLayout(f);
	v->addWidget(Head(T("Zmiany tempa w utworze", "Tempo changes in the song")));
	list_ = new QListWidget;
	list_->setFocusPolicy(Qt::ClickFocus);
	v->addWidget(list_, 1);
	v->addWidget(Hint(T("Kliknij, żeby tam przejść. Na polu gry prawy przycisk na etykiecie usuwa zmianę.",
						"Click to go there. On the field, the right button on a label removes it.")));

	connect(setBpm, &QPushButton::clicked, this, [this] {
		doc_->setBpmAt(row(), bpm_->value());
		canvas_->setFocus();
	});
	connect(removeBpm_, &QPushButton::clicked, this, [this] { doc_->removeBpmAt(row()); });
	connect(setStop, &QPushButton::clicked, this, [this] {
		doc_->setStopAt(row(), stop_->value());
		canvas_->setFocus();
	});
	connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* i) {
		canvas_->seekRow(i->data(Qt::UserRole).toInt());
	});
	connect(canvas_, &Canvas::moved, this, [this] {
		if (isVisible() && !canvas_->isPlaying())
			refresh();
	});
	connect(canvas_, &Canvas::snapChanged, this, &TempoPanel::refresh);
	connect(doc_, &Document::changed, this, [this](int what) {
		if (what & (Document::TimingChanged | Document::FileChanged)) {
			shownRow_ = -1;
			refresh();
			refreshList();
		}
	});
	refresh();
	refreshList();
}

int
TempoPanel::row() const
{
	return canvas_->cursorRow();
}

void
TempoPanel::editAt(int r)
{
	canvas_->seekRow(r);
	shownRow_ = -1;
	refresh();
	bpm_->setFocus();
	bpm_->selectAll();
}

void
TempoPanel::refresh()
{
	const int r = row();
	if (r == shownRow_)
		return;
	shownRow_ = r;
	where_->setText(T("Takt %1", "Measure %1").arg(Place(r)));
	if (!Typing(doc_, bpm_))
		bpm_->setValue(doc_->timing().bpmAt(r));
	double s = 0.;
	for (const auto& p : doc_->file().stops)
		if (p.row == r)
			s = p.sec;
	if (!Typing(doc_, stop_))
		stop_->setValue(s);
	bool has = false;
	for (const auto& b : doc_->file().bpms)
		has = has || (b.row == r && r > 0);
	removeBpm_->setEnabled(has);
}

void
TempoPanel::refreshList()
{
	list_->clear();
	QVector<QPair<int, QString>> l;
	const auto& f = doc_->file();
	for (const auto& b : f.bpms)
		l.push_back({ b.row, Style::number(b.bpm, 3) + " BPM" });
	for (const auto& p : f.stops)
		l.push_back({ p.row, "stop " + Style::number(p.sec, 3) + " s" });
	for (const auto& p : f.delays)
		l.push_back({ p.row, "delay " + Style::number(p.sec, 3) + " s" });
	for (const auto& w : f.warps)
		l.push_back({ w.first, "warp " + Style::number(w.second / double(kRowsPerBeat), 3) });
	std::stable_sort(l.begin(), l.end(), [](const auto& a, const auto& b) {
		return a.first < b.first;
	});
	if (l.size() > 2000)
		l.resize(2000);
	for (const auto& [r, t] : l) {
		auto* i = new QListWidgetItem(Place(r).leftJustified(9) + "   " + t);
		i->setData(Qt::UserRole, r);
		list_->addItem(i);
	}
}

// --------------------------------------------------------------------- song

SongPanel::SongPanel(Document* doc, Canvas* canvas, QWidget* parent)
  : QWidget(parent)
  , doc_(doc)
  , canvas_(canvas)
{
	auto* v = Page(this);
	auto* f = new QFormLayout;
	f->setLabelAlignment(Qt::AlignLeft);
	f->setVerticalSpacing(7);
	auto text = [&](const char* tag, const QString& label, const QString& filter = {}) {
		auto* e = new QLineEdit;
		edits_.push_back({ tag, e });
		connect(e, &QLineEdit::editingFinished, this, [this, tag, e] {
			commitTag(tag, e->text());
		});
		if (filter.isEmpty()) {
			f->addRow(label, e);
			return;
		}
		auto* b = Button("…", T("Wybierz plik", "Pick a file"));
		b->setFixedWidth(34);
		pickers_.push_back(b);
		connect(b, &QPushButton::clicked, this, [this, tag, label, filter] {
			const QString name = pickFile(label, filter);
			if (!name.isEmpty())
				commitTag(tag, name);
		});
		f->addRow(label, Row({ e, b }));
	};
	const QString pics = T("Obrazy", "Pictures") + " (*.png *.jpg *.jpeg *.bmp *.gif)";
	text("TITLE", T("Tytuł", "Title"));
	text("SUBTITLE", T("Podtytuł", "Subtitle"));
	text("ARTIST", T("Artysta", "Artist"));
	text("GENRE", T("Gatunek", "Genre"));
	text("CREDIT", T("Autor chartu", "Charter"));
	text("BANNER", T("Baner", "Banner"), pics);
	text("BACKGROUND", T("Tło", "Background"), pics);
	v->addLayout(f);

	v->addWidget(Head(T("Podgląd w grze", "Preview in the game")));
	auto spin = [&] {
		auto* s = new QDoubleSpinBox;
		s->setRange(0., 7200.);
		s->setDecimals(2);
		s->setKeyboardTracking(false);
		return s;
	};
	sampleStart_ = spin();
	sampleLen_ = spin();
	auto* here = Button(T("Od playheada", "From playhead"));
	pickers_.push_back(here);
	auto* g = new QFormLayout;
	g->setVerticalSpacing(7);
	g->addRow(T("Początek (s)", "Start (s)"), Row({ sampleStart_, here }));
	g->addRow(T("Długość (s)", "Length (s)"), sampleLen_);
	v->addLayout(g);

	v->addWidget(Head("Res Extensa"));
	total_ = new QLineEdit;
	total_->setPlaceholderText(T("bez wartości", "not set"));
	total_->setToolTip(T("Ile paska życia da się odzyskać w całym charcie (#TOTAL z BMS)",
						 "How much gauge the whole chart can give back (#TOTAL from BMS)"));
	rank_ = new QComboBox;
	rank_->addItem(T("wybór gracza", "player's choice"), "");
	rank_->addItem("VERY HARD (0)", "0");
	rank_->addItem("HARD (1)", "1");
	rank_->addItem("NORMAL (2)", "2");
	rank_->addItem("EASY (3)", "3");
	rank_->setToolTip(T("Okna trafień, które gra wymusi (#JUDGERANK)",
						"Timing windows the game will force (#JUDGERANK)"));
	auto* h = new QFormLayout;
	h->setVerticalSpacing(7);
	h->addRow("TOTAL", total_);
	h->addRow("Judge rank", rank_);
	v->addLayout(h);
	v->addStretch();

	connect(total_, &QLineEdit::editingFinished, this, [this] {
		commitTag("TOTAL", total_->text().trimmed().replace(',', '.'));
	});
	connect(rank_, &QComboBox::activated, this, [this] {
		commitTag("JUDGERANK", rank_->currentData().toString());
	});
	connect(sampleStart_, &QDoubleSpinBox::valueChanged, this, [this](double x) {
		commitTag("SAMPLESTART", QString::number(x, 'f', 3));
	});
	connect(sampleLen_, &QDoubleSpinBox::valueChanged, this, [this](double x) {
		commitTag("SAMPLELENGTH", QString::number(x, 'f', 3));
	});
	connect(here, &QPushButton::clicked, this, [this] {
		sampleStart_->setValue(std::max(0., canvas_->targetTime()));
	});
	connect(doc_, &Document::changed, this, [this](int what) {
		if (what & (Document::InfoChanged | Document::FileChanged))
			refresh();
	});
	refresh();
}

void
SongPanel::commitTag(const char* tag, const QString& value)
{
	const QString name = QLatin1String(tag);
	if (filling_ || !doc_->isOpen() || doc_->file().tag(name) == value)
		return;
	doc_->begin(T("Dane utworu", "Song details"));
	auto& f = doc_->edit(Document::InfoChanged);
	if (value.isEmpty() && (name == "TOTAL" || name == "JUDGERANK"))
		f.removeTag(name);
	else
		f.setTag(name, value);
	doc_->commit();
}

QString
SongPanel::pickFile(const QString& title, const QString& filter)
{
	const QString dir = QFileInfo(doc_->path()).absolutePath();
	const QString p = QFileDialog::getOpenFileName(this, title, dir, filter);
	if (p.isEmpty())
		return {};
	const QFileInfo info(p);
	if (info.absolutePath() == dir)
		return info.fileName();
	// the game looks in the song's folder, so the picture goes there
	const QString dest = dir + '/' + info.fileName();
	if (!QFile::exists(dest) && !QFile::copy(p, dest)) {
		QMessageBox::warning(this,
							 title,
							 T("Nie udało się skopiować pliku do folderu utworu.",
							   "The file could not be copied to the song's folder."));
		return {};
	}
	return info.fileName();
}

void
SongPanel::refresh()
{
	filling_ = true;
	const auto& f = doc_->file();
	for (const auto& [tag, e] : edits_) {
		const QString t = f.tag(QLatin1String(tag));
		if (e->text() != t && !Typing(doc_, e))
			e->setText(t);
	}
	if (!Typing(doc_, total_))
		total_->setText(f.tag("TOTAL"));
	const int i = rank_->findData(f.tag("JUDGERANK").trimmed());
	rank_->setCurrentIndex(std::max(0, i));
	if (!Typing(doc_, sampleStart_))
		sampleStart_->setValue(f.tag("SAMPLESTART").toDouble());
	if (!Typing(doc_, sampleLen_))
		sampleLen_->setValue(f.tag("SAMPLELENGTH").toDouble());
	setEnabled(doc_->isOpen());
	// an .ojn has no place for these
	const bool all = !f.o2;
	const QString why = all ? QString() : T("nie ma w .ojn", "not in an .ojn");
	const QString pic = all ? QString() : T("obraz z .ojn zostaje", "the .ojn's picture stays");
	for (const auto& [tag, e] : edits_)
		if (QLatin1String(tag) == "SUBTITLE" || QLatin1String(tag) == "BANNER" || QLatin1String(tag) == "BACKGROUND") {
			e->setEnabled(all);
			e->setPlaceholderText(QLatin1String(tag) == "SUBTITLE" ? why : pic);
		}
	for (auto* b : pickers_)
		b->setEnabled(all);
	for (QWidget* w : { static_cast<QWidget*>(total_), static_cast<QWidget*>(rank_),
						static_cast<QWidget*>(sampleStart_), static_cast<QWidget*>(sampleLen_) })
		w->setEnabled(all);
	filling_ = false;
}

// ------------------------------------------------------------------- charts

QString
ChartTitle(const Chart& c)
{
	const auto* s = FindStyle(c.stepsType);
	QString t = s ? QString::fromLatin1(s->name) : c.stepsType;
	t += "  ·  " + c.difficulty + " " + QString::number(c.meter);
	if (!c.description.isEmpty())
		t += "  ·  " + c.description;
	return t;
}

ChartStats
StatsOf(const Chart& c, const Timing& t)
{
	ChartStats s;
	std::vector<double> times;
	double last = 0.;
	for (const auto& n : c.notes) {
		if (n.type == NoteType::Mine || n.type == NoteType::Fake ||
			n.type == NoteType::Keysound)
			continue;
		s.notes++;
		if (n.isLong())
			s.holds++;
		times.push_back(t.timeAt(n.row));
		last = std::max(last, t.timeAt(n.end));
	}
	if (times.empty())
		return s;
	std::sort(times.begin(), times.end());
	s.seconds = std::max(0., last - times.front());
	s.avg = s.seconds > 0.5 ? s.notes / s.seconds : 0.;
	size_t j = 0;
	for (size_t i = 0; i < times.size(); i++) {
		while (times[i] - times[j] >= 1.)
			j++;
		s.peak = std::max(s.peak, double(i - j + 1));
	}
	return s;
}

ChartPanel::ChartPanel(Document* doc, Canvas* canvas, QWidget* parent)
  : QWidget(parent)
  , doc_(doc)
  , canvas_(canvas)
{
	auto* v = Page(this);
	v->addWidget(Head(T("Charty w tym utworze", "Charts of this song")));
	list_ = new QListWidget;
	list_->setFocusPolicy(Qt::ClickFocus);
	list_->setMinimumHeight(140);
	v->addWidget(list_, 1);
	auto* add = Button(T("Nowy", "New"));
	auto* dup = Button(T("Duplikuj", "Duplicate"));
	auto* del = Button(T("Usuń", "Delete"));
	v->addLayout(Row({ add, dup, del }));
	v->addWidget(Head(T("Wybrany chart", "Selected chart")));
	auto* f = new QFormLayout;
	f->setVerticalSpacing(7);
	diff_ = new QComboBox;
	diff_->addItems(Difficulties());
	meter_ = new QSpinBox;
	meter_->setRange(0, 999);
	meter_->setKeyboardTracking(false);
	name_ = new QLineEdit;
	f->addRow(T("Trudność", "Difficulty"), diff_);
	f->addRow(T("Poziom", "Level"), meter_);
	f->addRow(T("Nazwa", "Name"), name_);
	v->addLayout(f);
	stats_ = new QLabel;
	stats_->setWordWrap(true);
	v->addWidget(stats_);

	statsTimer_ = new QTimer(this);
	statsTimer_->setSingleShot(true);
	statsTimer_->setInterval(120);
	connect(statsTimer_, &QTimer::timeout, this, &ChartPanel::refreshStats);
	connect(add, &QPushButton::clicked, this, &ChartPanel::newChart);
	connect(dup, &QPushButton::clicked, this, &ChartPanel::duplicateChart);
	connect(del, &QPushButton::clicked, this, &ChartPanel::deleteChart);
	connect(list_, &QListWidget::currentRowChanged, this, [this](int i) {
		if (!filling_)
			doc_->setChartIndex(i);
	});
	auto edit = [this](auto change) {
		if (filling_ || !doc_->hasChart())
			return;
		doc_->begin(T("Dane chartu", "Chart details"));
		change(doc_->edit(Document::InfoChanged).charts[doc_->chartIndex()]);
		doc_->commit();
	};
	connect(diff_, &QComboBox::activated, this, [this, edit] {
		edit([&](Chart& c) { c.difficulty = diff_->currentText(); });
	});
	connect(meter_, &QSpinBox::valueChanged, this, [edit](int x) {
		edit([&](Chart& c) { c.meter = x; });
	});
	connect(name_, &QLineEdit::editingFinished, this, [this, edit] {
		if (doc_->hasChart() && doc_->chart().description != name_->text())
			edit([&](Chart& c) { c.description = name_->text(); });
	});
	connect(doc_, &Document::changed, this, [this](int what) {
		if (what & (Document::InfoChanged | Document::ChartsChanged | Document::FileChanged))
			refresh();
		if (what & (Document::NotesChanged | Document::TimingChanged | Document::ChartsChanged |
					Document::FileChanged | Document::SelectionChanged))
			statsTimer_->start();
	});
	refresh();
	refreshStats();
}

void
ChartPanel::refresh()
{
	filling_ = true;
	list_->clear();
	for (const auto& c : doc_->file().charts)
		list_->addItem(ChartTitle(c));
	list_->setCurrentRow(doc_->hasChart() ? doc_->chartIndex() : -1);
	const auto& c = doc_->chart();
	diff_->setCurrentText(c.difficulty);
	if (!Typing(doc_, meter_))
		meter_->setValue(c.meter);
	if (name_->text() != c.description && !Typing(doc_, name_))
		name_->setText(c.description);
	for (QWidget* w : { static_cast<QWidget*>(diff_), static_cast<QWidget*>(meter_), static_cast<QWidget*>(name_) })
		w->setEnabled(doc_->isOpen() && doc_->hasChart());
	filling_ = false;
}

void
ChartPanel::refreshStats()
{
	if (!doc_->isOpen() || !doc_->hasChart()) {
		stats_->clear();
		return;
	}
	const auto s = StatsOf(doc_->chart(), doc_->timing());
	QString t = T("%1 nut, w tym %2 LN\nŚrednio %3 nut/s, najgęściej %4 w sekundzie\nDługość %5:%6",
				  "%1 notes, %2 of them LN\n%3 notes/s on average, at most %4 in a second\nLength %5:%6")
				  .arg(s.notes)
				  .arg(s.holds)
				  .arg(s.avg, 0, 'f', 1)
				  .arg(s.peak)
				  .arg(int(s.seconds) / 60)
				  .arg(int(s.seconds) % 60, 2, 10, QChar('0'));
	// the game turns the second chart of one difficulty into an Edit
	int same = 0;
	for (const auto& c : doc_->file().charts)
		if (c.stepsType == doc_->chart().stepsType &&
			c.difficulty == doc_->chart().difficulty && c.difficulty != "Edit")
			same++;
	if (same > 1)
		t += "\n\n" + T("Dwa charty mają tę samą trudność. Gra pokaże jeden z nich jako Edit.",
						"Two charts have the same difficulty. The game will show one as Edit.");
	if (doc_->file().o2) {
		QStringList in;
		for (int i = 0; i < kO2Slots; i++)
			if (doc_->chart().slotBits & 1 << i)
				in << O2SlotName(i);
		t += "\n\n" + T("W .ojn Easy to EX, Medium to NX, a Hard to HX.", "In an .ojn Easy is EX, Medium is NX and Hard is HX.");
		if (in.size() > 1)
			t += ' ' + T("Ten chart jest w pliku jako %1, zmiany trafią do wszystkich.",
						 "This chart is in the file as %1, changes go to all of them.")
						 .arg(in.join(", "));
	}
	stats_->setText(t);
}

void
ChartPanel::newChart()
{
	if (!doc_->isOpen())
		return;
	QDialog d(this);
	d.setWindowTitle(T("Nowy chart", "New chart"));
	auto* f = new QFormLayout(&d);
	auto* mode = new QComboBox;
	for (const auto& s : ChartStyles())
		mode->addItem(s.name, s.id);
	auto* diff = new QComboBox;
	diff->addItems(Difficulties());
	// the first difficulty that is still free
	diff->setCurrentText("Edit");
	for (const char* name : { "Challenge", "Hard", "Medium", "Easy", "Beginner" }) {
		bool used = false;
		for (const auto& c : doc_->file().charts)
			used = used || (c.stepsType == "kb7-single" && c.difficulty == QLatin1String(name));
		if (!used) {
			diff->setCurrentText(name);
			break;
		}
	}
	auto* meter = new QSpinBox;
	meter->setRange(0, 999);
	meter->setValue(1);
	f->addRow(T("Tryb", "Mode"), mode);
	f->addRow(T("Trudność", "Difficulty"), diff);
	f->addRow(T("Poziom", "Level"), meter);
	auto* b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	f->addRow(b);
	connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
	connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	if (d.exec() != QDialog::Accepted)
		return;
	Chart c;
	c.stepsType = mode->currentData().toString();
	c.cols = FindStyle(c.stepsType)->cols;
	c.difficulty = diff->currentText();
	c.meter = meter->value();
	doc_->addChart(c);
}

void
ChartPanel::duplicateChart()
{
	if (!doc_->hasChart())
		return;
	Chart c = doc_->chart();
	c.difficulty = "Edit";
	c.slotBits = 0;
	doc_->addChart(c);
}

void
ChartPanel::deleteChart()
{
	if (doc_->hasChart())
		doc_->removeChart(doc_->chartIndex());
}
