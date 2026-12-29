// gui_test song.sm outdir : drives the real window with mouse and key events.
// Run with QT_QPA_PLATFORM=offscreen SDL_AUDIODRIVER=dummy and XDG_*_HOME set
// to a scratch folder.
#include "i18n.h"
#include "mainwindow.h"
#include "newsong.h"
#include "style.h"
#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QLayout>
#include <QLocale>
#include <QSettings>
#include <QStyleFactory>
#include <QTest>
#include <QTextStream>
#include <QToolButton>
#include <QWheelEvent>
#include <cmath>

static int gBad = 0;
static QTextStream out(stdout);
#define CHECK(what, cond)                                                       \
	do {                                                                        \
		const bool ok_ = (cond);                                                \
		out << (ok_ ? "ok    " : "FAIL  ") << what << '\n';                     \
		out.flush();                                                            \
		gBad += !ok_;                                                           \
	} while (0)

struct Driver
{
	MainWindow& w;
	Canvas* c;
	Document* d;
	QString dir;

	void settle(int ms = 350) { QTest::qWait(ms); }
	QPoint at(double row, int col) { return c->pointAt(row, col).toPoint(); }
	void press(QPoint p, Qt::MouseButton b = Qt::LeftButton, Qt::KeyboardModifiers m = {})
	{
		move(p, Qt::NoButton, m);
		QTest::mousePress(c, b, m, p);
	}
	void move(QPoint p, Qt::MouseButtons b = Qt::LeftButton, Qt::KeyboardModifiers m = {})
	{
		QMouseEvent e(QEvent::MouseMove, QPointF(p), c->mapToGlobal(QPointF(p)), Qt::NoButton, b, m);
		QApplication::sendEvent(c, &e);
	}
	void drag(QPoint a, QPoint b, Qt::MouseButton btn = Qt::LeftButton, Qt::KeyboardModifiers m = {}, int steps = 12)
	{
		press(a, btn, m);
		for (int i = 1; i <= steps; i++)
			move(a + (b - a) * i / steps, btn, m);
		QTest::mouseRelease(c, btn, m, b);
	}
	void click(QPoint p, Qt::MouseButton b = Qt::LeftButton, Qt::KeyboardModifiers m = {})
	{
		press(p, b, m);
		QTest::mouseRelease(c, b, m, p);
	}
	void key(Qt::Key k, Qt::KeyboardModifiers m = {}) { QTest::keyClick(c, k, m); }
	void wheel(int notches, Qt::KeyboardModifiers m = {})
	{
		const QPointF p(c->width() / 2., c->height() / 2.);
		QWheelEvent e(p, c->mapToGlobal(p), {}, { 0, notches * 120 }, Qt::NoButton, m, Qt::NoScrollPhase, false);
		QApplication::sendEvent(c, &e);
	}
	void shot(const QString& name)
	{
		QTest::qWait(30);
		QPixmap pm(w.size() * 2);
		pm.setDevicePixelRatio(2.);
		w.render(&pm);
		pm.save(dir + '/' + name + ".png");
	}
	QString list()
	{
		QString s;
		for (const auto& n : d->notes())
			s += QStringLiteral("%1-%2@%3 ").arg(n.row).arg(n.end).arg(n.col);
		return s;
	}
};

