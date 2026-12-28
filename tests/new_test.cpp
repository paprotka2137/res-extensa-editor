// new_test game/ song.mp3 bpm beat-seconds outdir : the whole way from a sound
// file to charts in the game's Songs folder, the way a person would do it.
// `game` is a scratch folder with Songs and Themes in it.
#include "i18n.h"
#include "mainwindow.h"
#include "newsong.h"
#include "style.h"
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QTest>
#include <QTextStream>
#include <QTimer>
#include <cmath>

static int gBad = 0;
static QTextStream out(stdout);
static void
check(const QString& what, bool ok)
{
	out << (ok ? "ok    " : "FAIL  ") << what << '\n';
	out.flush();
	gBad += !ok;
}

static MainWindow* w;
static Canvas* c;
static Document* d;

static void
move(QPoint p, Qt::MouseButtons b)
{
	QMouseEvent e(QEvent::MouseMove, QPointF(p), c->mapToGlobal(QPointF(p)), Qt::NoButton, b, {});
	QApplication::sendEvent(c, &e);
}
static void
drag(QPoint a, QPoint b)
{
	move(a, Qt::NoButton);
	QTest::mousePress(c, Qt::LeftButton, {}, a);
	for (int i = 1; i <= 10; i++)
		move(a + (b - a) * i / 10, Qt::LeftButton);
	QTest::mouseRelease(c, Qt::LeftButton, {}, b);
}
static QPoint
at(double row, int col)
{
	return c->pointAt(row, col).toPoint();
}
static void
click(double row, int col)
{
	const QPoint p = at(row, col);
	move(p, Qt::NoButton);
	QTest::mousePress(c, Qt::LeftButton, {}, p);
	QTest::mouseRelease(c, Qt::LeftButton, {}, p);
}
static void
shot(const QString& f)
{
	QTest::qWait(60);
	QPixmap pm(w->size());
	w->render(&pm);
	pm.save(f);
}
static void
waitMusic()
{
	QElapsedTimer t;
	t.start();
	while ((!c->analysis() || c->analysis()->onsets.empty()) && t.elapsed() < 60000)
		QTest::qWait(20);
	check("music ready after " + QString::number(t.elapsed()) + " ms", c->analysis() && !c->analysis()->onsets.empty());
}
// fills the New chart dialog in and presses Create
static void
fillDialog(const QString& title, const QString& mode, const QString& picture)
{
	QTimer::singleShot(150, w, [=] {
		auto* dlg = qobject_cast<NewSongDialog*>(QApplication::activeModalWidget());
		check("the New chart dialog opens", dlg);
		if (!dlg)
			return;
		const auto edits = dlg->findChildren<QLineEdit*>();
		for (auto* e : edits)
			if (!e->isReadOnly() && !qobject_cast<QComboBox*>(e->parentWidget()) && !e->parentWidget()->inherits("QAbstractSpinBox")) {
				e->selectAll();
				QTest::keyClicks(e, title); // first one is the title
				break;
			}
		for (auto* b : dlg->findChildren<QComboBox*>())
			if (b->findData(mode) >= 0)
				b->setCurrentIndex(b->findData(mode));
		dlg->grab().save(picture);
		for (auto* b : dlg->findChildren<QPushButton*>())
			if (b->objectName() == "accent")
				QTest::mouseClick(b, Qt::LeftButton);
	});
}

