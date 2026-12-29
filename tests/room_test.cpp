// room_test song.sm music.wav outdir : three editors in one room, with mouse
// and all. The server is a small one in here that does what server/src/rooms.js
// does; with EDITOR_ROOMS=ws://… it is that one.
#include "i18n.h"
#include "mainwindow.h"
#include "newsong.h"
#include "style.h"
#include "together.h"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QStyleFactory>
#include <QTest>
#include <QTextStream>
#include <QTimer>
#include <QWebSocket>
#include <QWebSocketServer>
#include <cmath>
#include <deque>
#include <functional>
#include <memory>
#include <random>

static int gBad = 0;
static QTextStream out(stdout);
static void
check(const QString& what, bool ok)
{
	out << (ok ? "ok    " : "FAIL  ") << what << '\n';
	out.flush();
	gBad += !ok;
}

static bool
until(const std::function<bool()>& f, int ms = 8000)
{
	QElapsedTimer t;
	t.start();
	while (!f() && t.elapsed() < ms)
		QTest::qWait(5);
	return f();
}

// ----------------------------------------------------------------- the server

class TestServer : public QObject
{
  public:
	struct Man
	{
		QWebSocket* ws;
		QString room;
		int id = 0, asked = 0;
		QString name;
		bool ready = false;
		// what is on its way to this one. A connection keeps the order, and
		// timers don't, so each of them sends what is first and not its own.
		std::shared_ptr<std::deque<std::function<void()>>> out = std::make_shared<std::deque<std::function<void()>>>();
	};
	void later(Man* m, std::function<void()> f)
	{
		m->out->push_back(std::move(f));
		QTimer::singleShot(delay, m->ws, [out = m->out] {
			const auto next = std::move(out->front());
			out->pop_front();
			next();
		});
	}
	QWebSocketServer server{ "test", QWebSocketServer::NonSecureMode };
	QList<Man*> all;
	double seq = 1000.;
	int nextId = 0;
	int delay = 0; // of everything that goes out, ms
	bool closed = false;

	TestServer()
	{
		server.listen(QHostAddress::LocalHost);
		connect(&server, &QWebSocketServer::newConnection, this, [this] {
			auto* ws = server.nextPendingConnection();
			if (closed) {
				ws->abort();
				ws->deleteLater();
				return;
			}
			auto* m = new Man{ ws, ws->requestUrl().path() };
			all.push_back(m);
			connect(ws, &QWebSocket::textMessageReceived, this, [this, m](const QString& s) { text(m, s); });
			connect(ws, &QWebSocket::binaryMessageReceived, this, [this, m](QByteArray d) {
				for (auto* to : people(m->room))
					if (to->id == quint8(d[1]) && m->ready) {
						d[1] = char(m->id);
						later(to, [ws = to->ws, d] { ws->sendBinaryMessage(d); });
						return;
					}
			});
			connect(ws, &QWebSocket::disconnected, this, [this, m] { gone(m); });
		});
	}
	QString url() const { return "ws://127.0.0.1:" + QString::number(server.serverPort()); }
	QList<Man*> people(const QString& room)
	{
		QList<Man*> l;
		for (auto* m : all)
			if (m->id && m->room == room)
				l.push_back(m);
		return l;
	}
	void send(Man* m, const QJsonObject& o)
	{
		const QString s = QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact));
		later(m, [ws = m->ws, s] { ws->sendTextMessage(s); });
	}
	void refuse(Man* m, const char* why)
	{
		send(m, { { "t", "no" }, { "why", why } });
		later(m, [ws = m->ws] { ws->close(); });
	}
	bool want(Man* m, int notFrom = 0)
	{
		Man* from = nullptr;
		for (auto* p : people(m->room))
			if (p->ready && p != m && (!from || from->id == notFrom))
				from = p;
		if (!from)
			return false;
		m->asked = from->id;
		send(from, { { "t", "want" }, { "from", m->id } });
		return true;
	}
	void text(Man* m, const QString& s)
	{
		QJsonObject o = QJsonDocument::fromJson(s.toUtf8()).object();
		const QString t = o["t"].toString();
		const auto here = people(m->room);
		if (t == "join") {
			bool ready = false;
			QJsonArray peers;
			for (auto* p : here) {
				ready = ready || p->ready;
				peers.append(QJsonObject{ { "id", p->id }, { "name", p->name } });
			}
			if (!ready && o["mode"] == "join")
				return refuse(m, "nobody");
			m->id = ++nextId;
			m->name = o["name"].toString();
			m->ready = !ready;
			send(m, { { "t", "hi" }, { "id", m->id }, { "first", !ready }, { "peers", peers } });
			for (auto* p : here)
				send(p, { { "t", "in" }, { "id", m->id }, { "name", m->name } });
			if (ready)
				want(m);
		} else if (!m->id) {
		} else if (t == "ready") {
			m->ready = true;
		} else if (t == "again") {
			if (!m->ready)
				want(m, m->asked);
		} else if (t == "op" && m->ready) {
			o["seq"] = ++seq;
			o["from"] = m->id;
			for (auto* p : here)
				send(p, o);
		} else if (t == "at") {
			o["from"] = m->id;
			for (auto* p : here)
				if (p != m)
					send(p, o);
		} else if (t == "get" || t == "none") {
			for (auto* p : here)
				if (p->id == o["to"].toInt()) {
					o["from"] = m->id;
					send(p, o);
				}
		}
	}
	void gone(Man* m)
	{
		all.removeOne(m);
		for (auto* p : people(m->room)) {
			send(p, { { "t", "out" }, { "id", m->id } });
			if (!p->ready && p->asked == m->id && !want(p))
				refuse(p, "nobody");
		}
		m->ws->deleteLater();
		delete m;
	}
};

