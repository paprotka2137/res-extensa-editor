#include "mainwindow.h"
#include "i18n.h"
#include "newsong.h"
#include "o2dialog.h"
#include "o2jam.h"
#include "style.h"
#include "together.h"

#include <QAbstractButton>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QMimeData>
#include <QProgressBar>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabBar>
#include <QThread>
#include <QToolButton>
#include <QUrl>
#include <cmath>
#include <functional>

namespace {
const char* const kAppName = "Res Extensa Editor";
const char* const kStripKeys[Canvas::kStrips] = { "view/sideWave", "view/sideSpectrum" };
const std::vector<double> kRates{ 0.25, 0.4, 0.5, 0.6, 0.7, 0.75, 0.8, 0.9,
								  1.,	1.1, 1.2, 1.25, 1.5, 2. };

QToolButton*
BarButton(const char* icon, const QString& tip, bool check)
{
	auto* b = new QToolButton;
	b->setIcon(Style::icon(icon));
	b->setIconSize(QSize(20, 20));
	b->setToolTip(tip);
	b->setCheckable(check);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

bool
IsChart(const QString& p)
{
	const auto e = QFileInfo(p).suffix().toLower();
	return e == "sm" || e == "ssc" || e == "ojn";
}

bool
IsAudio(const QString& p)
{
	static const QStringList l{ "mp3", "ogg", "wav", "flac", "m4a", "opus", "aac", "wma" };
	return l.contains(QFileInfo(p).suffix().toLower());
}
} // namespace

MainWindow::MainWindow()
{
	setAcceptDrops(true);
	setMinimumSize(900, 560);
	canvas_ = new Canvas(&doc_, &player_, this);
	auto* mid = new QWidget;
	auto* h = new QHBoxLayout(mid);
	h->setContentsMargins(0, 0, 0, 0);
	h->setSpacing(0);
	h->addWidget(canvas_, 1);
	side_ = buildSide();
	h->addWidget(side_);
	auto* all = new QWidget;
	auto* v = new QVBoxLayout(all);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(0);
	v->addWidget(buildBar());
	progress_ = new QProgressBar;
	progress_->setRange(0, 100);
	progress_->setTextVisible(false);
	progress_->setFixedHeight(3);
	progress_->hide();
	v->addWidget(progress_);
	v->addWidget(mid, 1);
	auto* st = new QWidget;
	st->setObjectName("status");
	auto* sh = new QHBoxLayout(st);
	sh->setContentsMargins(14, 5, 14, 5);
	place_ = new QLabel;
	place_->setMinimumWidth(330);
	message_ = new QLabel;
	info_ = new QLabel;
	info_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	sh->addWidget(place_);
	sh->addWidget(message_, 1);
	sh->addWidget(info_);
	v->addWidget(st);
	setCentralWidget(all);
	buildMenus();

	messageTimer_.setSingleShot(true);
	connect(&messageTimer_, &QTimer::timeout, message_, &QLabel::clear);
	autosaveTimer_.setInterval(20000);
	connect(&autosaveTimer_, &QTimer::timeout, this, &MainWindow::autosave);
	autosaveTimer_.start();

	connect(&doc_, &Document::changed, this, [this](int what) {
		if (what & ~(Document::SelectionChanged | Document::RegionChanged))
			autosavePending_ = true;
		refreshTitle();
		refreshActions();
		refreshStatus();
	});
	connect(canvas_, &Canvas::moved, this, &MainWindow::refreshStatus);
	connect(canvas_, &Canvas::playChanged, this, [this] {
		play_->setIcon(Style::icon(canvas_->isPlaying() ? "pause" : "play"));
	});
	connect(canvas_, &Canvas::snapChanged, this, [this] {
		const int i = snap_->findData(canvas_->snap());
		if (i >= 0)
			snap_->setCurrentIndex(i);
		else
			snap_->setEditText("1/" + QString::number(canvas_->snap()));
	});
	connect(canvas_, &Canvas::toolChanged, this, [this] {
		refreshTool();
		type_->setCurrentIndex(type_->findData(int(canvas_->noteType())));
	});
	connect(canvas_, &Canvas::tempoEditRequested, this, [this](int row) {
		showPage(1);
		tempo_->editAt(row);
	});
	connect(sync_, &SyncPanel::message, this, &MainWindow::say);

	connect(together_, &TogetherPanel::message, this, &MainWindow::say);
	connect(together_, &TogetherPanel::createAsked, this, &MainWindow::createRoom);
	connect(together_, &TogetherPanel::joinAsked, this, &MainWindow::joinRoom);
	connect(room_, &Room::said, this, &MainWindow::say);
	connect(room_, &Room::failed, this, [this](const QString& why) {
		say(why);
		QMessageBox::warning(this, kAppName, why);
	});
	connect(room_, &Room::songArrived, this, &MainWindow::songArrived);
	connect(room_, &Room::musicProgress, together_, &TogetherPanel::setMusicPart);
	connect(room_, &Room::musicArrived, this, &MainWindow::openArrived);
	connect(room_, &Room::changed, this, &MainWindow::showPlace);
	connect(canvas_, &Canvas::pointed, this, &MainWindow::showPlace);
	connect(canvas_, &Canvas::moved, this, &MainWindow::showPlace);
	connect(canvas_, &Canvas::playChanged, this, &MainWindow::showPlace);
	connect(&doc_, &Document::changed, this, [this](int what) {
		if (what & (Document::ChartsChanged | Document::FileChanged))
			showPlace();
	});

	QSettings s;
	Canvas::View view;
	view.downscroll = s.value("view/downscroll", true).toBool();
	view.timeBased = s.value("view/timeBased", true).toBool();
	view.waveform = s.value("view/waveform", true).toBool();
	view.spectrogram = s.value("view/spectrogram", false).toBool();
	view.colorByRhythm = s.value("view/rhythm", false).toBool();
	view.minimap = s.value("view/minimap", true).toBool();
	view.laneWidth = s.value("view/laneWidth", 54).toInt();
	for (int i = 0; i < Canvas::kStrips; i++) {
		auto& strip = view.strips[i];
		const QString key = kStripKeys[i];
		strip.on = s.value(key, strip.on).toBool();
		strip.left = s.value(key + "Left", strip.left).toBool();
		strip.gap = s.value(key + "Gap", strip.gap).toInt();
		strip.width = s.value(key + "Width", strip.width).toInt();
	}
	view.inner = std::clamp(s.value("view/innerStrip", view.inner).toInt(), 0, Canvas::kStrips - 1);
	canvas_->setView(view);
	canvas_->setZoom(s.value("view/zoom", 520.).toDouble());
	canvas_->setSnap(s.value("snap", 16).toInt());
	volume_->setValue(s.value("volume", 60).toInt());
	tickVolume_->setValue(s.value("tickVolume", 70).toInt());
	{
		WaveStyle w;
		auto pick = [&s](QComboBox* c, const char* key, int def) {
			c->setCurrentIndex(std::max(0, c->findData(s.value(key, def).toInt())));
			return c->currentData().toInt();
		};
		w.shape = WaveStyle::Shape(pick(waveShape_, "wave/shape", int(w.shape)));
		w.rows = pick(waveRows_, "wave/rows", w.rows);
		w.fill = pick(waveFill_, "wave/fill", w.fill);
		canvas_->setWaveStyle(w);
	}
	noteTick_->setChecked(s.value("noteTick", true).toBool());
	beatTick_->setChecked(s.value("beatTick", false).toBool());
	player_.setExtraLatency(s.value("latencyMs", 0.).toDouble() / 1000.);
	downscroll_->setChecked(view.downscroll);
	timeBased_->setChecked(view.timeBased);
	waveform_->setChecked(view.waveform);
	spectrogram_->setChecked(view.spectrogram);
	for (int i = 0; i < Canvas::kStrips; i++)
		strips_[i]->setChecked(view.strips[i].on);
	rhythm_->setChecked(view.colorByRhythm);
	minimap_->setChecked(view.minimap);
	applyVolumes();
	resize(s.value("size", QSize(1360, 880)).toSize());
	if (s.value("maximized", false).toBool())
		setWindowState(windowState() | Qt::WindowMaximized);
	refreshTitle();
	refreshActions();
	refreshStatus();
	refreshRecent();
	qApp->installEventFilter(this);
	canvas_->setFocus();
}

MainWindow::~MainWindow()
{
	qApp->removeEventFilter(this);
	if (cancel_)
		*cancel_ = true;
	for (auto* t : loaders_) {
		t->wait();
		delete t;
	}
}

// -------------------------------------------------------------------- build

QWidget*
MainWindow::buildSide()
{
	auto* w = new QWidget;
	w->setObjectName("side");
	w->setFixedWidth(330);
	auto* v = new QVBoxLayout(w);
	v->setContentsMargins(1, 0, 0, 0);
	v->setSpacing(0);
	tabs_ = new QTabBar;
	tabs_->setFocusPolicy(Qt::NoFocus);
	tabs_->setDrawBase(false);
	tabs_->setExpanding(true);
	tabs_->addTab("BPM");
	tabs_->addTab("Tempo");
	tabs_->addTab(T("Utwór", "Song"));
	tabs_->addTab(T("Charty", "Charts"));
	tabs_->addTab(T("Razem", "Together"));
	v->addWidget(tabs_);
	pages_ = new QStackedWidget;
	sync_ = new SyncPanel(&doc_, canvas_);
	tempo_ = new TempoPanel(&doc_, canvas_);
	song_ = new SongPanel(&doc_, canvas_);
	charts_ = new ChartPanel(&doc_, canvas_);
	room_ = new Room(&doc_, this);
	canvas_->setRoom(room_);
	together_ = new TogetherPanel(&doc_, canvas_, room_);
	for (QWidget* p : { static_cast<QWidget*>(sync_), static_cast<QWidget*>(tempo_),
						static_cast<QWidget*>(song_), static_cast<QWidget*>(charts_),
						static_cast<QWidget*>(together_) }) {
		auto* a = new QScrollArea;
		a->setWidgetResizable(true);
		a->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		a->setFocusPolicy(Qt::NoFocus);
		a->setWidget(p);
		pages_->addWidget(a);
	}
	v->addWidget(pages_, 1);
	connect(tabs_, &QTabBar::currentChanged, pages_, &QStackedWidget::setCurrentIndex);
	return w;
}

QWidget*
MainWindow::buildBar()
{
	auto* w = new QWidget;
	w->setObjectName("bar");
	w->setMinimumWidth(900); // narrower than all of it, see fitBar()
	bar_ = w;
	auto* h = new QHBoxLayout(w);
	h->setContentsMargins(12, 7, 12, 7);
	h->setSpacing(5);
	const struct
	{
		const char* icon;
		QString tip;
	} tools[6] = {
		{ "pen",
		  T("Ołówek (Q): klik stawia nutę, przeciągnięcie robi LN, nutę można złapać i przesunąć",
			"Pen (Q): click puts a note, dragging makes an LN, notes can be grabbed and moved") },
		{ "brush",
		  T("Pędzel (W): przeciągnij, żeby stawiać nuty na każdej linii siatki",
			"Brush (W): drag to put a note on every grid line") },
		{ "wave",
		  T("Fala z LN (A): przeciągnij w górę, żeby narysować fale; klik to jedna fala",
			"LN wave (A): drag along the lanes to draw waves; a click is one wave") },
		{ "select", T("Zaznaczanie (E)", "Select (E)") },
		{ "eraser",
		  T("Gumka (R). Prawy przycisk myszy zmazuje w każdym narzędziu",
			"Eraser (R). The right mouse button erases with every tool") },
		{ "tempo",
		  T("Siatka (S): przeciągnij linię beatu, żeby dopasować offset; prawym tempo",
			"Grid (S): drag a beat line to set the offset; right button: the tempo") },
	};
	auto* group = new QButtonGroup(this);
	group->setExclusive(true);
	for (int i = 0; i < 6; i++) {
		auto* b = BarButton(tools[i].icon, tools[i].tip, true);
		toolButtons_[i] = b;
		group->addButton(b, i);
		h->addWidget(b);
	}
	toolButtons_[0]->setChecked(true);
	connect(group, &QButtonGroup::idClicked, this, [this](int i) {
		canvas_->setTool(Canvas::Tool(i));
	});
	type_ = new QComboBox;
	type_->setFocusPolicy(Qt::NoFocus);
	type_->setToolTip(T("Rodzaj stawianych nut", "Kind of notes to put down"));
	type_->addItem(T("Nuta / LN", "Note / LN"), int(NoteType::Tap));
	type_->addItem("Roll", int(NoteType::Roll));
	type_->addItem(T("Mina", "Mine"), int(NoteType::Mine));
	type_->addItem("Lift", int(NoteType::Lift));
	type_->addItem("Fake", int(NoteType::Fake));
	connect(type_, &QComboBox::activated, this, [this] {
		canvas_->setNoteType(NoteType(type_->currentData().toInt()));
	});
	h->addSpacing(8);
	h->addWidget(type_);
	// instead of the kind of notes while the wave tool is on
	auto option = [&](const QString& tip) {
		auto* c = new QComboBox;
		c->setFocusPolicy(Qt::NoFocus);
		c->setToolTip(tip);
		c->hide();
		connect(c, &QComboBox::activated, this, [this] {
			WaveStyle w;
			w.shape = WaveStyle::Shape(waveShape_->currentData().toInt());
			w.rows = waveRows_->currentData().toInt();
			w.fill = waveFill_->currentData().toInt();
			canvas_->setWaveStyle(w);
			QSettings s;
			s.setValue("wave/shape", int(w.shape));
			s.setValue("wave/rows", w.rows);
			s.setValue("wave/fill", w.fill);
			refreshTool();
		});
		h->addWidget(c);
		return c;
	};
	waveShape_ = option(T("Kształt fali", "Shape of the wave"));
	waveShape_->addItem(T("( ) na zmianę", "( ) in turn"), int(WaveStyle::Alternate));
	waveShape_->addItem(T("( ( w jedną stronę", "( ( one side"), int(WaveStyle::OneSide));
	waveShape_->addItem(T("S wąż", "S snake"), int(WaveStyle::Snake));
	waveShape_->addItem(T("/ pojedyncza", "/ single"), int(WaveStyle::Sweep));
	waveRows_ = option(T("Długość jednej fali. W Fire Storm to pół taktu",
						 "Length of one wave. Half a measure in Fire Storm"));
	waveRows_->addItem("1 beat", kRowsPerBeat);
	waveRows_->addItem(T("1/2 taktu", "1/2 measure"), kRowsPerMeasure / 2);
	waveRows_->addItem(T("1 takt", "1 measure"), kRowsPerMeasure);
	waveRows_->addItem(T("2 takty", "2 measures"), kRowsPerMeasure * 2);
	waveRows_->addItem(T("ile przeciągnę", "as I drag"), 0);
	waveFill_ = option(T("Grubość fali. Zwykła jest taka jak w Fire Storm",
						 "Thickness. Normal is the one of Fire Storm"));
	waveFill_->addItem(T("cienka", "thin"), 0);
	waveFill_->addItem(T("zwykła", "normal"), 1);
	waveFill_->addItem(T("gruba", "thick"), 2);
	waveFill_->addItem(T("pełna", "full"), 3);
	h->addSpacing(14);
	auto* snapLabel = new QLabel("Snap");
	h->addWidget(snapLabel);
	barLabels_ << snapLabel;
	snap_ = new QComboBox;
	snap_->setEditable(true);
	snap_->setInsertPolicy(QComboBox::NoInsert);
	snap_->setFixedWidth(84);
	snap_->setToolTip(T("Siatka, ← i → albo Shift + kółko. Można wpisać własną, np. 20",
						"Grid, ← and → or Shift + wheel. Type your own, e.g. 20"));
	for (const int q : { 4, 8, 12, 16, 24, 32, 48, 64, 96, 192 })
		snap_->addItem("1/" + QString::number(q), q);
	snap_->setCurrentIndex(3);
	connect(snap_, &QComboBox::activated, this, [this](int i) {
		canvas_->setSnap(snap_->itemData(i).toInt());
		canvas_->setFocus();
	});
	connect(snap_->lineEdit(), &QLineEdit::returnPressed, this, [this] {
		const int q = snap_->currentText().section('/', -1).trimmed().toInt();
		if (q > 0)
			canvas_->setSnap(q);
		canvas_->setFocus();
	});
	h->addWidget(snap_);
	h->addStretch(1);

	play_ = BarButton("play", T("Odtwórz / pauza (spacja)", "Play / pause (space)"), false);
	connect(play_, &QToolButton::clicked, canvas_, &Canvas::togglePlay);
	h->addWidget(play_);
	rate_ = new QComboBox;
	rate_->setFocusPolicy(Qt::NoFocus);
	rate_->setToolTip(T("Prędkość muzyki (Shift + ← →)", "Music speed (Shift + ← →)"));
	for (const double r : kRates)
		rate_->addItem(Style::number(r, 2) + "x", r);
	rate_->setCurrentIndex(rate_->findData(1.));
	connect(rate_, &QComboBox::activated, this, [this] {
		setRate(rate_->currentData().toDouble());
	});
	h->addWidget(rate_);
	loop_ = BarButton("loop",
					  T("Zapętl zaznaczony fragment (L)", "Loop the marked part (L)"),
					  true);
	connect(loop_, &QToolButton::toggled, this, [this](bool on) {
		auto v = canvas_->view();
		v.loop = on;
		canvas_->setView(v);
	});
	h->addWidget(loop_);
	h->addStretch(1);

	spectrumButton_ = BarButton("spectrum",
								T("Pokaż / schowaj spektrogram obok torów (Shift + F7)", "Show / hide the spectrogram beside the lanes (Shift + F7)"),
								true);
	h->addWidget(spectrumButton_);
	noteTick_ = BarButton("note", T("Tik na nutach (F4)", "Tick on notes (F4)"), true);
	beatTick_ = BarButton("beat", T("Tik na beatach (F3)", "Tick on beats (F3)"), true);
	connect(noteTick_, &QToolButton::toggled, this, [this](bool on) { player_.setNoteTick(on); });
	connect(beatTick_, &QToolButton::toggled, this, [this](bool on) { player_.setBeatTick(on); });
	h->addWidget(noteTick_);
	h->addWidget(beatTick_);
	auto slider = [&](const QString& label, const QString& tip) {
		h->addSpacing(8);
		auto* l = new QLabel(label);
		h->addWidget(l);
		barLabels_ << l;
		auto* s = new QSlider(Qt::Horizontal);
		s->setRange(0, 100);
		s->setFixedWidth(82);
		s->setFocusPolicy(Qt::NoFocus);
		s->setToolTip(tip);
		connect(s, &QSlider::valueChanged, this, &MainWindow::applyVolumes);
		h->addWidget(s);
		return s;
	};
	volume_ = slider(T("Muzyka", "Music"), T("Głośność muzyki (Shift + ↑ ↓)", "Music volume (Shift + ↑ ↓)"));
	tickVolume_ = slider(T("Tiki", "Ticks"), T("Głośność tików", "Tick volume"));
	return w;
}

void
MainWindow::buildMenus()
{
	auto add = [this](QMenu* m, const QString& text, const QKeySequence& key, auto fn) {
		auto* a = m->addAction(text);
		if (!key.isEmpty())
			a->setShortcut(key);
		connect(a, &QAction::triggered, this, fn);
		return a;
	};
	auto* file = menuBar()->addMenu(T("&Plik", "&File"));
	add(file, T("Nowy chart…", "New chart…"), QKeySequence::New, [this] { newFromAudio({}); });
	add(file, T("Otwórz…", "Open…"), QKeySequence::Open, [this] {
		const QString start = !doc_.path().isEmpty() ? QFileInfo(doc_.path()).absolutePath()
													 : QSettings().value("lastDir", FindSongsDir()).toString();
		const QString p = QFileDialog::getOpenFileName(
		  this,
		  T("Otwórz chart albo utwór", "Open a chart or a song"),
		  start,
		  T("Charty i muzyka", "Charts and music") +
			" (*.sm *.ssc *.ojn *.OJN *.mp3 *.ogg *.wav *.flac *.m4a *.opus);;" + T("Wszystko", "Everything") + " (*)");
		if (!p.isEmpty())
			openPath(p);
	});
	recent_ = file->addMenu(T("Ostatnie", "Recent"));
	file->addSeparator();
	needFile_ << add(file, T("Zapisz", "Save"), QKeySequence::Save, [this] { save(); });
	needFile_ << add(file, T("Zapisz jako…", "Save as…"), QKeySequence("Ctrl+Shift+S"), [this] { saveAs(); });
	needFile_ << add(file, T("Eksportuj do O2Jam (.ojn)…", "Export to O2Jam (.ojn)…"), QKeySequence("Ctrl+E"), [this] { exportOjn(); });
	needFile_ << add(file, T("Pokaż folder utworu", "Show the song's folder"), {}, [this] {
		QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(doc_.path()).absolutePath()));
	});
	file->addSeparator();
	add(file, T("Folder Songs gry…", "The game's Songs folder…"), {}, [this] {
		const QString d = QFileDialog::getExistingDirectory(
		  this, T("Folder Songs gry Res Extensa", "Songs folder of Res Extensa"), FindSongsDir());
		if (!d.isEmpty()) {
			SaveSongsDir(d);
			say(T("Nowe charty trafią do %1", "New charts will go to %1").arg(d));
		}
	});
	add(file, T("Zakończ", "Quit"), QKeySequence::Quit, [this] { close(); });

	auto* edit = menuBar()->addMenu(T("&Edycja", "&Edit"));
	undo_ = add(edit, T("Cofnij", "Undo"), QKeySequence("Ctrl+Z"), [this] { doc_.undo(); });
	redo_ = add(edit, T("Ponów", "Redo"), QKeySequence("Ctrl+Y"), [this] { doc_.redo(); });
	redo_->setShortcuts({ QKeySequence("Ctrl+Y"), QKeySequence("Ctrl+Shift+Z") });
	edit->addSeparator();
	auto copy = [this] {
		const QString t = doc_.copySelection();
		if (!t.isEmpty())
			QApplication::clipboard()->setText(t);
	};
	needSelection_ << add(edit, T("Wytnij", "Cut"), QKeySequence("Ctrl+X"), [this, copy] {
		copy();
		doc_.deleteSelection();
	});
	needSelection_ << add(edit, T("Kopiuj", "Copy"), QKeySequence("Ctrl+C"), copy);
	needFile_ << add(edit, T("Wklej na playheadzie", "Paste at the playhead"), QKeySequence("Ctrl+V"), [this] {
		const int n = doc_.paste(QApplication::clipboard()->text(), canvas_->cursorRow());
		say(n ? T("Wklejono nut: %1", "Notes pasted: %1").arg(n)
			  : T("W schowku nie ma nut", "There are no notes in the clipboard"));
	});
	needSelection_ << add(edit, T("Usuń", "Delete"), {}, [this] { doc_.deleteSelection(); });
	edit->addSeparator();
	needFile_ << add(edit,
					 T("Zaznacz wszystko (albo fragment)", "Select everything (or the marked part)"),
					 QKeySequence("Ctrl+A"),
					 [this] { canvas_->selectRegionNotes(); });
	edit->addSeparator();
	needSelection_ << add(edit, T("Odbij w poziomie\tY", "Mirror left-right\tY"), {}, [this] {
		doc_.mirrorSelection(true, false);
	});
	needSelection_ << add(edit, T("Odbij w pionie\tT", "Mirror up-down\tT"), {}, [this] {
		doc_.mirrorSelection(false, true);
	});
	needSelection_ << add(edit, T("Odbij w obu\tG", "Mirror both\tG"), {}, [this] {
		doc_.mirrorSelection(true, true);
	});
	needSelection_ << add(edit, T("Zamień strony (DP)", "Swap sides (DP)"), {}, [this] { doc_.swapHalves(); });
	needSelection_ << add(edit, T("Wyrównaj do snapu", "Snap to the grid"), QKeySequence("Ctrl+G"), [this] {
		doc_.quantizeSelection(canvas_->snap());
	});
	needSelection_ << add(edit,
						  T("Full LN: trzymaj do następnej nuty w torze", "Full LN: hold until the next note in the lane"),
						  QKeySequence("Shift+H"),
						  [this] { fullLn(); });
	needFile_ << add(edit, T("Rysuj fale z LN\tA", "Draw LN waves\tA"), {}, [this] {
		canvas_->setTool(Canvas::Tool::Wave);
	});
	auto* conv = edit->addMenu(T("Zamień zaznaczone na", "Turn selected into"));
	const struct
	{
		QString name;
		NoteType t;
	} kinds[] = { { T("Zwykłe nuty", "Plain notes"), NoteType::Tap },
				  { "LN", NoteType::Hold },
				  { "Roll", NoteType::Roll },
				  { T("Miny", "Mines"), NoteType::Mine },
				  { "Lift", NoteType::Lift },
				  { "Fake", NoteType::Fake } };
	for (const auto& k : kinds)
		needSelection_ << add(conv, k.name, {}, [this, k] {
			doc_.convertSelection(k.t, kRowsPerMeasure / canvas_->snap());
		});

	auto* view = menuBar()->addMenu(T("&Widok", "&View"));
	// field: a member of the view, or a function that gives one of its parts
	auto toggle = [&](const QString& text, auto field, const char* key) {
		auto* a = view->addAction(text);
		a->setCheckable(true);
		connect(a, &QAction::toggled, this, [this, field, key](bool on) {
			auto v = canvas_->view();
			bool& now = std::invoke(field, v);
			if (now == on)
				return;
			now = on;
			canvas_->setView(v);
			QSettings().setValue(key, on);
		});
		return a;
	};
	downscroll_ = toggle(T("Nuty spadają w dół (downscroll)", "Notes fall down (downscroll)"),
						 &Canvas::View::downscroll, "view/downscroll");
	timeBased_ = toggle(T("Odległości według czasu (jak C-mod)", "Spacing by time (like C-mod)"),
						&Canvas::View::timeBased, "view/timeBased");
	waveform_ = toggle("Waveform", &Canvas::View::waveform, "view/waveform");
	spectrogram_ = toggle(T("Spektrogram (bas po lewej, góra pasma po prawej)", "Spectrogram (bass on the left, highs on the right)"),
						  &Canvas::View::spectrogram, "view/spectrogram");
	spectrogram_->setShortcut(QKeySequence("F7"));
	// one of them at a time; switching the spectrogram off brings the waveform back
	connect(spectrogram_, &QAction::toggled, this, [this](bool on) {
		waveform_->setChecked(!on);
		loadSpectrogram();
	});
	connect(waveform_, &QAction::toggled, this, [this](bool on) {
		if (on)
			spectrogram_->setChecked(false);
	});
	auto strip = [](int i) {
		return [i](Canvas::View& v) -> bool& { return v.strips[i].on; };
	};
	auto* wave = strips_[Canvas::WaveStrip] =
	  toggle(T("Drugi waveform obok torów (przesuwa się go myszką)", "Second waveform beside the lanes (drag it to move it)"),
			 strip(Canvas::WaveStrip), kStripKeys[Canvas::WaveStrip]);
	wave->setShortcut(QKeySequence("F8"));
	auto* spectrum = strips_[Canvas::SpectrumStrip] =
	  toggle(T("Spektrogram obok torów (przesuwa się go myszką)", "Spectrogram beside the lanes (drag it to move it)"),
			 strip(Canvas::SpectrumStrip), kStripKeys[Canvas::SpectrumStrip]);
	spectrum->setShortcut(QKeySequence("Shift+F7"));
	connect(spectrum, &QAction::toggled, this, [this](bool on) {
		spectrumButton_->setChecked(on);
		loadSpectrogram();
	});
	connect(spectrumButton_, &QToolButton::toggled, spectrum, &QAction::setChecked);
	rhythm_ = toggle(T("Kolory nut według rytmu", "Colour notes by rhythm"),
					 &Canvas::View::colorByRhythm, "view/rhythm");
	minimap_ = toggle(T("Podgląd całego chartu", "Overview of the whole chart"),
					  &Canvas::View::minimap, "view/minimap");
	view->addSeparator();
	add(view, T("Przybliż", "Zoom in"), QKeySequence("Ctrl++"), [this] { canvas_->setZoom(canvas_->zoom() * 1.2); });
	add(view, T("Oddal", "Zoom out"), QKeySequence("Ctrl+-"), [this] { canvas_->setZoom(canvas_->zoom() / 1.2); });
	auto width = [this](int d) {
		auto v = canvas_->view();
		v.laneWidth += d;
		canvas_->setView(v);
		QSettings().setValue("view/laneWidth", canvas_->view().laneWidth);
	};
	add(view, T("Szersze tory", "Wider lanes"), QKeySequence("Ctrl+]"), [width] { width(6); });
	add(view, T("Węższe tory", "Narrower lanes"), QKeySequence("Ctrl+["), [width] { width(-6); });
	view->addSeparator();
	add(view, T("Opóźnienie dźwięku…", "Sound delay…"), {}, [this] {
		QSettings s;
		bool ok = false;
		const double ms = QInputDialog::getDouble(
		  this,
		  T("Opóźnienie dźwięku", "Sound delay"),
		  T("Gdy nuty dojeżdżają do linii, zanim je słychać (np. słuchawki Bluetooth), wpisz o ile ms.",
			"If the notes reach the line before they are heard (Bluetooth headphones), enter by how many ms."),
		  s.value("latencyMs", 0.).toDouble(), -100., 500., 0, &ok);
		if (ok) {
			s.setValue("latencyMs", ms);
			player_.setExtraLatency(ms / 1000.);
		}
	});
	sideAction_ = add(view, T("Panel boczny", "Side panel"), QKeySequence("F9"), [this] {
		side_->setVisible(!side_->isVisible());
	});

	auto* chart = menuBar()->addMenu("&Chart");
	needFile_ << add(chart, T("Nowy chart w tym utworze…", "New chart for this song…"), QKeySequence("Shift+N"), [this] {
		charts_->newChart();
	});
	needFile_ << add(chart, T("Duplikuj chart", "Duplicate chart"), {}, [this] { charts_->duplicateChart(); });
	needFile_ << add(chart, T("Poprzedni chart", "Previous chart"), QKeySequence("F5"), [this] {
		doc_.setChartIndex(doc_.chartIndex() - 1);
	});
	needFile_ << add(chart, T("Następny chart", "Next chart"), QKeySequence("F6"), [this] {
		doc_.setChartIndex(doc_.chartIndex() + 1);
	});
	chart->addSeparator();
	needFile_ << add(chart, T("Znajdź BPM", "Find BPM"), QKeySequence("Ctrl+B"), [this] {
		showPage(0);
		sync_->findBpm();
	});
	// the same keys as in ArrowVortex
	add(chart, T("Panel BPM", "BPM panel"), QKeySequence("Shift+S"), [this] { showPage(0); });
	add(chart, T("Panel tempa", "Tempo panel"), QKeySequence("Shift+T"), [this] { showPage(1); });
	add(chart, T("Dane utworu", "Song details"), QKeySequence("Shift+P"), [this] { showPage(2); });
	add(chart, T("Dane chartów", "Chart details"), QKeySequence("Shift+C"), [this] { showPage(3); });
	chart->addSeparator();
	add(chart, T("Edytuj z innymi…", "Chart with others…"), QKeySequence("Shift+M"), [this] { showPage(4); });

	auto* help = menuBar()->addMenu(T("Pomo&c", "&Help"));
	add(help, T("Skróty i myszka", "Keys and mouse"), QKeySequence("F1"), [this] { showHelp(); });
	auto* lang = help->addAction(gPolish ? "English" : "Polski");
	connect(lang, &QAction::triggered, this, [this] {
		QSettings().setValue("language", gPolish ? "en" : "pl");
		QMessageBox::information(this,
								 kAppName,
								 T("Język zmieni się po ponownym uruchomieniu.",
								   "The language changes after a restart."));
	});
}