int
main(int argc, char** argv)
{
	QApplication app(argc, argv);
	QCoreApplication::setOrganizationName("res-extensa");
	QCoreApplication::setApplicationName("res-extensa-editor-test");
	QLocale::setDefault(QLocale::c());
	gPolish = qEnvironmentVariable("EDITOR_LANG", "pl") == "pl";
	QApplication::setStyle(QStyleFactory::create("Fusion"));
	QFont f = QApplication::font();
	if (QFontDatabase::families().contains("Inter"))
		f.setFamily("Inter");
	f.setPointSizeF(10);
	QApplication::setFont(f);
	app.setStyleSheet(Style::sheet());
	QSettings().clear();
	const QString song = app.arguments().value(1), dir = app.arguments().value(2);

	MainWindow w;
	w.resize(1360, 880);
	w.show();
	(void)QTest::qWaitForWindowExposed(&w);
	Driver t{ w, w.canvas(), w.document(), dir };
	t.shot("0-empty");
	CHECK("opens the chart", w.openPath(song));
	const int before = int(t.d->notes().size());
	const double realBpm = t.d->file().bpms[0].bpm, realOffset = t.d->file().offset;
	CHECK("has notes", before > 0);
	QElapsedTimer clock;
	clock.start();
	while ((!t.c->analysis() || t.c->analysis()->onsets.empty()) && clock.elapsed() < 30000)
		QTest::qWait(20);
	CHECK("music analysed, " + QString::number(clock.elapsed()) + " ms", t.c->analysis() && !t.c->analysis()->onsets.empty());
	t.c->seekRow(192 * 12);
	t.settle();
	t.shot("1-chart");

	// everything on the toolbar has its room, on small screens too
	{
		auto* bar = w.findChild<QWidget*>("bar");
		for (const int width : { 1360, 1280, 1093, 1000 })
			for (const auto tool : { Canvas::Tool::Pen, Canvas::Tool::Wave }) {
				t.c->setTool(tool);
				w.resize(width, 700);
				QTest::qWait(30);
				QString tight;
				int end = 0;
				for (int i = 0; i < bar->layout()->count(); i++) {
					auto* x = bar->layout()->itemAt(i)->widget();
					if (!x || !x->isVisible())
						continue;
					if (x->x() < end || x->width() < x->minimumSizeHint().width())
						tight += QString(" %1 at %2").arg(x->metaObject()->className()).arg(x->x());
					end = x->x() + x->width();
				}
				// the wave tool has three lists more, they may get narrow on the smallest ones
				const bool may = tool == Canvas::Tool::Wave && width < 1200;
				CHECK(QString("toolbar in %1 px%2:%3").arg(w.width()).arg(tool == Canvas::Tool::Wave ? ", waves" : "", tight), w.width() == width && end <= width && (tight.isEmpty() || may));
				if (width == 1093)
					t.shot(tool == Canvas::Tool::Wave ? "1-small-waves" : "1-small");
			}
		t.c->setTool(Canvas::Tool::Pen);
		w.resize(1360, 880);
		t.settle(100);
	}

	// the second waveform, beside the lanes
	{
		const auto lanesFrom = [&] { return t.c->pointAt(0, 0).x() - t.c->view().laneWidth / 2.; };
		const auto lanesTo = [&] { return t.c->pointAt(0, 6).x() + t.c->view().laneWidth / 2.; };
		const auto strip = [&](int i = Canvas::WaveStrip) { return t.c->stripRect(i); };
		const auto grab = [&] { return strip().center().toPoint(); };
		const QString notes = t.list();
		const QRectF r0 = strip();
		CHECK("a second waveform stands right of the lanes, the first one stays",
			  t.c->view().waveform && r0.width() >= 100. && r0.left() > lanesTo());
		const double field = lanesFrom();
		t.drag(grab(), grab() + QPoint(30, 40));
		CHECK("a drag moves it by " + QString::number(strip().left() - r0.left()),
			  std::abs(strip().left() - r0.left() - 30.) <= 1. && lanesFrom() == field);
		t.drag(grab(), grab() - QPoint(120, 0));
		CHECK("it doesn't cover the lanes", strip().left() > lanesTo() && strip().left() < r0.left() + 5.);
		t.drag(grab(), QPoint(60, 300));
		CHECK("it can go to the left of them", strip().right() < lanesFrom() - 60. && strip().left() >= 0.);
		t.shot("1-side-left");
		const QRectF r1 = strip();
		t.drag(QPoint(int(r1.left()) + 1, 300), QPoint(int(r1.left()) + 31, 300));
		CHECK("its edge changes the width by " + QString::number(strip().width() - r1.width()),
			  std::abs(strip().width() - r1.width() + 30.) <= 2. && strip().right() == r1.right());
		t.drag(grab(), QPoint(int(lanesTo()) + 70, 300));
		CHECK("and back to the right", strip().left() > lanesTo());
		CHECK("no note has changed", t.list() == notes && !t.d->canUndo());
		t.drag(grab(), QPoint(60, 300));
		{
			app.setQuitOnLastWindowClosed(false);
			w.close();
			MainWindow second;
			const auto &a = second.canvas()->view().strips[Canvas::WaveStrip], &b = t.c->view().strips[Canvas::WaveStrip];
			CHECK("its place is remembered", a.on && a.left && a.gap == b.gap && a.width == b.width);
			w.show();
			(void)QTest::qWaitForWindowExposed(&w);
		}
		t.drag(grab(), QPoint(int(lanesTo()) + 70, 300));
		t.key(Qt::Key_F8);
		CHECK("F8 hides it", strip().isEmpty() && t.c->view().waveform);
		t.shot("1-side-off");
		t.key(Qt::Key_F8);
		CHECK("and shows it again", !strip().isEmpty());
		for (const int width : { 1000, 1093, 1360 }) {
			w.resize(width, 880);
			t.settle(60);
			CHECK("everything fits in a window of " + QString::number(width) + ": lanes of " +
					QString::number(t.c->pointAt(0, 1).x() - t.c->pointAt(0, 0).x()),
				  t.c->pointAt(0, 1).x() - t.c->pointAt(0, 0).x() >= 30. && strip().left() > t.c->pointAt(0, 6).x() &&
					strip().right() < t.c->width() - 86.);
			t.shot(QStringLiteral("1-side-%1").arg(width));
		}
	}

	// the spectrogram beside the lanes, shown and hidden on its own
	{
		constexpr int kWave = Canvas::WaveStrip, kSpec = Canvas::SpectrumStrip;
		const auto strip = [&](int i) { return t.c->stripRect(i); };
		const auto grab = [&](int i) { return strip(i).center().toPoint(); };
		const auto lanesFrom = [&] { return t.c->pointAt(0, 0).x() - 20.; };
		const auto lanesTo = [&] { return t.c->pointAt(0, 6).x() + 20.; };
		QToolButton* button = nullptr;
		for (auto* b : w.findChildren<QToolButton*>())
			if (b->toolTip().contains("Shift + F7"))
				button = b;
		CHECK("there is a button for it", button && button->isVisible() && !button->isChecked() && strip(kSpec).isEmpty());
		CHECK("not counted yet", !t.c->spectrogram());
		const QRectF wave = strip(kWave);
		clock.start();
		button->click();
		while (!t.c->spectrogram() && clock.elapsed() < 20000)
			QTest::qWait(5);
		CHECK("the button shows it, both waveforms stay",
			  t.c->spectrogram() && strip(kSpec).width() >= 100. && strip(kSpec).right() < lanesFrom() && strip(kWave) == wave &&
				t.c->view().waveform && !t.c->view().spectrogram);
		t.shot("1-spectrum-beside");
		t.drag(grab(kSpec), QPoint(int(lanesTo()) + 60, 300));
		CHECK("it can stand on the side of the waveform, nearer to the lanes",
			  strip(kSpec).left() > lanesTo() && strip(kWave).left() >= strip(kSpec).right() + 8. && strip(kWave).right() < t.c->width() - 86.);
		t.shot("1-spectrum-right");
		t.drag(grab(kSpec), grab(kWave) + QPoint(40, 0));
		CHECK("or behind it", strip(kWave).left() > lanesTo() && strip(kSpec).left() >= strip(kWave).right() + 8. && strip(kSpec).right() < t.c->width() - 86.);
		t.drag(grab(kWave), QPoint(100, 300));
		t.drag(grab(kSpec), QPoint(20, 300));
		CHECK("and both on the left", strip(kSpec).left() >= 0. && strip(kWave).left() >= strip(kSpec).right() + 8. && strip(kWave).right() < lanesFrom());
		t.shot("1-spectrum-left");
		t.drag(grab(kWave), QPoint(int(lanesTo()) + 90, 300));
		w.resize(1000, 700);
		t.settle(60);
		CHECK("both fit in a small window", strip(kSpec).left() >= 0. && strip(kSpec).right() < lanesFrom() && strip(kWave).left() > lanesTo() - 10. && strip(kWave).right() < t.c->width() - 86.);
		t.shot("1-spectrum-1000");
		w.resize(1360, 880);
		t.settle(60);
		const auto* had = t.c->spectrogram();
		t.key(Qt::Key_F7, Qt::ShiftModifier);
		CHECK("Shift + F7 hides it", strip(kSpec).isEmpty() && !button->isChecked() && !strip(kWave).isEmpty() && t.c->view().waveform);
		button->click();
		CHECK("and it comes back without counting again", !strip(kSpec).isEmpty() && t.c->spectrogram() == had);
		{
			MainWindow second;
			CHECK("remembered", second.canvas()->view().strips[kSpec].on);
		}
		button->click();
		CHECK("the button hides it", strip(kSpec).isEmpty());
		CHECK("opens the song once more", w.openPath(song) && !t.c->spectrogram());
		while ((!t.c->analysis() || t.c->analysis()->onsets.empty()) && clock.elapsed() < 30000)
			QTest::qWait(20);
		t.c->seekRow(192 * 12);
		t.settle();
	}

	// the spectrogram and the waveform take turns
	{
		auto frames = [&](const QString& what) {
			QPixmap pm(t.c->size() * 2);
			pm.setDevicePixelRatio(2.);
			double most = 0.;
			for (const double zoom : { 80., 520., 2000. }) {
				t.c->setZoom(zoom);
				QElapsedTimer e;
				e.start();
				for (int k = 0; k < 20; k++)
					t.c->render(&pm);
				most = std::max(most, double(e.nsecsElapsed()) / 20e6);
			}
			t.c->setZoom(520.);
			out << "      a frame with the " << what << ' ' << pm.width() << 'x' << pm.height() << ": " << most << " ms\n";
			return most;
		};
		frames("waveform");
		CHECK("the spectrogram waits until it is wanted", !t.c->spectrogram() && t.c->view().waveform);
		clock.start();
		t.key(Qt::Key_F7);
		while (!t.c->spectrogram() && clock.elapsed() < 20000)
			QTest::qWait(5);
		CHECK("F7 shows it, " + QString::number(clock.elapsed()) + " ms", t.c->spectrogram() && t.c->view().spectrogram && !t.c->view().waveform);
		CHECK("fast enough to scroll", frames("spectrogram") < 12.);
		const QList<std::pair<double, QString>> zooms{ { 520., "1-spectrogram" }, { 90., "1-spectrogram-far" }, { 1800., "1-spectrogram-near" } };
		for (const auto& [zoom, name] : zooms) {
			t.c->setZoom(zoom);
			t.settle(100);
			t.shot(name);
		}
		t.c->setZoom(520.);
		const auto* had = t.c->spectrogram();
		t.key(Qt::Key_F7);
		CHECK("F7 brings the waveform back", t.c->view().waveform && !t.c->view().spectrogram);
		t.key(Qt::Key_F7);
		CHECK("and the spectrogram without counting again", t.c->view().spectrogram && t.c->spectrogram() == had);
		CHECK("opens the song again", w.openPath(song));
		CHECK("the old picture is gone", !t.c->spectrogram());
		clock.start();
		while ((!t.c->spectrogram() || !t.c->analysis() || t.c->analysis()->onsets.empty()) && clock.elapsed() < 20000)
			QTest::qWait(5);
		CHECK("the new one comes by itself", t.c->spectrogram());
		MainWindow second;
		CHECK("remembered for the next start", second.canvas()->view().spectrogram && !second.canvas()->view().waveform);
		t.key(Qt::Key_F7);
	}

	// an empty chart to draw in
	Chart c;
	t.d->addChart(c);
	t.c->seekRow(192 * 8);
	t.settle();
	const int B = 192 * 8; // row at the playhead
	t.click(t.at(B + 48, 2));
	CHECK("click puts a note: " + t.list(), t.d->find(B + 48, 2) >= 0 && t.d->notes().size() == 1);
	t.click(t.at(B + 60, 4) + QPoint(0, 3));
	CHECK("snaps to the nearest 16th: " + t.list(), t.d->find(B + 60, 4) >= 0);
	t.drag(t.at(B + 48, 0), t.at(B + 144, 0));
	int i = t.d->find(B + 48, 0);
	CHECK("drag draws a hold: " + t.list(), i >= 0 && t.d->notes()[i].isLong() && t.d->notes()[i].end == B + 144);
	t.drag(t.at(B + 144, 0), t.at(B + 192, 0));
	i = t.d->find(B + 48, 0);
	CHECK("its end can be pulled: " + t.list(), i >= 0 && t.d->notes()[i].end == B + 192);
	t.drag(t.at(B + 48, 2), t.at(B + 96, 3));
	CHECK("drag moves a note: " + t.list(), t.d->find(B + 96, 3) >= 0 && t.d->find(B + 48, 2) < 0 && t.d->notes().size() == 3);
	CHECK("and leaves it selected", t.d->selection().size() == 1);
	t.drag(t.at(B + 96, 3), t.at(B + 144, 5), Qt::LeftButton, Qt::ControlModifier);
	CHECK("Ctrl + drag copies: " + t.list(), t.d->find(B + 96, 3) >= 0 && t.d->find(B + 144, 5) >= 0);
	t.shot("2-pen");
	t.d->undo();
	CHECK("undo takes the copy back", t.d->find(B + 144, 5) < 0 && t.d->notes().size() == 3);
	t.d->redo();
	CHECK("redo", t.d->find(B + 144, 5) >= 0);
	t.click(t.at(B + 144, 5), Qt::RightButton);
	CHECK("right click erases: " + t.list(), t.d->find(B + 144, 5) < 0 && t.d->notes().size() == 3);
	t.click(t.at(B + 120, 0), Qt::RightButton);
	CHECK("right click on a hold's body erases it", t.d->find(B + 48, 0) < 0);
	// box
	t.drag(t.at(B + 20, 2) , t.at(B + 180, 6), Qt::LeftButton, Qt::ShiftModifier);
	CHECK("Shift + box selects both notes", t.d->selection().size() == 2);
	t.key(Qt::Key_Delete);
	CHECK("Delete", t.d->notes().isEmpty());
	// brush: a staircase in one stroke
	t.key(Qt::Key_W);
	CHECK("W picks the brush", t.c->tool() == Canvas::Tool::Brush);
	t.drag(t.at(B, 0), t.at(B + 72, 6), Qt::LeftButton, {}, 9);
	QString want;
	bool stair = t.d->notes().size() == 7;
	for (int k = 0; k < 7; k++)
		stair = stair && t.d->find(B + 12 * k, k) >= 0;
	CHECK("brush draws a staircase: " + t.list(), stair);
	t.drag(t.at(B + 96, 1), t.at(B + 96, 4));
	CHECK("sideways it draws a chord", t.d->find(B + 96, 1) >= 0 && t.d->find(B + 96, 2) >= 0 && t.d->find(B + 96, 3) >= 0 && t.d->find(B + 96, 4) >= 0);
	t.d->undo();
	CHECK("one stroke is one undo step", t.d->notes().size() == 7);
	t.shot("3-brush");
	// copy and paste through the keyboard
	t.key(Qt::Key_A, Qt::ControlModifier);
	t.key(Qt::Key_C, Qt::ControlModifier);
	t.c->seekRow(B + 192);
	t.settle();
	t.key(Qt::Key_V, Qt::ControlModifier);
	CHECK("paste at the playhead: " + QString::number(t.d->notes().size()), t.d->notes().size() == 14 && t.d->find(B + 192, 0) >= 0);
	t.key(Qt::Key_Y);
	CHECK("Y mirrors the pasted notes", t.d->find(B + 192, 6) >= 0 && t.d->find(B + 192 + 72, 0) >= 0);
	t.key(Qt::Key_Q);
	// keyboard: tap on a lane, hold by scrolling
	t.c->seekRow(B + 384);
	t.settle();
	t.key(Qt::Key_3);
	CHECK("3 puts a note in lane 3", t.d->find(B + 384, 2) >= 0);
	QTest::keyPress(t.c, Qt::Key_5);
	t.wheel(4);
	QTest::keyRelease(t.c, Qt::Key_5);
	i = t.d->find(B + 384, 4);
	CHECK("held 5 while scrolling makes a hold: " + (i >= 0 ? QString::number(t.d->notes()[i].end - B - 384) : "none"), i >= 0 && t.d->notes()[i].end == B + 384 + 48);
	// full LN: notes are held until the next one in their lane
	{
		const int kept = t.d->chartIndex();
		Chart f;
		t.d->addChart(f);
		const int F = 192 * 9;
		t.c->seekRow(F);
		t.settle();
		for (int k = 0; k < 4; k++)
			t.click(t.at(F + 48 * k, 1));
		t.click(t.at(F + 24, 5));
		t.click(t.at(F + 36, 5));
		t.click(t.at(F + 96, 3));
		t.click(t.at(F + 120, 0));
		t.d->select({ NoteKey(F, 1), NoteKey(F + 48, 1), NoteKey(F + 96, 1), NoteKey(F + 144, 1), NoteKey(F + 24, 5), NoteKey(F + 36, 5), NoteKey(F + 96, 3) });
		t.key(Qt::Key_H, Qt::ShiftModifier);
		auto end = [&](int row, int col) {
			const int i = t.d->find(row, col);
			return i < 0 ? -1 : t.d->notes()[i].end - F;
		};
		CHECK("Shift + H: held until a 16th before the next: " + t.list(), end(F, 1) == 36 && end(F + 48, 1) == 84 && end(F + 96, 1) == 132);
		CHECK("a 16th apart: half of the way", end(F + 24, 5) == 30);
		CHECK("nothing after it: to the end of the measure", end(F + 144, 1) == 180 && end(F + 36, 5) == 180 && end(F + 96, 3) == 180);
		CHECK("not selected: left alone", end(F + 120, 0) == 120);
		CHECK("still selected", t.d->selection().size() == 7);
		t.shot("3a-full-ln");
		t.d->undo();
		CHECK("one undo step", end(F, 1) == 0 && end(F + 96, 3) == 96);
		t.d->removeChart(t.d->chartIndex());

		// waves. The numbers are those of Fire Storm (76), measures 14 and 15,
		// without the chords in between: row, end, lane
		const int fire[][3] = { { 0, 3, 6 }, { 2, 7, 5 }, { 5, 13, 4 }, { 8, 19, 3 }, { 11, 26, 2 }, { 17, 35, 1 }, { 25, 72, 0 }, { 64, 78, 1 }, { 70, 82, 2 }, { 76, 85, 3 }, { 81, 87, 4 }, { 86, 90, 5 }, { 88, 92, 6 } };
		Chart g;
		t.d->addChart(g);
		t.c->seekRow(F);
		t.settle();
		t.key(Qt::Key_A);
		CHECK("A picks the wave tool", t.c->tool() == Canvas::Tool::Wave);
		t.click(t.at(F, 6));
		bool same = t.d->notes().size() == 13;
		for (const auto& x : fire)
			same = same && end(F + x[0], x[2]) == x[1];
		CHECK("a click on the right draws one wave of Fire Storm", same);
		t.d->undo();
		const int zoom = int(t.c->zoom());
		t.c->setZoom(330);
		t.settle(60);
		t.drag(t.at(F, 6), t.at(F + 384, 6));
		same = t.d->notes().size() == 13 * 4;
		for (int w = 0; w < 4; w++)
			for (const auto& x : fire)
				same = same && end(F + 96 * w + x[0], w % 2 ? 6 - x[2] : x[2]) == 96 * w + x[1];
		CHECK("a drag over two measures draws four, turned in turn: " + QString::number(t.d->notes().size()), same);
		CHECK("they are selected", t.d->selection().size() == 13 * 4);
		t.shot("3b-wave");
		t.d->undo();
		CHECK("one undo step", t.d->notes().isEmpty());
		t.drag(t.at(F, 1), t.at(F + 96, 4));
		int lo = 9, hi = 0;
		for (const auto& n : t.d->notes()) {
			lo = std::min(lo, int(n.col));
			hi = std::max(hi, int(n.col));
		}
		CHECK("across some lanes it keeps to those", lo == 1 && hi == 4 && t.d->notes().first().col == 1);
		t.d->undo();
		// picked in the bar, the way a person does it
		for (auto* b : w.findChildren<QComboBox*>()) {
			const int i = b->findData(int(WaveStyle::Sweep));
			if (b->isVisible() && b->itemText(i).startsWith("/ ")) {
				b->setCurrentIndex(i);
				emit b->activated(i);
				break;
			}
		}
		int shown = 0;
		for (auto* b : w.findChildren<QComboBox*>())
			shown += b->isVisible() && b->window() == &w && b->mapTo(&w, QPoint()).y() < 80;
		CHECK("the bar picks the single wave and hides the length", t.c->waveStyle().shape == WaveStyle::Sweep && shown == 4);
		t.shot("3f-bar");
		// the single sweep of measure 27, stretched with the mouse
		const int one[][3] = { { 0, 3, 6 }, { 2, 6, 5 }, { 4, 10, 4 }, { 5, 13, 3 }, { 7, 17, 2 }, { 8, 24, 1 }, { 10, 32, 0 } };
		t.c->setWaveStyle({ WaveStyle::Sweep, 96, 1 });
		t.c->setZoom(900);
		t.settle(60);
		t.click(t.at(F, 6));
		same = t.d->notes().size() == 7;
		for (const auto& x : one)
			same = same && end(F + x[0], x[2]) == x[1];
		CHECK("a click draws the single wave of measure 27: " + t.list(), same);
		t.shot("3c-single");
		t.d->undo();
		auto top = [&] {
			int e = 0;
			for (const auto& n : t.d->notes())
				e = std::max(e, n.end - F);
			return e;
		};
		// one press, up and then down past where it began
		const QPoint p0 = t.at(F, 6), up = t.at(F + 32, 6), down = t.at(F, 6) + (t.at(F, 6) - t.at(F + 16, 6));
		t.press(p0);
		t.move(p0);
		const int size0 = top();
		QVector<int> sizes;
		for (int k = 1; k <= 8; k++) {
			t.move(p0 + (up - p0) * k / 8);
			sizes << top();
		}
		const int size1 = top(), head1 = t.d->notes().last().row - F;
		t.shot("3d-single-long");
		const bool grows = std::is_sorted(sizes.begin(), sizes.end());
		sizes.clear();
		for (int k = 1; k <= 12; k++) {
			t.move(up + (down - up) * k / 12);
			sizes << top();
		}
		const int size2 = top();
		CHECK(QString("held: %1 rows, up %2, down %3").arg(size0).arg(size1).arg(size2),
			  size0 == 32 && std::abs(size1 - 64) <= 1 && std::abs(size2 - 16) <= 1 && grows && std::is_sorted(sizes.rbegin(), sizes.rend()));
		CHECK("its steps grow with it", std::abs(head1 - 20) <= 1 && t.d->notes().size() == 7);
		t.shot("3e-single-short");
		t.move(up);
		QTest::mouseRelease(t.c, Qt::LeftButton, {}, up);
		t.d->undo();
		CHECK("one undo step", t.d->notes().isEmpty());
		t.click(t.at(F, 0));
		CHECK("the next click makes the same size, from the left", std::abs(top() - 64) <= 1 && t.d->find(F, 0) >= 0);
		t.d->undo();
		t.c->setWaveStyle({});
		t.c->setWaveStyle({ WaveStyle::Sweep, 96, 1 });
		t.press(p0);
		t.move(up, Qt::LeftButton, Qt::ShiftModifier);
		CHECK("Shift stretches the holds only: " + t.list(), std::abs(top() - 64) <= 1 && t.d->notes().last().row == F + 10);
		QTest::mouseRelease(t.c, Qt::LeftButton, Qt::ShiftModifier, up);
		t.d->undo();
		// far down: still a wave
		t.press(p0);
		t.move(p0 + (down - p0) * 5);
		int thin = 0;
		for (const auto& n : t.d->notes())
			thin += n.isLong() && n.end - n.row >= 2;
		CHECK("it can't be squeezed to nothing: " + t.list(), thin == 7 && t.d->notes().size() == 7);
		QTest::mouseRelease(t.c, Qt::LeftButton, {}, p0 + (down - p0) * 5);
		t.d->undo();
		t.c->setZoom(330);
		t.settle(60);
		// every shape and size: no overlaps, no zero lengths, nothing outside
		int shapes = 0, wrong = 0;
		for (const char* type : { "kb7-single", "kb7-nine", "kb7-double10", "kb7-double14" }) {
			Chart m;
			m.stepsType = type;
			m.cols = FindStyle(type)->cols;
			t.d->addChart(m);
			for (int shape = 0; shape < 4; shape++)
				for (int rows : { 48, 96, 192, 384, 0 })
					for (int fill = 0; fill < 4; fill++) {
						t.c->setWaveStyle({});
						t.c->setWaveStyle({ WaveStyle::Shape(shape), rows, fill });
						t.drag(t.at(F, m.cols - 2), t.at(F + 384, m.cols - 2), Qt::LeftButton, {}, 3);
						shapes++;
						QVector<int> busy(m.cols, -1);
						const auto v = t.d->notes();
						bool bad = v.size() < (m.cols == 10 ? 5 : 7);
						for (const auto& n : v) {
							bad = bad || n.row <= busy[n.col] || n.row < F || n.end > F + 384 + (shape == 3 ? 33 : 0) || !n.isLong() || n.end <= n.row;
							busy[n.col] = n.end;
						}
						Simfile back;
						QString why;
						QStringList notes;
						bad = bad || !back.parse(t.d->file().toBytes(false), false, why, notes) || back.charts[t.d->chartIndex()].notes != v;
						if (bad)
							out << "      " << type << ' ' << shape << ' ' << rows << ' ' << fill << ": " << t.list().left(300) << '\n';
						wrong += bad;
						if (rows == 96 && m.cols != 9 && (fill == 1 || (m.cols == 7 && shape == 2)))
							t.shot(QString("wave-%1-%2-%3").arg(type).arg(shape).arg(fill));
						if (m.cols == 7 && rows == 96 && shape == 0)
							t.shot(QString("wave-fill-%1").arg(fill));
						t.d->undo();
					}
			t.d->removeChart(t.d->chartIndex());
		}
		CHECK(QString("%1 kinds of waves are clean and saved right, %2 are not").arg(shapes - wrong).arg(wrong), wrong == 0);
		t.c->setWaveStyle({});
		t.c->setZoom(zoom);
		t.key(Qt::Key_Q);
		t.d->removeChart(t.d->chartIndex());
		t.d->setChartIndex(kept);
	}
	// wheel and snap
	t.c->seekRow(B);
	t.settle();
	t.wheel(1);
	CHECK("wheel moves by a 16th", t.c->cursorRow() == B + 12);
	t.wheel(1, Qt::ShiftModifier);
	CHECK("Shift + wheel changes the snap", t.c->snap() == 24);
	t.wheel(-1, Qt::ShiftModifier);
	// region by dragging over the measure numbers
	const QPoint g = t.at(B, 0) - QPoint(60, 0), g2 = t.at(B + 96, 0) - QPoint(60, 0);
	t.drag(g, g2);
	CHECK("dragging the measure numbers marks a part", t.d->regionFrom() == B && t.d->regionTo() == B + 96);
	t.d->setRegion(0, 0);

	// playback: the clock runs at the right speed and drawing on the fly works
	t.c->seekRow(B);
	t.settle();
	const double p0 = t.c->now();
	t.key(Qt::Key_Space);
	CHECK("space plays", t.c->isPlaying());
	clock.restart();
	double worst = 0., prev = t.c->now();
	while (clock.elapsed() < 1500) {
		QTest::qWait(4);
		const double now = t.c->now();
		worst = std::max(worst, now - prev);
		prev = now;
	}
	const double ran = t.c->now() - p0, real = clock.elapsed() / 1000.;
	CHECK(QString("position follows the clock: %1 s in %2 s, biggest step %3 ms").arg(ran).arg(real).arg(worst * 1000., 0, 'f', 1), std::abs(ran - real) < 0.06 && worst < 0.05);
	t.shot("4-playing");
	const int n0 = int(t.d->notes().size());
	auto longs = [&] { return std::count_if(t.d->notes().begin(), t.d->notes().end(), [](const Note& n) { return n.isLong(); }); };
	const auto longs0 = longs();
	const QPoint spot = t.at(t.c->cursorRow() + 96, 3);
	t.click(spot);
	CHECK("a quick click while playing is a tap: " + t.list(), int(t.d->notes().size()) == n0 + 1 && longs() == longs0);
	t.key(Qt::Key_Space);
	CHECK("space pauses", !t.c->isPlaying());

	// BPM: forget the tempo, find it again
	out << "real tempo " << realBpm << " offset " << realOffset << '\n';
	Simfile blank = Simfile::createNew("t", "a", t.d->file().tag("MUSIC"));
	const QString old = t.d->path();
	t.d->open(blank, old, false);
	w.sync()->findBpm();
	t.shot("5-bpm");
	CHECK("finds a tempo", !w.sync()->results().empty());
	for (const auto& r : w.sync()->results())
		out << "      " << r.bpm << "  " << r.fitness << '\n';
	w.sync()->applyResult(0);
	const double bpm = t.d->file().bpms[0].bpm;
	const double off = std::remainder(-t.d->file().offset + realOffset, 60. / bpm);
	CHECK(QString("sets %1 BPM, beat off by %2 ms").arg(bpm).arg(off * 1000., 0, 'f', 1), (std::abs(bpm - realBpm) < 0.01 || std::abs(bpm * 2 - realBpm) < 0.01 || std::abs(bpm - 2 * realBpm) < 0.01) && std::abs(off) < 0.012);
	// grid tool: slide the grid
	t.c->seekRow(192 * 4);
	t.settle();
	t.key(Qt::Key_S);
	const double off0 = t.d->file().offset;
	t.drag(t.at(192 * 4, 3), t.at(192 * 4, 3) - QPoint(0, 26), Qt::LeftButton, Qt::AltModifier);
	CHECK(QString("grid tool moves the offset by %1 ms").arg((off0 - t.d->file().offset) * 1000., 0, 'f', 1), std::abs((off0 - t.d->file().offset) - 26. / t.c->zoom()) < 0.003);
	t.d->undo();
	t.c->seekRow(192 * 4);
	t.settle();
	const double t4 = t.d->timing().timeAt(192 * 4);
	t.drag(t.at(192 * 4, 3), t.at(192 * 4, 3) - QPoint(0, 26), Qt::RightButton, Qt::AltModifier);
	CHECK(QString("right button stretches the tempo to %1").arg(t.d->file().bpms[0].bpm), std::abs(t.d->timing().timeAt(192 * 4) - t4 - 26. / t.c->zoom()) < 0.004 && t.d->file().offset == off0);
	t.shot("6-grid");
	t.d->undo();
	// notes stay with the music when the grid moves
	t.key(Qt::Key_Q);
	t.click(t.at(192 * 4 + 48, 3));
	const double nt = t.d->timing().timeAt(t.d->notes()[0].row);
	t.d->shiftGrid(24);
	CHECK("half a beat: the note stays in time", std::abs(t.d->timing().timeAt(t.d->notes()[0].row) - nt) < 1e-6);
	t.d->shiftGrid(-240);
	CHECK("backwards too", std::abs(t.d->timing().timeAt(t.d->notes()[0].row) - nt) < 1e-6);
	t.d->scaleTempo(2.);
	CHECK("x2: the note stays in time", std::abs(t.d->timing().timeAt(t.d->notes()[0].row) - nt) < 1e-6);

	// save and load again
	const QString copy = dir + "/saved.sm";
	t.d->setPath(copy);
	CHECK("saves", w.save() && !t.d->isDirty());
	Simfile again;
	QString err;
	QStringList warn;
	CHECK("the saved file loads the same", again.load(copy, err, warn) && again.charts[0].notes == t.d->notes() && std::abs(again.offset - t.d->file().offset) < 1e-6);
	w.showPage(1);
	t.shot("7-tempo");
	w.showPage(2);
	t.shot("8-song");
	w.showPage(3);
	t.settle(200);
	t.shot("9-charts");
	{
		NewSongDialog dlg(QFileInfo(song).absolutePath() + '/' + t.d->file().tag("MUSIC"), &w);
		dlg.show();
		QTest::qWait(50);
		dlg.grab().save(dir + "/10-new.png");
	}
	out << (gBad ? "FAILED " : "all good ") << gBad << '\n';
	out.flush();
	t.d->markSaved();
	return gBad != 0;
}