// --------------------------------------------------------------------- editors

struct Editor
{
	MainWindow w;
	Canvas* c = w.canvas();
	Document* d = w.document();
	Room* r = w.room();

	Editor()
	{
		w.resize(1360, 880);
		w.show();
	}
	QPoint at(double row, int col) const { return c->pointAt(row, col).toPoint(); }
	void move(QPoint p, Qt::MouseButtons b = Qt::NoButton)
	{
		QMouseEvent e(QEvent::MouseMove, QPointF(p), c->mapToGlobal(QPointF(p)), Qt::NoButton, b, {});
		QApplication::sendEvent(c, &e);
	}
	void click(int row, int col, Qt::MouseButton b = Qt::LeftButton)
	{
		move(at(row, col));
		QTest::mouseClick(c, b, {}, at(row, col));
	}
	void go(double row)
	{
		c->seekRow(row);
		until([&] { return std::abs(c->now() - c->targetTime()) < 0.001; }, 2000);
	}
	void cut() // the network is gone
	{
		w.findChild<QWebSocket*>()->abort();
	}
};

static QByteArray
Song(const Simfile& f)
{
	return QJsonDocument(SongToJson(f)).toJson();
}

static bool
same(std::initializer_list<Editor*> l, int ms = 5000)
{
	return until([&] {
		const QByteArray s = Song((*l.begin())->d->file());
		for (auto* e : l)
			if (!e->d->waiting().isEmpty() || Song(e->d->file()) != s)
				return false;
		return true;
	}, ms);
}