void
MainWindow::fullLn()
{
	const int n = doc_.fillSelection(kRowsPerMeasure / canvas_->snap());
	say(T("Full LN: %1 nut, przerwa 1/%2 przed następną (przerwę ustawia Snap)",
		  "Full LN: %1 notes, a gap of 1/%2 before the next one (Snap sets the gap)")
		  .arg(n)
		  .arg(canvas_->snap()));
}

void
MainWindow::refreshTool()
{
	toolButtons_[int(canvas_->tool())]->setChecked(true);
	const bool wave = canvas_->tool() == Canvas::Tool::Wave;
	type_->setVisible(!wave);
	// a single wave gets its length from the mouse
	const bool single = canvas_->waveStyle().shape == WaveStyle::Sweep;
	waveShape_->setVisible(wave);
	waveRows_->setVisible(wave && !single);
	waveFill_->setVisible(wave);
	fitBar();
	if (wave && single)
		say(T("Przytrzymaj i ruszaj myszką: w górę fala jest dłuższa, w dół krótsza. Z Shift zmieniają się same LN.",
			  "Hold and move the mouse: up makes the wave longer, down shorter. With Shift only the LNs change."));
	else if (wave)
		say(T("Przeciągnij wzdłuż torów, żeby narysować fale. Ukosem przez kilka torów: tylko w nich.",
			  "Drag along the lanes to draw waves. Drag across some lanes to keep to those."));
}

