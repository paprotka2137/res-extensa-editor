// o2_gui_test game/ outdir : O2Jam charts in the window, the way a person uses
// them. `game` is a scratch folder with Songs and Themes; Songs/O2 has the
// songs named below, Songs/Mine/src/src.sm is a 7K chart with an offset, stops
// and tempo changes.
#include "i18n.h"
#include "mainwindow.h"
#include "newsong.h"
#include "o2dialog.h"
#include "o2jam.h"
#include "style.h"
#include <QApplication>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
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
static QStringList gBoxes; // messages that came up

static void
settle(int ms = 60)
{
	QTest::qWait(ms);
}
static bool
ready()
{
	QElapsedTimer t;
	t.start();
	while (t.elapsed() < 60000 && !(w->songReady() && !c->analysis()->onsets.empty()))
		QTest::qWait(30);
	return w->songReady();
}
static QByteArray
hash(const QString& path)
{
	QFile f(path);
	return f.open(QIODevice::ReadOnly) ? QCryptographicHash::hash(f.readAll(), QCryptographicHash::Md5) : QByteArray();
}
// what is heard, by time
static QStringList
heard(const O2Source& s, int slot, double from = 0.)
{
	QStringList l;
	for (const auto& x : s.sounds[slot])
		if (s.plays(x))
			l << QString("%1 %2").arg(std::lround((x.time - from) * 2000.), 9).arg(x.key);
	l.sort();
	return l;
}
static void
click(double row, int col)
{
	const QPoint p = c->pointAt(row, col).toPoint();
	QMouseEvent m(QEvent::MouseMove, QPointF(p), c->mapToGlobal(QPointF(p)), Qt::NoButton, Qt::NoButton, {});
	QApplication::sendEvent(c, &m);
	QTest::mousePress(c, Qt::LeftButton, {}, p);
	QTest::mouseRelease(c, Qt::LeftButton, {}, p);
	settle(20);
}