static QByteArray
Read(const QString& p)
{
	QFile f(p);
	return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// closes the next message box and keeps what it said
static QString gSaid;
static void
answer(const QString& button = {})
{
	auto* t = new QTimer(qApp);
	QObject::connect(t, &QTimer::timeout, qApp, [t, button] {
		auto* b = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
		if (!b)
			return;
		t->deleteLater();
		t->stop();
		gSaid = b->text();
		for (auto* x : b->buttons())
			if (button.isEmpty() || x->text().remove('&') == button) {
				x->click();
				return;
			}
	});
	t->start(20);
}

// nobody is here to answer one that wasn't expected
static void
watchBoxes()
{
	auto* t = new QTimer(qApp);
	QObject::connect(t, &QTimer::timeout, qApp, [last = static_cast<QWidget*>(nullptr)]() mutable {
		auto* w = QApplication::activeModalWidget();
		if (w && w == last) {
			auto* b = qobject_cast<QMessageBox*>(w);
			check("a window nobody expected: " + (b ? b->text() : w->windowTitle()), false);
			w->close();
			w = nullptr;
		}
		last = w;
	});
	t->start(700);
}

int
main(int argc, char** argv)
{
	QApplication app(argc, argv);
	watchBoxes();
	QCoreApplication::setOrganizationName("res-extensa");
	QCoreApplication::setApplicationName("res-extensa-editor-roomtest");
	QLocale::setDefault(QLocale::c());
	gPolish = true;
	QApplication::setStyle(QStyleFactory::create("Fusion"));
	app.setStyleSheet(Style::sheet());
	const QStringList args = app.arguments();
	const QString dir = QDir(args.value(3)).absolutePath(); // it is compared with paths of the editor
	QSettings().clear();

	TestServer server;
	const bool real = qEnvironmentVariableIsSet("EDITOR_ROOMS");
	if (!real)
		qputenv("EDITOR_ROOMS", server.url().toUtf8());

	// a song with a long music file, in a game folder of its own
	const QString songs = dir + "/game-room/Songs";
	QDir(dir + "/game-room").removeRecursively();
	QDir().mkpath(songs + "/Test/mine");
	const QString chart = songs + "/Test/mine/demo.sm";
	{
		Simfile f;
		QString error;
		QStringList warnings;
		if (!f.load(args.value(1), error, warnings) || !QFile::copy(args.value(2), songs + "/Test/mine/a#b.wav")) {
			out << "no song\n";
			return 1;
		}
		f.setTag("MUSIC", "a#b.wav");
		f.setTag("TITLE", "Razem: 東方?");
		WriteFile(chart, f.toBytes(false), error);
	}
	SaveSongsDir(songs);
	QSettings().setValue("pack", "Razem");

	Editor a, b, c;
	check("the song opens", a.w.openPath(chart));
	check("codes", Room::cleanCode(" ab3-xy9 ") == "AB3XY9" && Room::cleanCode("AB3XY").isEmpty() &&
					 Room::cleanCode("AB3XY0").isEmpty());

	// ---- a room
	a.w.showPage(4);
	check("a room", a.w.createRoom("Ala") && until([&] { return a.r->state() == Room::State::On; }));
	const QString code = a.r->code();
	QTest::qWait(100);
	a.w.grab().save(dir + "/r0-alone.png");
	check("code " + code, Room::cleanCode(code) == code);
	answer();
	b.w.joinRoom(code == "AAAAAA" ? "BBBBBB" : "AAAAAA", "Bartek");
	check("no such room: ", until([&] { return b.r->state() == Room::State::Off && !gSaid.isEmpty(); }) && gSaid.contains("AAAAAA"));

	// ---- somebody comes, and edits go on meanwhile
	a.go(0);
	b.w.joinRoom(code, "Bartek");
	a.click(0, 1);
	a.click(96, 3);
	check("Bartek is in", until([&] { return b.r->state() == Room::State::On; }));
	a.click(192, 5);
	check("the same song", same({ &a, &b }) && b.d->notes().size() > 20);
	check("in its own folder: " + b.d->path(), b.d->path() == songs + "/Razem/Razem_ 東方_/demo.sm" && QFileInfo::exists(b.d->path()));
	check("music arrived whole", Read(QFileInfo(b.d->path()).absolutePath() + "/a_b.wav") == Read(args.value(2)));
	check("its name fits here", b.d->file().tag("MUSIC") == "a_b.wav" && a.d->file().tag("MUSIC") == "a#b.wav");
	check("the music is loaded", until([&] { return b.w.songReady(); }));
	check("not dirty yet or only by the notes since", b.d->isOpen());

	// ---- both use the mouse
	b.go(192 * 8);
	{
		QSet<qint64> k; // an empty place to work in
		for (const auto& n : b.d->notes())
			if (n.end >= 192 * 7 && n.row < 192 * 14)
				k.insert(NoteKey(n));
		b.d->begin("room");
		b.d->removeKeys(k);
		b.d->commit();
		check("a place to work in", same({ &a, &b }));
	}
	const auto count = a.d->notes().size();
	b.click(192 * 8 + 48, 0);
	const int LN = 192 * 8;
	b.move(b.at(LN, 6));
	QTest::mousePress(b.c, Qt::LeftButton, {}, b.at(LN, 6));
	for (int i = 1; i <= 8; i++)
		b.move(b.at(LN + i * 12, 6), Qt::LeftButton);
	const auto during = a.d->notes().size();
	QTest::mouseRelease(b.c, Qt::LeftButton, {}, b.at(LN + 96, 6));
	check("an LN by Bartek", same({ &a, &b }) && a.d->find(LN, 6) >= 0 && a.d->notes()[a.d->find(LN, 6)].end == LN + 96);
	check("a drag is sent when it ends", during <= count + 1);

	// ---- a drag here while the other one edits
	a.go(192 * 8);
	a.move(a.at(LN, 6));
	QTest::mousePress(a.c, Qt::LeftButton, {}, a.at(LN, 6)); // takes the LN
	for (int i = 1; i <= 4; i++)
		a.move(a.at(LN + i * 12, 6), Qt::LeftButton);
	b.click(LN + 72, 2);
	QTest::qWait(150);
	check("not in the middle of a drag", a.d->find(LN + 72, 2) < 0 && a.d->editing());
	QTest::mouseRelease(a.c, Qt::LeftButton, {}, a.at(LN + 48, 6));
	check("both edits count", same({ &a, &b }) && a.d->find(LN + 72, 2) >= 0 && b.d->find(LN + 48, 6) >= 0 && b.d->find(LN, 6) < 0);
	b.d->undo();
	check("undo takes back only one's own", same({ &a, &b }) && a.d->find(LN + 72, 2) < 0 && a.d->find(LN + 48, 6) >= 0);
	b.d->redo();
	check("redo", same({ &a, &b }) && a.d->find(LN + 72, 2) >= 0);

	// ---- where people are
	a.move(a.at(LN + 96, 4));
	check("Ala's mouse", until([&] {
			  const Peer* p = b.r->peers().isEmpty() ? nullptr : &b.r->peers()[0];
			  return p && p->pointing && std::abs(p->row - (LN + 96)) < 2. && int(p->lane) == 4;
		  }));
	check("Bartek's place", until([&] { return !a.r->peers().isEmpty() && std::abs(a.r->peers()[0].time - b.c->targetTime()) < 0.01; }));
	b.click(LN + 144, 3);
	b.click(LN + 144, 1);
	b.move(b.at(LN + 110, 2));
	b.w.showPage(4);
	QTest::qWait(500);
	a.w.grab().save(dir + "/r1-ala.png");
	b.w.grab().save(dir + "/r2-bartek.png");
	a.c->togglePlay();
	QTest::qWait(1500);
	const Peer listens = b.r->peers().value(0);
	check(QString("Ala listens at %1, here %2").arg(a.c->now()).arg(listens.now()),
		  listens.rate == 1. && std::abs(listens.now() - a.c->now()) < 0.15);
	a.c->stopPlay(false);
	check("and stops", until([&] { return b.r->peers().value(0).rate == 0.; }));

	// ---- typing isn't disturbed
	b.w.showPage(2);
	QLineEdit* title = nullptr;
	for (auto* e : b.w.findChildren<QLineEdit*>())
		if (e->isVisible() && e->text() == b.d->file().tag("TITLE"))
			title = e;
	b.w.activateWindow();
	if (title) {
		title->setFocus();
		until([&] { return title->hasFocus(); }, 2000);
		title->selectAll();
		QTest::keyClicks(title, "Nowy ty");
		a.d->begin("x");
		a.d->edit(Document::InfoChanged).setTag("ARTIST", "Ala i Bartek");
		a.d->commit();
		until([&] { return b.d->file().tag("ARTIST") == "Ala i Bartek"; });
		QTest::keyClicks(title, "tul");
		QTest::keyClick(title, Qt::Key_Return);
	}
	check("a title typed while the other one edits", title && same({ &a, &b }) && a.d->file().tag("TITLE") == "Nowy tytul");

	// ---- the third one gets music from both, one of them leaves meanwhile
	QSettings().remove("room/songs"); // as if on another computer
	server.delay = 25;
	c.w.joinRoom(code, "Celina");
	until([&] { return c.r->state() == Room::State::Loading && !c.r->musicName().isEmpty(); });
	QTest::qWait(real ? 5 : 120);
	const bool early = c.r->state() == Room::State::Loading;
	a.r->leave();
	check(QString("Celina is in, the music %1").arg(early ? "from two people" : "came before Ala left"),
		  until([&] { return c.r->state() == Room::State::On; }, 25000));
	server.delay = 0;
	check("the same song", same({ &b, &c }));
	check("a folder of her own: " + c.d->path(), c.d->path() != b.d->path() && Read(QFileInfo(c.d->path()).absolutePath() + "/a_b.wav") == Read(args.value(2)));
	check("Ala keeps her chart and can undo", a.d->isOpen() && !a.d->isShared() && a.d->canUndo() && a.d->isDirty());
	check("she isn't in the list", until([&] { return b.r->peers().size() == 1 && c.r->peers().size() == 1; }));

	// ---- Ala comes back, and has never been a guest
	QSettings().remove("room/songs");
	answer("Nie zapisuj");
	a.w.joinRoom(code, "Ala");
	check("Ala is back", until([&] { return a.r->state() == Room::State::On; }) && same({ &a, &b, &c }));
	if (gBad) {
		out << "stopped here\n";
		return 1;
	}
	check("her own chart isn't touched: " + a.d->path(), a.d->path() != chart && a.d->path() != c.d->path() && !Read(chart).contains("Nowy tytul"));

	// ---- the connection breaks, both go on
	a.w.showPage(3);
	b.cut();
	check("it notices", until([&] { return b.r->state() == Room::State::Lost; }));
	b.go(LN + 192 * 4);
	b.click(LN + 192 * 4, 2);
	a.go(LN + 192 * 4);
	a.click(LN + 192 * 4, 4);
	c.d->setBpmAt(192 * 20, 175.);
	check("connected again by itself", until([&] { return b.r->state() == Room::State::On; }, 10000));
	check("nobody's work is lost", same({ &a, &b, &c }) && a.d->find(LN + 192 * 4, 2) >= 0 && b.d->find(LN + 192 * 4, 4) >= 0 &&
									 b.d->timing().bpmAt(192 * 21) == 175.);

	// ---- the server is gone for everybody at once
	if (!real) {
		server.closed = true;
		for (auto* m : QList(server.all))
			m->ws->abort();
		until([&] { return a.r->state() == Room::State::Lost && b.r->state() == Room::State::Lost && c.r->state() == Room::State::Lost; });
		a.d->setBpmAt(192 * 24, 160.);
		b.d->setBpmAt(192 * 28, 140.);
		QTest::qWait(1500);
		server.closed = false;
		check("everyone comes back", until([&] { return a.r->state() == Room::State::On && b.r->state() == Room::State::On && c.r->state() == Room::State::On; }, 20000));
		check("with all the edits", same({ &a, &b, &c }) && c.d->timing().bpmAt(192 * 24) == 160. && c.d->timing().bpmAt(192 * 28) == 140.);
	}

	if (gBad) {
		out << "stopped here\n";
		return 1;
	}
	// ---- everybody at once, a lot
	std::mt19937 rng(5);
	auto rnd = [&](int n) { return int(rng() % unsigned(n)); };
	server.delay = 15;
	QElapsedTimer t;
	t.start();
	int edits = 0;
	Editor* all[] = { &a, &b, &c };
	while (t.elapsed() < 5000) {
		Editor& e = *all[rnd(3)];
		edits++;
		switch (rnd(8)) {
			case 0:
				e.d->undo();
				break;
			case 1: {
				QSet<qint64> k;
				for (const auto& n : e.d->notes())
					if (!rnd(20))
						k.insert(NoteKey(n));
				e.d->select(k);
				rnd(2) ? e.d->mirrorSelection(true, false) : e.d->shiftSelection(24, 0);
				break;
			}
			case 2:
				e.d->setBpmAt(192 * (30 + rnd(3)), 120 + rnd(60));
				break;
			case 3:
				if (rnd(4) == 0 && e.d->file().charts.size() < 4)
					e.d->addChart(e.d->chart());
				else if (rnd(3) == 0 && e.d->file().charts.size() > 1)
					e.d->removeChart(e.d->chartIndex());
				else
					e.d->setChartIndex(rnd(std::max(1, int(e.d->file().charts.size()))));
				break;
			default: {
				const double row = e.c->cursorRowExact() + (rnd(8) + 1) * 24;
				e.click(int(row / 48) * 48, rnd(std::max(1, e.d->cols())));
			}
		}
		QTest::qWait(rnd(30));
	}
	server.delay = 0;
	check(QString("%1 edits by three people at once").arg(edits), same({ &a, &b, &c }, 10000));
	for (auto* e : all)
		if (!e->d->waiting().isEmpty() || Song(e->d->file()) != Song(a.d->file()))
			out << "      waiting " << e->d->waiting().size() << ", other than Ala's: " << (Song(e->d->file()) != Song(a.d->file()))
				<< ", agreed other: " << (Song(e->d->agreed()) != Song(a.d->agreed())) << '\n';
	if (!a.d->hasChart()) { // everybody deleted another one
		Chart n;
		n.stepsType = "kb7-single";
		n.cols = 7;
		a.d->addChart(n);
		check("a chart again", same({ &a, &b, &c }) && c.d->hasChart());
	}

	// ---- saving, everybody for themselves
	check("Celina saves", c.w.save() && !c.d->isDirty() && a.d->isDirty());
	Simfile f;
	QString error;
	QStringList warnings;
	f.load(c.d->path(), error, warnings);
	for (int i = 0; i < f.charts.size(); i++)
		check("saved chart " + QString::number(i), i < c.d->file().charts.size() && f.charts[i].notes == c.d->file().charts[i].notes);
	// another file: out of the room
	answer("Nie zapisuj");
	check("another file opens", b.w.openPath(chart));
	check("that leaves the room", b.r->state() == Room::State::Off && !b.d->isShared() && until([&] { return a.r->peers().size() == 1; }));
	const QString again = c.d->path();
	QSettings().setValue("room/songs", QStringList{ again });
	c.r->leave();
	c.w.joinRoom(code, "Celina");
	check("Celina again, in the same folder", until([&] { return c.r->state() == Room::State::On; }) && same({ &a, &c }) && c.d->path() == again);
	a.w.showPage(4);
	QTest::qWait(300);
	a.w.grab().save(dir + "/r3-again.png");
	a.r->leave();
	c.r->leave();
	a.d->markSaved();
	QTest::qWait(100);
	a.w.grab().save(dir + "/r4-out.png");
	answer();
	c.w.joinRoom(code, "Celina");
	check("an empty room is gone", until([&] { return c.r->state() == Room::State::Off; }));

	for (auto* e : all)
		e->d->markSaved();
	out << (gBad ? QString("%1 bad\n").arg(gBad) : QString("all good\n"));
	return gBad ? 1 : 0;
}