// On small screens the names go first, the tooltips have them too
void
MainWindow::fitBar()
{
	for (int step = 0; step < 3; step++) {
		for (auto* l : barLabels_)
			l->setVisible(step < 1);
		for (auto* s : { volume_, tickVolume_ })
			s->setFixedWidth(step < 2 ? 82 : 48);
		if (bar_->layout()->minimumSize().width() <= bar_->width())
			break;
	}
}

void
MainWindow::showPage(int i)
{
	side_->show();
	tabs_->setCurrentIndex(i);
}

// ---------------------------------------------------------------- keyboard

bool
MainWindow::eventFilter(QObject* o, QEvent* e)
{
	if (o == bar_ && e->type() == QEvent::Resize)
		fitBar();
	if (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease ||
		e->type() == QEvent::ShortcutOverride) {
		auto* w = qobject_cast<QWidget*>(o);
		if (!w || w->window() != this || QApplication::activeModalWidget() ||
			QApplication::activePopupWidget() || w != QApplication::focusWidget())
			return QMainWindow::eventFilter(o, e);
		auto* k = static_cast<QKeyEvent*>(e);
		const bool typing = qobject_cast<QLineEdit*>(w) || qobject_cast<QAbstractSpinBox*>(w) ||
							(qobject_cast<QComboBox*>(w) && static_cast<QComboBox*>(w)->isEditable());
		if (typing) {
			if (e->type() == QEvent::KeyPress &&
				(k->key() == Qt::Key_Escape || k->key() == Qt::Key_Return ||
				 k->key() == Qt::Key_Enter)) {
				if (k->key() == Qt::Key_Escape) {
					canvas_->setFocus();
					return true;
				}
				// Enter keeps the value, then the keys are for the field again
				QTimer::singleShot(0, canvas_, [this] { canvas_->setFocus(); });
			}
			// Shift + letter is a capital here, not a shortcut
			if (e->type() == QEvent::ShortcutOverride && !(k->modifiers() & Qt::ControlModifier) &&
				!k->text().isEmpty() && k->text()[0].isPrint()) {
				e->accept();
				return true;
			}
			return QMainWindow::eventFilter(o, e);
		}
		if (e->type() == QEvent::ShortcutOverride)
			return QMainWindow::eventFilter(o, e);
		if (handleKey(k, e->type() == QEvent::KeyPress))
			return true;
	}
	return QMainWindow::eventFilter(o, e);
}