int
main(int argc, char** argv)
{
	QApplication app(argc, argv);
	QCoreApplication::setOrganizationName("res-extensa");
	QCoreApplication::setApplicationName("res-extensa-editor-newtest");
	QLocale::setDefault(QLocale::c());
	gPolish = true;
	QApplication::setStyle(QStyleFactory::create("Fusion"));
	app.setStyleSheet(Style::sheet());
	const QStringList args = app.arguments(); // argv is not Unicode on Windows
	const QString game = args.value(1), song = args.value(2), dir = args.value(5);
	const double realBpm = args.value(3).toDouble(), realBeat = args.value(4).toDouble();
	QSettings().clear();
	SaveSongsDir(game + "/Songs");

	MainWindow win;
	w = &win;
	c = win.canvas();
	d = win.document();
	win.resize(1360, 880);
	win.show();
	QTest::qWait(100);

	fillDialog("Test 7K", "kb7-single", dir + "/n0-dialog.png");
	win.openPath(song);
	const QString made = game + "/Songs/Moje charty/Test 7K/Test 7K.sm";
	check("the chart lies in Songs/Moje charty: " + d->path(), QFileInfo::exists(made));
	check("with its music", QFileInfo::exists(QFileInfo(made).absolutePath() + '/' + d->file().tag("MUSIC")));
	waitMusic();
	win.sync()->findBpm();
	check("finds a tempo", !win.sync()->results().empty());
	win.sync()->applyResult(0);
	double bpm = d->file().bpms[0].bpm;
	if (std::abs(bpm * 2 - realBpm) < 0.02)
		d->scaleTempo(2.);
	bpm = d->file().bpms[0].bpm;
	check(QString("%1 BPM (real %2), beat off by %3 ms").arg(bpm).arg(realBpm)
			.arg(std::remainder(-d->file().offset - realBeat, 60. / realBpm) * 1000., 0, 'f', 1),
		  std::abs(bpm - realBpm) < 0.02 && std::abs(std::remainder(-d->file().offset - realBeat, 15. / realBpm)) < 0.012);

	// a pattern all the lanes take part in: a staircase, a chord, two holds
	c->setSnap(16);
	int B = 192 * 4;
	auto pattern = [&](int cols) {
		c->seekRow(B);
		QTest::qWait(350);
		for (int i = 0; i < cols; i++)
			click(B + 12 * i, i);
		c->seekRow(B + 192);
		QTest::qWait(350);
		drag(at(B + 192, 0), at(B + 192 + 96, 0));
		drag(at(B + 192 + 48, cols - 1), at(B + 192 + 144, cols - 1));
		click(B + 192 + 48, 2);
		click(B + 192 + 48, 3);
		QTest::qWait(30);
	};
	pattern(7);
	check(QString("mouse: %1 notes").arg(d->notes().size()), d->notes().size() == 11);
	shot(dir + "/n1-7k.png");

	// the other modes in the same file
	for (const char* type : { "kb7-double14", "kb7-nine", "kb7-double10" }) {
		Chart n;
		n.stepsType = type;
		n.cols = FindStyle(type)->cols;
		n.difficulty = "Challenge";
		n.meter = 7;
		d->addChart(n);
		pattern(n.cols);
		check(QString("%1: %2 notes").arg(type).arg(d->notes().size()), d->notes().size() == n.cols + 4);
		shot(dir + "/n-" + type + ".png");
	}
	// tempo change and stop, further on
	d->setChartIndex(0);
	c->seekRow(192 * 8);
	QTest::qWait(350);
	const double t8 = d->timing().timeAt(192 * 8);
	d->setBpmAt(192 * 6, bpm * 0.5);
	d->setStopAt(192 * 7, 0.25);
	check("tempo change and stop move what follows", d->timing().timeAt(192 * 8) > t8 + 0.25);
	c->seekRow(192 * 8);
	QTest::qWait(350);
	click(192 * 8, 3);
	check("note after them", d->find(192 * 8, 3) >= 0);
	check("saves", win.save());
	for (int i = 0; i < d->file().charts.size(); i++) {
		d->setChartIndex(i);
		out << "TIMES " << d->chart().stepsType;
		for (const auto& n : d->notes())
			out << ' ' << n.row << ':' << n.end << ':' << n.col << '@' << QString::number(d->timing().timeAt(n.row), 'f', 4);
		out << '\n';
	}
	d->setChartIndex(0);

	// the same chart with one more note, for the reload test in the game
	{
		click(192 * 8 + 48, 5);
		QFile f(dir + "/edited.sm");
		check("one more note", d->find(192 * 8 + 48, 5) >= 0 && f.open(QIODevice::WriteOnly) && f.write(d->file().toBytes(false)) > 0);
		d->undo();
	}

	// the tempo of a marked part only
	d->setChartIndex(0);
	{
		const double ref = d->timing().timeAt(192 * 10);
		(void)ref;
		const int a = 192 * 12, b = 192 * 24;
		d->setRegion(a, b);
		win.sync()->findBpm();
		check("finds the tempo of a marked part", !win.sync()->results().empty());
		const int bpmsBefore = int(d->file().bpms.size());
		win.sync()->applyResult(0);
		const double k = d->timing().bpmAt(a + 192);
		check(QString("sets it from there on: %1 BPM, %2 changes").arg(k).arg(d->file().bpms.size()),
			  int(d->file().bpms.size()) >= bpmsBefore &&
				(std::abs(k - realBpm) < 0.3 || std::abs(k * 2 - realBpm) < 0.3));
		d->undo();
	}
	d->markSaved();

	QTimer::singleShot(200, w, [&] {
		auto* b = QApplication::activeModalWidget();
		check("F1 opens the help", b);
		if (b) {
			b->grab().save(dir + "/n3-help.png");
			b->close();
		}
	});
	win.activateWindow();
	c->setFocus();
	QTest::qWait(50);
	check("the window has the keys", QApplication::activeWindow() == &win && QApplication::focusWidget() == c);
	QTest::keyClick(c, Qt::Key_F1);
	QTest::qWait(300);

	// another format goes through ffmpeg
	const QString flac = dir + "/Ktos - Inny format.flac";
	if (QFileInfo::exists(flac)) {
		fillDialog("Test OGG", "kb7-single", dir + "/n2-dialog-flac.png");
		win.openPath(flac);
		check("flac becomes ogg: " + d->file().tag("MUSIC"), d->file().tag("MUSIC").endsWith(".ogg") && QFileInfo::exists(QFileInfo(d->path()).absolutePath() + '/' + d->file().tag("MUSIC")));
		waitMusic();
	}
	// .ssc through the window
	const QString ssc = game + "/Songs/Moje charty/Test SSC/Test SSC.ssc";
	QDir().mkpath(QFileInfo(ssc).absolutePath());
	QFile::copy(QFileInfo(made).absolutePath() + '/' + QFileInfo(song).fileName(), QFileInfo(ssc).absolutePath() + '/' + QFileInfo(song).fileName());
	d->markSaved();
	win.openPath(made);
	waitMusic();
	d->begin("t");
	d->edit(Document::InfoChanged).setTag("TITLE", "Test SSC");
	d->commit();
	d->setPath(ssc);
	check("saves as ssc", win.save());
	Simfile again;
	QString err;
	QStringList warn;
	check("the ssc loads the same: " + err, again.load(ssc, err, warn) && again.charts.size() == d->file().charts.size() && again.charts[0].notes == d->file().charts[0].notes && again.charts[1].notes == d->file().charts[1].notes);
	// the program dies with unsaved work: the next start offers it
	d->markSaved();
	win.openPath(made);
	const int saved = int(d->notes().size());
	c->seekRow(192 * 10);
	QTest::qWait(350);
	click(192 * 10, 1);
	click(192 * 10 + 48, 4);
	QTest::qWait(22000);
	{
		QTimer::singleShot(300, w, [&] {
			auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
			check("asks about the unsaved changes", q);
			if (q)
				QTest::mouseClick(q->button(QMessageBox::Yes), Qt::LeftButton);
		});
		MainWindow second;
		second.openPath(made);
		check(QString("and brings them back: %1 -> %2 notes").arg(saved).arg(second.document()->notes().size()),
			  int(second.document()->notes().size()) == saved + 2 && second.document()->isDirty());
		check("saving them", second.save());
		second.document()->markSaved();
	}
	Simfile fin;
	check("they are in the file", fin.load(made, err, warn) && int(fin.charts[0].notes.size()) == saved + 2);
	check("the version before is kept in backups", QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/backups").entryList(QDir::Files).size() > 0);

	out << (gBad ? "FAILED " : "all good ") << gBad << '\n';
	out.flush();
	d->markSaved();
	return gBad != 0;
}