int
main(int argc, char** argv)
{
	QApplication app(argc, argv);
	app.setOrganizationName("ResExtensa");
	app.setApplicationName("editor-o2-test");
	QLocale::setDefault(QLocale::c());
	QSettings().clear();
	gPolish = false;
	const QString game = QDir(app.arguments().value(1)).absolutePath(), shots = app.arguments().value(2);
	SaveSongsDir(game + "/Songs");
	app.setStyle(QStyleFactory::create("Fusion"));
	app.setStyleSheet(Style::sheet());
	MainWindow win;
	w = &win;
	c = win.canvas();
	d = win.document();
	win.resize(1360, 880);
	win.show();
	// closes every message and remembers what it said; picks `answer` in lists
	QString answer;
	QTimer boxes;
	boxes.setInterval(50);
	QObject::connect(&boxes, &QTimer::timeout, [&] {
		auto* m = QApplication::activeModalWidget();
		if (auto* b = qobject_cast<QMessageBox*>(m)) {
			gBoxes << b->text();
			b->done(QMessageBox::Yes);
		} else if (auto* i = qobject_cast<QInputDialog*>(m)) {
			gBoxes << i->comboBoxItems().join(" | ");
			i->grab().save(shots + "/pick.png");
			if (!answer.isEmpty())
				i->setTextValue(answer);
			i->accept();
		}
	});
	boxes.start();
	const QString o2 = game + "/Songs/O2/";

	// ---- one backing track
	{
		const QString p = o2 + "o2ma1515/o2ma1515.ojn";
		check("Fire Storm opens", win.openPath(p) && d->file().tag("TITLE").contains("Fire", Qt::CaseInsensitive));
		check("its music plays", ready());
		check("level " + QString::number(d->chart().meter) + ", notes " + QString::number(d->notes().size()),
			  d->chart().meter == 76 && d->notes().size() > 1000);
		w->showPage(3);
		c->seekRow(14 * 192);
		settle(900);
		w->grab().save(shots + "/1-fire.png");
		w->showPage(2);
		settle(100);
		w->grab().save(shots + "/1-song.png");
		const auto was = d->file();
		const auto bank = hash(o2 + "o2ma1515/o2ma1515.ojm");
		c->setZoom(330);
		c->seekRow(192);
		settle(400);
		const int before = int(d->notes().size());
		click(192, 0);
		click(192 + 48, 3);
		check("two notes put down", d->notes().size() == before + 2);
		check("saved", win.save() && !d->isDirty() && gBoxes.isEmpty());
		check("the .ojm is untouched", hash(o2 + "o2ma1515/o2ma1515.ojm") == bank);
		const auto now = d->notes();
		check("opens again", win.openPath(p));
		bool same = now.size() == d->notes().size();
		for (int i = 0; same && i < now.size(); i++)
			same = now[i].row == d->notes()[i].row && now[i].end == d->notes()[i].end && now[i].col == d->notes()[i].col;
		check("with the same notes", same);
		check("the song sounds the same", heard(*d->file().o2, 2) == heard(*was.o2, 2));
		check("tempo and details are the same", d->file().bpms == was.bpms && d->file().tags == was.tags);
		QString ext;
		QString ext2;
		const auto pic = O2Cover(*was.o2, ext);
		check(QString("the picture is still in it: %1 bytes %2").arg(pic.size()).arg(ext), O2Cover(*d->file().o2, ext2) == pic);
		check("a backup of the old file", !QDir(DataDir("backups")).entryList({ "o2ma1515*.ojn" }).isEmpty());
	}

	// ---- keysounds
	{
		const QString p = o2 + "o2ma655/o2ma655.ojn";
		check("a song with keysounds opens", win.openPath(p) && ready());
		check("three charts: " + QString::number(d->file().charts.size()), d->file().charts.size() == 3);
		const auto was = d->file();
		const int hard = d->chartIndex();
		check("the hardest one is on screen", d->chart().difficulty == "Hard");
		// one note to another lane, one away, one new, everything else as it was
		const auto n = d->notes();
		QSet<qint64> gone{ NoteKey(n[10]) };
		d->begin("test");
		d->removeKeys(gone);
		d->removeKeys({ NoteKey(n[40]) });
		d->commit();
		d->select({ NoteKey(n[20]), NoteKey(n[21]), NoteKey(n[22]) });
		d->shiftSelection(12, 0);
		d->select({ NoteKey(n[60]) });
		d->mirrorSelection(true, false);
		w->showPage(3);
		c->seekRow(n[20].row);
		settle(900);
		w->grab().save(shots + "/2-keysounds.png");
		const auto now = d->notes();
		check("saved: " + gBoxes.join(" / "), win.save() && gBoxes.isEmpty());
		check("opens again", win.openPath(p) && d->chartIndex() == hard);
		bool same = now.size() == d->notes().size();
		for (int i = 0; same && i < now.size(); i++)
			same = now[i].row == d->notes()[i].row && now[i].end == d->notes()[i].end && now[i].col == d->notes()[i].col;
		check("with the same notes", same);
		for (int s = 0; s < 3; s++)
			check(QString("%1 sounds the same: %2 sounds").arg(O2SlotName(s)).arg(heard(*was.o2, s).size()),
				  heard(*d->file().o2, s) == heard(*was.o2, s));
		// as .sm: everything mixed into one file
		const auto slot2 = heard(*d->file().o2, 2);
		const auto rows = d->notes();
		AudioData mix;
		std::string why;
		check("mixed", MixO2(*d->file().o2, mix, why));
		check("saved as .sm: " + gBoxes.join(" / "), win.leaveOjn(game + "/Songs/Mine/keys.sm") && gBoxes.isEmpty());
		check("in a folder of its own: " + d->path(), d->path() == game + "/Songs/Mine/keys/keys.sm");
		check("music and picture are there",
			  QFile::exists(game + "/Songs/Mine/keys/keys.ogg") && QFile::exists(game + "/Songs/Mine/keys/" + d->file().tag("BACKGROUND")));
		AudioData ogg;
		check("the .ogg is as long as the mix", LoadAudioFile((game + "/Songs/Mine/keys/keys.ogg").toStdString(), ogg, why) && ogg.frames() == mix.frames());
		check("same notes, now without keysounds", d->notes().size() == rows.size() && d->notes()[5].key == -1 && !d->file().o2);
		check("its music plays", ready());
		QFile f(d->path());
		(void)f.open(QIODevice::ReadOnly);
		check("a plain .sm", f.readAll().contains("#NOTES:"));
	}

	// ---- charts with different tempos in one file
	{
		const QString p = o2 + "o2ma1182/o2ma1182.ojn";
		gBoxes.clear();
		check("a file with two tempos opens", win.openPath(p) && ready());
		check("it asks which one: " + gBoxes.join(" / "), gBoxes.size() == 1);
		QVector<O2Group> g;
		Simfile other;
		QString error;
		ReadOjn(p, {}, 0, other, g, error);
		const int first = g[0].slotBits, second = g[1].slotBits;
		answer = g[1].name;
		check("the second one opens", win.openPath(p) && d->file().o2->slotBits == second);
		answer.clear();
		c->setZoom(330);
		c->seekRow(192);
		settle(400);
		const int before = int(d->notes().size());
		click(192, 1);
		const bool put = d->notes().size() != before;
		gBoxes.clear();
		check("saved", put && win.save() && gBoxes.isEmpty());
		Simfile again;
		ReadOjn(p, {}, first, again, g, error);
		check("the first one stayed as it was", again.charts.size() == other.charts.size() && again.charts[0].notes == other.charts[0].notes &&
												   again.bpms == other.bpms);
	}

	// ---- an .ojn can't hold everything
	{
		win.openPath(o2 + "o2ma1515/o2ma1515.ojn");
		Chart k;
		k.stepsType = "kb7-nine";
		k.cols = 9;
		gBoxes.clear();
		d->addChart(k);
		check("a 9K chart is refused", !win.save() && gBoxes.size() == 1);
		out << "      " << gBoxes.value(0).section('\n', -1) << '\n';
		d->undo();
		Chart twin = d->chart();
		twin.slotBits = 0;
		gBoxes.clear();
		d->addChart(twin);
		check("two charts for one place are refused", !win.save() && gBoxes.size() == 1);
		out << "      " << gBoxes.value(0).section('\n', -1) << '\n';
		d->begin("test");
		d->edit(Document::InfoChanged).charts[d->chartIndex()].difficulty = "Easy";
		d->commit();
		gBoxes.clear();
		check("with another difficulty it goes in", win.save() && gBoxes.isEmpty());
		check("two charts now", win.openPath(o2 + "o2ma1515/o2ma1515.ojn") && d->file().charts.size() <= 2);
	}

	// ---- export of an .sm: music before the first beat, then after it
	int number = 10001;
	for (const char* name : { "src", "late" }) {
		const QString want = game + QString("/Songs/Mine/o2ma%1.ojn").arg(number++);
		gBoxes.clear();
		check(QString("%1.sm opens").arg(name), win.openPath(game + QString("/Songs/Mine/%1/%1.sm").arg(name)) && ready());
		const auto sm = d->file();
		const Timing t(sm);
		QString made;
		QTimer::singleShot(200, [&] {
			auto* x = qobject_cast<O2ExportDialog*>(QApplication::activeModalWidget());
			if (!x)
				return;
			x->grab().save(shots + "/3-export.png");
			made = x->path();
			for (auto* b : x->findChildren<QPushButton*>())
				if (b->objectName() == "accent")
					b->click();
		});
		win.exportOjn();
		check("exported to " + made + ' ' + gBoxes.join(" / "), QFile::exists(made) && gBoxes.isEmpty());
		check("into the pack", made == want);
		Simfile e;
		QVector<O2Group> g;
		QString error;
		check("it reads back " + error, ReadOjn(made, {}, 0, e, g, error) && e.o2->song == 1000);
		out << "      music starts at " << e.o2->songAt << " s, tempo changes " << e.bpms.size() << ", was " << sm.bpms.size() << ", offset "
			<< sm.offset << ", stops " << sm.stops.size() << '\n';
		const Timing u(e);
		const auto &a = d->chart().notes, &b = e.charts.last().notes;
		double worst = 0.;
		int k = 0, skipped = 0;
		for (const auto& n : a) {
			if (n.type == NoteType::Mine || n.type == NoteType::Fake) {
				skipped++;
				continue;
			}
			if (k >= b.size())
				break;
			worst = std::max(worst, std::abs(u.timeAt(b[k].row) - e.o2->songAt - t.timeAt(n.row)));
			worst = std::max(worst, std::abs(u.timeAt(b[k].end) - e.o2->songAt - t.timeAt(n.end)));
			if (b[k].col != n.col || b[k].isLong() != n.isLong())
				worst = 1e9;
			k++;
		}
		check(QString("%1 notes at the same time in the music, at most %2 ms off (%3 mines left out)").arg(k).arg(worst * 1000.).arg(skipped),
			  k == b.size() && worst < 2e-4);
		AudioData before, after;
		std::string why;
		LoadAudioFile(MusicFile(sm, d->path()).toStdString(), before, why);
		MixO2(*e.o2, after, why);
		const auto shift = std::llround(e.o2->songAt * after.rate);
		int best = 99;
		double least = 1e9;
		for (int off = -3; off <= 3; off++) {
			double diff = 0., power = 0.;
			for (size_t i = 200000; i < 600000 && i < before.frames(); i++) {
				const double x = before.pcm[i * 2], y = after.pcm[(i + size_t(shift + off)) * 2];
				diff += (x - y) * (x - y);
				power += x * x;
			}
			if (diff / power < least) {
				least = diff / power;
				best = off;
			}
		}
		check(QString("the music is the same to the sample: %1 off, difference %2 dB").arg(best).arg(10. * std::log10(least + 1e-12)), best == 0 && least < 0.05);
		check("same details: " + e.tag("TITLE") + " / " + e.tag("ARTIST"),
			  e.tag("TITLE") == sm.tag("TITLE") + ' ' + sm.tag("SUBTITLE") && e.tag("ARTIST") == sm.tag("ARTIST"));
		QString ext;
		const QImage pic = QImage::fromData(O2Cover(*e.o2, ext));
		check(QString("the picture went along: %1x%2").arg(pic.width()).arg(pic.height()), pic.size() == QSize(800, 600));
		QTimer::singleShot(200, [&] {
			auto* x = qobject_cast<O2ExportDialog*>(QApplication::activeModalWidget());
			if (!x)
				return;
			made = x->path();
			x->reject();
		});
		win.exportOjn();
		check("the next export goes to the same place", made == want);
		check("the .sm is still what is open", d->path().endsWith(".sm") && !d->isDirty());
	}

	// ---- unsaved work comes back
	{
		const QString p = o2 + "o2ma655/o2ma655.ojn";
		win.openPath(p);
		ready();
		d->select({ NoteKey(d->notes()[3]) });
		d->deleteSelection();
		const int left = int(d->notes().size());
		win.autosave();
		const auto files = QDir(DataDir("autosave")).entryList({ "*.ojn" });
		check("autosaved", files.size() == 1);
		Simfile f;
		QVector<O2Group> g;
		QString error;
		check("and readable, with the bank of the song",
			  ReadOjn(DataDir("autosave") + '/' + files.value(0), p, 0, f, g, error) && f.charts.last().notes.size() == left && !f.o2->samples.isEmpty());
	}
	out << (gBad ? "BAD " : "all good ") << gBad << '\n';
	out.flush();
	_Exit(gBad ? 1 : 0);
}