bool
MainWindow::handleKey(QKeyEvent* e, bool down)
{
	const auto m = e->modifiers() & ~Qt::KeypadModifier;
	const int key = e->key();
	if (key >= Qt::Key_0 && key <= Qt::Key_9 && (!down || m == Qt::NoModifier)) {
		if (!e->isAutoRepeat())
			canvas_->laneKey(key == Qt::Key_0 ? 9 : key - Qt::Key_1, down);
		return true;
	}
	if (!down)
		return false;
	const bool shift = m == Qt::ShiftModifier, alt = m == Qt::AltModifier;
	const int up = canvas_->view().downscroll ? 1 : -1; // what is above is later
	const int step = kRowsPerMeasure / canvas_->snap();
	if (alt) {
		switch (key) {
			case Qt::Key_Up: doc_.shiftSelection(up * step, 0); return true;
			case Qt::Key_Down: doc_.shiftSelection(-up * step, 0); return true;
			case Qt::Key_Left: doc_.shiftSelection(0, -1); return true;
			case Qt::Key_Right: doc_.shiftSelection(0, 1); return true;
			default: return false;
		}
	}
	if (shift) {
		auto rateStep = [&](int d) {
			int i = rate_->currentIndex() + d;
			i = std::clamp(i, 0, rate_->count() - 1);
			rate_->setCurrentIndex(i);
			setRate(rate_->currentData().toDouble());
		};
		switch (key) {
			case Qt::Key_Left: rateStep(-1); return true;
			case Qt::Key_Right: rateStep(1); return true;
			case Qt::Key_Up: setVolume(volume_->value() + 5); return true;
			case Qt::Key_Down: setVolume(volume_->value() - 5); return true;
			case Qt::Key_Space: canvas_->stopPlay(true); return true;
			default: return false;
		}
	}
	if (m != Qt::NoModifier)
		return false;
	switch (key) {
		case Qt::Key_Space:
			if (!e->isAutoRepeat())
				canvas_->togglePlay();
			return true;
		case Qt::Key_Up: canvas_->stepRows(up, double(kRowsPerMeasure) / canvas_->snap()); return true;
		case Qt::Key_Down: canvas_->stepRows(-up, double(kRowsPerMeasure) / canvas_->snap()); return true;
		case Qt::Key_PageUp: canvas_->stepRows(up, kRowsPerMeasure); return true;
		case Qt::Key_PageDown: canvas_->stepRows(-up, kRowsPerMeasure); return true;
		case Qt::Key_Home: canvas_->seekRow(0); return true;
		case Qt::Key_End: canvas_->seek(canvas_->songEnd()); return true;
		case Qt::Key_Left: canvas_->stepSnap(-1); return true;
		case Qt::Key_Right: canvas_->stepSnap(1); return true;
		case Qt::Key_Q: canvas_->setTool(Canvas::Tool::Pen); return true;
		case Qt::Key_W: canvas_->setTool(Canvas::Tool::Brush); return true;
		case Qt::Key_A: canvas_->setTool(Canvas::Tool::Wave); return true;
		case Qt::Key_E: canvas_->setTool(Canvas::Tool::Select); return true;
		case Qt::Key_R: canvas_->setTool(Canvas::Tool::Eraser); return true;
		case Qt::Key_S: canvas_->setTool(Canvas::Tool::Tempo); return true;
		case Qt::Key_Y: doc_.mirrorSelection(true, false); return true;
		case Qt::Key_T: doc_.mirrorSelection(false, true); return true;
		case Qt::Key_G: doc_.mirrorSelection(true, true); return true;
		case Qt::Key_L: loop_->toggle(); return true;
		case Qt::Key_H: {
			bool anyTap = false;
			for (const auto& n : doc_.selectedNotes())
				anyTap = anyTap || !n.isLong();
			doc_.convertSelection(anyTap ? NoteType::Hold : NoteType::Tap, step);
			return true;
		}
		case Qt::Key_F3: beatTick_->toggle(); return true;
		case Qt::Key_F4: noteTick_->toggle(); return true;
		case Qt::Key_Delete:
		case Qt::Key_Backspace: doc_.deleteSelection(); return true;
		case Qt::Key_Plus: canvas_->setZoom(canvas_->zoom() * 1.15); return true;
		case Qt::Key_Minus: canvas_->setZoom(canvas_->zoom() / 1.15); return true;
		case Qt::Key_Tab: {
			// first press: start of the part, second press: its end
			const int row = canvas_->cursorRow();
			if (regionAnchor_ < 0) {
				regionAnchor_ = row;
				doc_.setRegion(0, 0);
				say(T("Początek fragmentu ustawiony. Tab jeszcze raz ustawi koniec.",
					  "Start of the part is set. Tab again sets the end."));
			} else {
				doc_.setRegion(regionAnchor_, row);
				regionAnchor_ = -1;
			}
			return true;
		}
		case Qt::Key_Escape:
			regionAnchor_ = -1;
			if (!doc_.selection().isEmpty())
				doc_.clearSelection();
			else
				doc_.setRegion(0, 0);
			return true;
		default:
			return false;
	}
}

// ------------------------------------------------------------------- files

bool
MainWindow::maybeSave()
{
	if (!doc_.isDirty())
		return true;
	QMessageBox box(this);
	box.setWindowTitle(kAppName);
	box.setText(T("Zapisać zmiany w „%1”?", "Save the changes to “%1”?").arg(doc_.file().tag("TITLE")));
	auto* yes = box.addButton(T("Zapisz", "Save"), QMessageBox::AcceptRole);
	auto* no = box.addButton(T("Nie zapisuj", "Don't save"), QMessageBox::DestructiveRole);
	box.addButton(T("Anuluj", "Cancel"), QMessageBox::RejectRole);
	box.setDefaultButton(yes);
	box.exec();
	if (box.clickedButton() == yes)
		return save();
	if (box.clickedButton() == no) {
		dropAutosave();
		return true;
	}
	return false;
}

bool
MainWindow::openPath(const QString& given)
{
	QString path = given;
	if (path.endsWith(".ojm", Qt::CaseInsensitive)) // the sounds; the chart lies next to them
		for (const char* e : { "ojn", "OJN" })
			if (QFileInfo::exists(path.chopped(3) + e))
				path = path.chopped(3) + e;
	if (IsChart(path))
		return openChart(QFileInfo(path).absoluteFilePath());
	if (IsAudio(path)) {
		newFromAudio(QFileInfo(path).absoluteFilePath());
		return true;
	}
	QMessageBox::warning(this,
						 kAppName,
						 T("Edytor otwiera charty .sm, .ssc i .ojn oraz pliki muzyki.",
						   "The editor opens .sm, .ssc and .ojn charts and music files."));
	return false;
}

bool
MainWindow::openChart(const QString& path)
{
	if (!maybeSave())
		return false;
	Simfile f;
	QString error;
	QStringList warnings;
	const bool o2 = path.endsWith(".ojn", Qt::CaseInsensitive);
	int slotBits = 0;
	QVector<O2Group> groups;
	bool loaded = o2 ? ReadOjn(path, {}, 0, f, groups, error) : f.load(path, error, warnings);
	if (loaded && groups.size() > 1) {
		QStringList names;
		for (const auto& g : groups)
			names << g.name;
		bool ok = false;
		const QString pick = QInputDialog::getItem(
		  this,
		  kAppName,
		  T("Charty w tym pliku mają różne tempo, więc otwierają się osobno.\nKtóry otworzyć? Pozostałe zostaną w pliku bez zmian.",
			"The charts in this file have different tempos, so they open one at a time.\nWhich one? The others stay in the file as they are."),
		  names, 0, false, &ok);
		if (!ok)
			return false;
		slotBits = groups[names.indexOf(pick)].slotBits;
		loaded = ReadOjn(path, {}, slotBits, f, groups, error);
	}
	if (!loaded) {
		QMessageBox::warning(this,
							 kAppName,
							 T("Nie można otworzyć pliku:\n%1", "Can't open the file:\n%1")
							   .arg(path + "\n" + (error == "empty" ? T("To nie jest chart.", "It is not a chart.") : error)));
		return false;
	}
	bool restored = false;
	const QString saved = autosavePath(path);
	if (QFileInfo(saved).exists() &&
		QFileInfo(saved).lastModified() > QFileInfo(path).lastModified()) {
		const auto a = QMessageBox::question(
		  this,
		  kAppName,
		  T("Zostały niezapisane zmiany z %1. Wczytać je?", "There are unsaved changes from %1. Load them?")
			.arg(QFileInfo(saved).lastModified().toString("yyyy-MM-dd HH:mm")));
		Simfile g;
		QStringList w;
		if (a == QMessageBox::Yes &&
			(o2 ? ReadOjn(saved, path, slotBits, g, groups, error) : g.load(saved, error, w))) {
			f = g;
			restored = true;
		}
	}
	doc_.open(f, path, restored);
	if (o2) // the hardest one is what people open these for
		doc_.setChartIndex(int(f.charts.size()) - 1);
	addRecent(path);
	loadMusic();
	QStringList text;
	if (warnings.contains("split-timing"))
		text << T("Chart ma własne tempo (split timing). Edytor pokazuje tempo utworu, a dane "
				  "chartu zapisze bez zmian.",
				  "A chart has its own timing (split timing). The editor shows the song's, and "
				  "keeps the chart's data as it is.");
	if (warnings.contains("negative-bpm"))
		text << T("Plik ma ujemne BPM. Czas w edytorze może się w tych miejscach nie zgadzać z grą.",
				  "The file has negative BPMs. Times may differ from the game there.");
	if (warnings.contains("open-hold"))
		text << T("W pliku były LN bez końca, zostały zamienione na zwykłe nuty.",
				  "The file had LNs without an end; they became plain notes.");
	if (!text.isEmpty())
		QMessageBox::information(this, kAppName, text.join("\n\n"));
	return true;
}

void
MainWindow::newFromAudio(const QString& audio)
{
	if (!maybeSave())
		return;
	NewSongDialog d(audio, this);
	if (d.exec() != QDialog::Accepted)
		return;
	doc_.open(d.file(), d.chartPath(), true);
	showPage(0);
	if (save())
		say(T("Chart utworzony. Zacznij od Znajdź BPM.", "Chart created. Start with Find BPM."));
	addRecent(d.chartPath());
	loadMusic();
}

void
MainWindow::loadMusic()
{
	if (cancel_)
		*cancel_ = true;
	const quint64 id = ++loadId_;
	canvas_->setAnalysis(nullptr);
	canvas_->setSpectrogram(nullptr);
	audio_.reset();
	player_.setSong(nullptr);
	sync_->songLoading();
	const auto o2 = doc_.file().o2;
	const QString path = o2 ? o2->bank : MusicFile(doc_.file(), doc_.path());
	const QString music = o2 ? QFileInfo(doc_.path()).completeBaseName() + ".ojm" : doc_.file().tag("MUSIC").trimmed();
	if (path.isEmpty()) {
		progress_->hide();
		say(T("Nie ma pliku muzyki: %1", "The music file is missing: %1").arg(music));
		return;
	}
	progress_->setValue(0);
	progress_->show();
	cancel_ = std::make_shared<std::atomic<bool>>(false);
	auto cancel = cancel_;
	const std::string file = path.toStdString();
	auto* t = QThread::create([this, id, cancel, file, o2] {
		auto audio = std::make_shared<AudioData>();
		std::string error;
		const bool ok = o2 ? MixO2(*o2, *audio, error, cancel.get()) : LoadAudioFile(file, *audio, error);
		if (*cancel)
			return;
		auto post = [this, id](auto fn) {
			QMetaObject::invokeMethod(
			  this,
			  [this, id, fn] {
				  if (id == loadId_)
					  fn();
			  },
			  Qt::QueuedConnection);
		};
		if (!ok) {
			post([this, error] {
				progress_->hide();
				say(T("Nie można wczytać muzyki: %1", "Can't load the music: %1")
					  .arg(QString::fromStdString(error)));
			});
			return;
		}
		auto a = std::make_shared<Analysis>();
		a->seconds = audio->seconds();
		a->wave = BuildWaveform(*audio);
		if (*cancel)
			return;
		post([this, audio, a] {
			progress_->setValue(25);
			player_.setSong(audio);
			canvas_->setAnalysis(a);
			audio_ = audio;
			loadSpectrogram();
		});
		const auto mono = audio->mono();
		auto onsets = FindOnsets(
		  mono.data(),
		  mono.size(),
		  audio->rate,
		  [&](double p) {
			  post([this, p] { progress_->setValue(25 + int(p * 75)); });
		  },
		  cancel.get());
		if (*cancel)
			return;
		// the first part is on screen already, so this is a new object
		auto full = std::make_shared<Analysis>(*a);
		full->onsets = std::move(onsets);
		post([this, full] {
			canvas_->setAnalysis(full);
			sync_->analysisReady();
			progress_->hide();
		});
	});
	loaders_.push_back(t);
	t->start();
}

void
MainWindow::loadSpectrogram()
{
	if (!canvas_->view().wantsSpectrogram() || !audio_ || spectrogramId_ == loadId_)
		return;
	const quint64 id = spectrogramId_ = loadId_;
	auto* t = QThread::create([this, id, audio = audio_, cancel = cancel_] {
		auto s = std::make_shared<Spectrogram>();
		if (!BuildSpectrogram(*audio, *s, cancel.get()))
			return;
		QMetaObject::invokeMethod(
		  this,
		  [this, id, s] {
			  if (id == loadId_)
				  canvas_->setSpectrogram(s);
		  },
		  Qt::QueuedConnection);
	});
	loaders_.push_back(t);
	t->start();
}

bool
MainWindow::bytesFor(const QString& path, QByteArray& data, QString& error) const
{
	if (!path.endsWith(".ojn", Qt::CaseInsensitive)) {
		data = doc_.file().toBytes(path.endsWith(".ssc", Qt::CaseInsensitive));
		return true;
	}
	O2Job job;
	return PlanO2Save(doc_.file(), job, error) && WriteOjn(doc_.file(), job, data, error);
}

bool
MainWindow::writeTo(const QString& path)
{
	QByteArray data;
	QString error;
	if (bytesFor(path, data, error) && WriteFile(path, data, error))
		return true;
	QMessageBox::warning(this,
						 kAppName,
						 T("Nie udało się zapisać:\n%1", "Saving failed:\n%1").arg(path + "\n" + error));
	return false;
}

bool
MainWindow::save()
{
	if (!doc_.isOpen())
		return false;
	if (doc_.path().isEmpty())
		return saveAs();
	if (!writeTo(doc_.path()))
		return false;
	dropAutosave();
	doc_.markSaved();
	// the game keeps what it read before, also after a restart
	say(T("Zapisano. W grze, na liście utworów: Ctrl+Shift+R wczytuje zmiany, Ctrl+Q dodaje nowy utwór.",
		  "Saved. In the game's song list Ctrl+Shift+R loads the changes, Ctrl+Q adds a new song."));
	return true;
}

bool
MainWindow::saveAs()
{
	if (!doc_.isOpen())
		return false;
	const bool o2 = bool(doc_.file().o2);
	QString start = doc_.path();
	if (o2) {
		// the pack new charts go to, or else the one this song is in
		const QString songs = FindSongsDir(), pack = QSettings().value("pack").toString();
		QDir dir = QFileInfo(start).absoluteDir();
		if (!songs.isEmpty() && !pack.isEmpty() && QDir(songs + '/' + pack).exists())
			dir = QDir(songs + '/' + pack);
		else if (QFileInfo(dir.absolutePath()).dir() != QDir(songs))
			dir.cdUp();
		start = dir.absoluteFilePath(SafeName(doc_.file().tag("TITLE")) + ".sm");
	}
	QString p = QFileDialog::getSaveFileName(this,
											 T("Zapisz chart", "Save the chart"),
											 start,
											 "StepMania (*.sm);;StepMania 5 (*.ssc)");
	if (p.isEmpty())
		return false;
	if (p.endsWith(".ojn", Qt::CaseInsensitive)) {
		exportOjn();
		return false;
	}
	if (!IsChart(p))
		p += ".sm";
	if (o2)
		return leaveOjn(p);
	if (!writeTo(p))
		return false;
	dropAutosave();
	const bool moved = QFileInfo(p).absolutePath() != QFileInfo(doc_.path()).absolutePath();
	doc_.setPath(p);
	doc_.markSaved();
	addRecent(p);
	if (moved)
		loadMusic();
	say(T("Zapisano", "Saved"));
	return true;
}

// An .ojn saved as .sm: the music and the picture come out of it, and the .sm
// is what is open from then on
bool
MainWindow::leaveOjn(QString path)
{
	const QFileInfo info(path);
	const QString name = info.completeBaseName();
	// a pack holds folders, one for each song
	if (QFileInfo(info.absolutePath()).dir() == QDir(FindSongsDir()))
		path = info.absolutePath() + '/' + name + '/' + info.fileName();
	const QDir dir = QFileInfo(path).absoluteDir();
	Simfile f = doc_.file();
	const auto src = f.o2;
	QString error;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	bool ok = QDir().mkpath(dir.absolutePath());
	QByteArray ogg;
	double at = 0.;
	if (ok && !src->bank.isEmpty())
		ok = O2Music(*src, ogg, at, error);
	static const QRegularExpression special("[;:#\\\\]"); // these mean something in chart files
	const QString plain = QString(name).replace(special, "_");
	if (ok && !ogg.isEmpty()) {
		ok = WriteFile(dir.absoluteFilePath(plain + ".ogg"), ogg, error);
		f.setTag("MUSIC", plain + ".ogg");
		f.offset += at;
	}
	QString ext;
	const QByteArray cover = O2Cover(*src, ext);
	if (ok && !cover.isEmpty()) {
		ok = WriteFile(dir.absoluteFilePath(plain + '.' + ext), cover, error);
		f.setTag("BACKGROUND", plain + '.' + ext);
		f.setTag("BANNER", plain + '.' + ext);
	}
	f.o2.reset();
	for (auto& c : f.charts) {
		c.slotBits = 0;
		for (auto& n : c.notes)
			n.key = -1; // the sounds are in the music now
	}
	ok = ok && WriteFile(path, f.toBytes(path.endsWith(".ssc", Qt::CaseInsensitive)), error);
	QApplication::restoreOverrideCursor();
	if (!ok) {
		QMessageBox::warning(this,
							 kAppName,
							 T("Nie udało się zapisać:\n%1", "Saving failed:\n%1").arg(path + "\n" + error));
		return false;
	}
	dropAutosave();
	const int chart = doc_.chartIndex();
	const double row = canvas_->cursorRowExact();
	doc_.open(f, path, false);
	doc_.setChartIndex(chart);
	canvas_->seekRow(row);
	addRecent(path);
	loadMusic();
	say(T("Zapisano jako %1. Teraz edytujesz ten plik.", "Saved as %1. This is the file you edit now.").arg(path));
	return true;
}

void
MainWindow::exportOjn()
{
	if (!doc_.isOpen())
		return;
	// a copy, others may change the song while the window is open
	Document now;
	now.open(doc_.file(), doc_.path(), false);
	now.setChartIndex(doc_.chartIndex());
	O2ExportDialog d(now, this);
	if (d.exec() == QDialog::Accepted)
		say(T("Wyeksportowano %1.", "Exported %1.").arg(d.path()) + (d.note().isEmpty() ? "" : ' ' + d.note()));
}

// ----------------------------------------------------------------- together

bool
MainWindow::createRoom(const QString& name)
{
	if (!doc_.isOpen())
		return false;
	if (doc_.file().o2) {
		// the sounds of an .ojn are mixed on this computer only
		QMessageBox box(QMessageBox::Question,
						kAppName,
						T("Żeby edytować razem utwór z O2Jam, trzeba go najpierw zapisać jako .sm. Muzyka zapisze się obok.",
						  "To chart an O2Jam song together, save it as an .sm first. The music is saved next to it."),
						QMessageBox::NoButton,
						this);
		auto* yes = box.addButton(T("Zapisz jako .sm…", "Save as .sm…"), QMessageBox::AcceptRole);
		box.addButton(T("Anuluj", "Cancel"), QMessageBox::RejectRole);
		box.exec();
		if (box.clickedButton() != yes || !saveAs() || doc_.file().o2)
			return false;
	}
	if (doc_.path().isEmpty() && !saveAs())
		return false;
	room_->create(name, MusicFile(doc_.file(), doc_.path()));
	return true;
}

bool
MainWindow::joinRoom(const QString& code, const QString& name)
{
	if (!maybeSave())
		return false;
	askedAt_ = doc_.state();
	room_->join(code, name);
	return true;
}

// The song of the room is here. It gets a folder of its own in the game, or the
// one it got the last time: that is the one with the same music.
void
MainWindow::songArrived()
{
	QString songs = FindSongsDir();
	if (songs.isEmpty())
		songs = QFileDialog::getExistingDirectory(this, T("Gdzie zapisać utwór z pokoju?", "Where to save the song of the room?"));
	if (room_->state() != Room::State::Loading)
		return; // it was over before the answer
	if (songs.isEmpty()) {
		room_->leave();
		return;
	}
	const QString music = room_->musicName();
	if (!music.isEmpty())
		for (const auto& p : QSettings().value("room/songs").toStringList()) {
			const QFileInfo had(p);
			const QString there = had.dir().absoluteFilePath(music);
			if (had.isFile() && had.suffix() == QFileInfo(room_->songFile()).suffix() && room_->isMusic(there)) {
				arrivedPath_ = p;
				arrivedMusic_ = there;
				openArrived();
				return;
			}
		}
	if (!FindSongsDir().isEmpty())
		songs += '/' + SafeName(QSettings().value("pack", T("Moje charty", "My charts")).toString());
	QString name = SafeName(room_->song().tag("TITLE"));
	if (name.isEmpty())
		name = "song";
	QDir dir(songs + '/' + name);
	for (int n = 2; dir.exists() && !dir.isEmpty(); n++)
		dir.setPath(songs + '/' + name + QStringLiteral(" (%1)").arg(n));
	arrivedPath_ = dir.absoluteFilePath(room_->songFile());
	arrivedMusic_ = music.isEmpty() ? QString() : dir.absoluteFilePath(music);
	if (music.isEmpty())
		openArrived();
	else
		room_->fetchMusic(arrivedMusic_);
}

void
MainWindow::openArrived()
{
	if (doc_.state() != askedAt_ && !maybeSave()) {
		room_->leave();
		return;
	}
	if (room_->state() != Room::State::Loading)
		return;
	QString error;
	Simfile f = room_->song();
	if (!arrivedMusic_.isEmpty())
		f.setTag("MUSIC", QFileInfo(arrivedMusic_).fileName());
	QDir().mkpath(QFileInfo(arrivedPath_).absolutePath());
	if (!WriteFile(arrivedPath_, f.toBytes(arrivedPath_.endsWith(".ssc", Qt::CaseInsensitive)), error)) {
		room_->leave();
		QMessageBox::warning(this, kAppName, T("Nie udało się zapisać:\n%1", "Saving failed:\n%1").arg(arrivedPath_ + '\n' + error));
		return;
	}
	QSettings s;
	auto mine = s.value("room/songs").toStringList();
	mine.removeAll(arrivedPath_);
	mine.prepend(arrivedPath_);
	s.setValue("room/songs", mine.mid(0, 300));
	room_->openSong(arrivedPath_, arrivedMusic_);
	addRecent(arrivedPath_);
	loadMusic();
	say(T("Jesteś w pokoju. Utwór zapisany w %1", "You are in the room. The song is saved in %1")
		  .arg(QFileInfo(arrivedPath_).absolutePath()));
}

void
MainWindow::showPlace()
{
	if (room_->state() != Room::State::On || !doc_.hasChart())
		return;
	const bool plays = canvas_->isPlaying();
	double row = 0., lane = 0.;
	const bool points = canvas_->pointer(row, lane);
	room_->setPlace(doc_.chart().uid, plays ? canvas_->now() : canvas_->targetTime(), plays ? player_.rate() : 0., points, row, lane);
}

QString
MainWindow::autosavePath(const QString& chart) const
{
	const auto h = QCryptographicHash::hash(chart.toUtf8(), QCryptographicHash::Md5).toHex();
	return DataDir("autosave") + '/' + QString::fromLatin1(h) + '.' + QFileInfo(chart).suffix().toLower();
}

void
MainWindow::autosave()
{
	if (!autosavePending_ || !doc_.isDirty() || doc_.editing() || doc_.path().isEmpty())
		return;
	autosavePending_ = false;
	QByteArray data;
	QString error;
	QSaveFile f(autosavePath(doc_.path()));
	if (bytesFor(doc_.path(), data, error) && f.open(QIODevice::WriteOnly)) {
		f.write(data);
		f.commit();
	}
}

void
MainWindow::dropAutosave()
{
	if (!doc_.path().isEmpty())
		QFile::remove(autosavePath(doc_.path()));
	autosavePending_ = false;
}

void
MainWindow::addRecent(const QString& path)
{
	QSettings s;
	auto l = s.value("recent").toStringList();
	l.removeAll(path);
	l.prepend(path);
	while (l.size() > 12)
		l.removeLast();
	s.setValue("recent", l);
	s.setValue("lastDir", QFileInfo(path).absolutePath());
	refreshRecent();
}

void
MainWindow::refreshRecent()
{
	recent_->clear();
	const auto l = QSettings().value("recent").toStringList();
	recent_->setEnabled(!l.isEmpty());
	for (const auto& p : l) {
		const QFileInfo i(p);
		auto* a = recent_->addAction((i.dir().dirName() + '/' + i.fileName()).replace('&', "&&"));
		a->setToolTip(p);
		connect(a, &QAction::triggered, this, [this, p] { openPath(p); });
	}
}

void
MainWindow::closeEvent(QCloseEvent* e)
{
	canvas_->stopPlay(false);
	if (!maybeSave()) {
		e->ignore();
		return;
	}
	room_->leave();
	QSettings s;
	if (!isMaximized())
		s.setValue("size", size());
	s.setValue("maximized", isMaximized());
	s.setValue("view/zoom", canvas_->zoom());
	for (int i = 0; i < Canvas::kStrips; i++) {
		const auto& strip = canvas_->view().strips[i];
		const QString key = kStripKeys[i];
		s.setValue(key + "Left", strip.left);
		s.setValue(key + "Gap", strip.gap);
		s.setValue(key + "Width", strip.width);
	}
	s.setValue("view/innerStrip", canvas_->view().inner);
	s.setValue("snap", canvas_->snap());
	s.setValue("volume", volume_->value());
	s.setValue("tickVolume", tickVolume_->value());
	s.setValue("noteTick", noteTick_->isChecked());
	s.setValue("beatTick", beatTick_->isChecked());
	e->accept();
}

void
MainWindow::dragEnterEvent(QDragEnterEvent* e)
{
	for (const auto& u : e->mimeData()->urls())
		if (IsChart(u.toLocalFile()) || IsAudio(u.toLocalFile())) {
			e->acceptProposedAction();
			return;
		}
}

void
MainWindow::dropEvent(QDropEvent* e)
{
	for (const auto& u : e->mimeData()->urls()) {
		const QString p = u.toLocalFile();
		if (IsChart(p) || IsAudio(p)) {
			e->acceptProposedAction();
			// after the drop is over, so the file manager isn't kept waiting
			QTimer::singleShot(0, this, [this, p] { openPath(p); });
			return;
		}
	}
}

// ------------------------------------------------------------------ status

void
MainWindow::say(const QString& text)
{
	message_->setText(text);
	messageTimer_.start(9000);
}

void
MainWindow::setRate(double r)
{
	const bool playing = canvas_->isPlaying();
	const double at = canvas_->targetTime();
	player_.setRate(r);
	if (playing)
		player_.play(at);
}

void
MainWindow::setVolume(int v)
{
	volume_->setValue(std::clamp(v, 0, 100));
}

void
MainWindow::applyVolumes()
{
	if (!volume_ || !tickVolume_)
		return;
	auto curve = [](int v) { return std::pow(v / 100., 1.7); };
	player_.setVolumes(curve(volume_->value()), curve(tickVolume_->value()));
}

void
MainWindow::refreshTitle()
{
	if (!doc_.isOpen()) {
		setWindowTitle(kAppName);
		return;
	}
	QString t = doc_.file().tag("TITLE");
	if (t.isEmpty())
		t = QFileInfo(doc_.path()).fileName();
	setWindowTitle((doc_.isDirty() ? "● " : "") + t + " – " + kAppName);
}

void
MainWindow::refreshActions()
{
	const bool open = doc_.isOpen(), sel = !doc_.selection().isEmpty();
	for (auto* a : needFile_)
		a->setEnabled(open);
	for (auto* a : needSelection_)
		a->setEnabled(sel);
	undo_->setEnabled(doc_.canUndo());
	redo_->setEnabled(doc_.canRedo());
	undo_->setText(T("Cofnij", "Undo") + (doc_.canUndo() ? ": " + doc_.undoLabel() : QString()));
	redo_->setText(T("Ponów", "Redo") + (doc_.canRedo() ? ": " + doc_.redoLabel() : QString()));
}

void
MainWindow::refreshStatus()
{
	if (!place_ || !doc_.isOpen()) {
		if (place_)
			place_->clear();
		if (info_)
			info_->clear();
		return;
	}
	const double t = canvas_->isPlaying() ? canvas_->now() : canvas_->targetTime();
	const double r = std::max(0., doc_.timing().rowAt(t));
	const int ms = int(std::lround(std::abs(t) * 1000.));
	place_->setText(QStringLiteral("%1%2:%3.%4     %5 %6     %7 BPM")
					  .arg(t < 0. ? "-" : "")
					  .arg(ms / 60000)
					  .arg(ms / 1000 % 60, 2, 10, QChar('0'))
					  .arg(ms % 1000, 3, 10, QChar('0'))
					  .arg(T("takt", "measure"))
					  .arg(r / kRowsPerMeasure, 0, 'f', 2)
					  .arg(Style::number(doc_.timing().bpmAt(r), 3)));
	QString i;
	if (!doc_.selection().isEmpty())
		i = T("Zaznaczone: %1", "Selected: %1").arg(doc_.selection().size()) + "     ";
	if (doc_.hasChart())
		i += ChartTitle(doc_.chart()) + "     " + T("nut: %1", "notes: %1").arg(doc_.chart().noteCount());
	info_->setText(i);
}

void
MainWindow::showHelp()
{
	const QString t = T(
	  "<table><tr><td><h3>Myszka</h3>"
	  "<table cellpadding=3>"
	  "<tr><td><b>Lewy klik</b></td><td>stawia nutę</td></tr>"
	  "<tr><td><b>Lewy, przeciągnięcie</b></td><td>rysuje LN; na nucie: przesuwa ją (z Ctrl: kopiuje)</td></tr>"
	  "<tr><td><b>Koniec LN</b></td><td>zmienia długość; Shift + przeciągnięcie robi LN ze zwykłej nuty</td></tr>"
	  "<tr><td><b>Prawy przycisk</b></td><td>zmazuje, także ciągnąc</td></tr>"
	  "<tr><td><b>Shift albo Ctrl + ramka</b></td><td>zaznacza nuty</td></tr>"
	  "<tr><td><b>Kółko</b></td><td>przewija; z Ctrl: przybliżenie; z Shift: snap</td></tr>"
	  "<tr><td><b>Środkowy przycisk</b></td><td>przeciąga widok</td></tr>"
	  "<tr><td><b>Paski obok torów</b></td><td>przeciągnięcie przesuwa pasek, brzeg zmienia szerokość</td></tr>"
	  "<tr><td><b>Numery taktów</b></td><td>klik przechodzi, przeciągnięcie zaznacza fragment</td></tr>"
	  "<tr><td><b>Alt podczas ciągnięcia</b></td><td>bez snapu (1/192)</td></tr>"
	  "</table>"
	  "<h3>W grze, na liście utworów</h3>"
	  "<table cellpadding=3>"
	  "<tr><td><b>Ctrl + Q</b></td><td>dodaje nowe utwory bez restartu</td></tr>"
	  "<tr><td><b>Ctrl + Shift + R</b></td><td>wczytuje na nowo zmieniony chart. Gra pamięta stary, więc trzeba to zrobić także po restarcie</td></tr>"
	  "</table></td><td width=28></td><td><h3>Klawisze</h3>"
	  "<table cellpadding=3>"
	  "<tr><td><b>Spacja</b></td><td>odtwarza i zatrzymuje; Shift + spacja wraca na początek</td></tr>"
	  "<tr><td><b>1–9, 0</b></td><td>nuta w torze na playheadzie, także podczas odtwarzania</td></tr>"
	  "<tr><td><b>↑ ↓, PgUp PgDn</b></td><td>o jedną linię, o takt</td></tr>"
	  "<tr><td><b>← →</b></td><td>snap; z Shift: prędkość muzyki</td></tr>"
	  "<tr><td><b>Q W A E R S</b></td><td>ołówek, pędzel, fala z LN, zaznaczanie, gumka, siatka</td></tr>"
	  "<tr><td><b>Y T G</b></td><td>odbija zaznaczone w poziomie, w pionie, w obu</td></tr>"
	  "<tr><td><b>H</b></td><td>zaznaczone nuty na LN i z powrotem</td></tr>"
	  "<tr><td><b>Shift + H</b></td><td>full LN: zaznaczone trzymają do następnej nuty w torze; przerwa jak Snap</td></tr>"
	  "<tr><td><b>Alt + strzałki</b></td><td>przesuwa zaznaczone</td></tr>"
	  "<tr><td><b>Tab, Tab</b></td><td>początek i koniec fragmentu; L zapętla go</td></tr>"
	  "<tr><td><b>F3, F4</b></td><td>tik na beatach, tik na nutach</td></tr>"
	  "<tr><td><b>Ctrl + B</b></td><td>szuka BPM</td></tr>"
	  "<tr><td><b>F7</b></td><td>spektrogram zamiast waveformu</td></tr>"
	  "<tr><td><b>Shift + F7, F8</b></td><td>spektrogram i drugi waveform obok torów</td></tr>"
	  "<tr><td><b>Ctrl + E</b></td><td>eksport do O2Jam (.ojn i .ojm)</td></tr>"
	  "<tr><td><b>Shift + M</b></td><td>edytowanie razem z innymi przez internet</td></tr>"
	  "</table></td></tr></table>",
	  "<table><tr><td><h3>Mouse</h3>"
	  "<table cellpadding=3>"
	  "<tr><td><b>Left click</b></td><td>puts a note</td></tr>"
	  "<tr><td><b>Left drag</b></td><td>draws an LN; on a note: moves it (with Ctrl: copies it)</td></tr>"
	  "<tr><td><b>End of an LN</b></td><td>changes the length; Shift + drag makes an LN of a plain note</td></tr>"
	  "<tr><td><b>Right button</b></td><td>erases, dragging too</td></tr>"
	  "<tr><td><b>Shift or Ctrl + box</b></td><td>selects notes</td></tr>"
	  "<tr><td><b>Wheel</b></td><td>scrolls; with Ctrl: zoom; with Shift: snap</td></tr>"
	  "<tr><td><b>Middle button</b></td><td>drags the view</td></tr>"
	  "<tr><td><b>Strips beside</b></td><td>a drag moves one, its edge changes the width</td></tr>"
	  "<tr><td><b>Measure numbers</b></td><td>a click goes there, a drag marks a part</td></tr>"
	  "<tr><td><b>Alt while dragging</b></td><td>no snap (1/192)</td></tr>"
	  "</table>"
	  "<h3>In the game's song list</h3>"
	  "<table cellpadding=3>"
	  "<tr><td><b>Ctrl + Q</b></td><td>adds new songs without a restart</td></tr>"
	  "<tr><td><b>Ctrl + Shift + R</b></td><td>loads a changed chart again. The game remembers the old one, so this is needed after a restart too</td></tr>"
	  "</table></td><td width=28></td><td><h3>Keys</h3>"
	  "<table cellpadding=3>"
	  "<tr><td><b>Space</b></td><td>plays and pauses; Shift + space goes back to the start</td></tr>"
	  "<tr><td><b>1–9, 0</b></td><td>note in that lane at the playhead, while playing too</td></tr>"
	  "<tr><td><b>↑ ↓, PgUp PgDn</b></td><td>one line, one measure</td></tr>"
	  "<tr><td><b>← →</b></td><td>snap; with Shift: music speed</td></tr>"
	  "<tr><td><b>Q W A E R S</b></td><td>pen, brush, LN wave, select, eraser, grid</td></tr>"
	  "<tr><td><b>Y T G</b></td><td>mirrors the selection left-right, up-down, both</td></tr>"
	  "<tr><td><b>H</b></td><td>selected notes to LNs and back</td></tr>"
	  "<tr><td><b>Shift + H</b></td><td>full LN: the selected hold until the next note in the lane; the gap is the Snap</td></tr>"
	  "<tr><td><b>Alt + arrows</b></td><td>moves the selection</td></tr>"
	  "<tr><td><b>Tab, Tab</b></td><td>start and end of a part; L loops it</td></tr>"
	  "<tr><td><b>F3, F4</b></td><td>tick on beats, tick on notes</td></tr>"
	  "<tr><td><b>Ctrl + B</b></td><td>finds the BPM</td></tr>"
	  "<tr><td><b>F7</b></td><td>spectrogram in place of the waveform</td></tr>"
	  "<tr><td><b>Shift + F7, F8</b></td><td>spectrogram and second waveform beside the lanes</td></tr>"
	  "<tr><td><b>Ctrl + E</b></td><td>export to O2Jam (.ojn and .ojm)</td></tr>"
	  "<tr><td><b>Shift + M</b></td><td>charting with others over the internet</td></tr>"
	  "</table></td></tr></table>");
	QDialog box(this);
	box.setWindowTitle(T("Skróty i myszka", "Keys and mouse"));
	auto* text = new QLabel(t);
	text->setTextFormat(Qt::RichText);
	text->setWordWrap(true);
	text->setFixedWidth(1000);
	auto* close = new QPushButton("OK");
	connect(close, &QPushButton::clicked, &box, &QDialog::accept);
	auto* l = new QVBoxLayout(&box);
	l->setContentsMargins(20, 8, 20, 16);
	l->addWidget(text);
	l->addWidget(close, 0, Qt::AlignRight);
	box.exec();
}
