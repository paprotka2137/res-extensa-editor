// patch_test [seeds] : several documents that are edited at the same time, with
// patches that arrive late and in bunches, must end as the same song. Edits,
// undo and drags that are still going on are all in it.
#include "document.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QTextStream>
#include <deque>
#include <random>

static QTextStream out(stdout);
static int gBad = 0;
static void
check(const QString& what, bool ok)
{
	if (!ok || !what.startsWith('.'))
		out << (ok ? "ok    " : "FAIL  ") << what << '\n';
	out.flush();
	gBad += !ok;
}

static QByteArray
Text(const Simfile& f)
{
	return QJsonDocument(SongToJson(f)).toJson();
}

static bool
Legal(const Simfile& f)
{
	for (const auto& c : f.charts) {
		QVector<int> end(c.cols, -1);
		for (int i = 0; i < c.notes.size(); i++) {
			const Note& n = c.notes[i];
			if (n.col >= c.cols || n.row <= end[n.col] || n.end < n.row || n.isLong() != (n.end > n.row) ||
				(i && !(c.notes[i - 1] < n)))
				return false;
			end[n.col] = n.end;
		}
	}
	return !f.bpms.isEmpty() && f.bpms[0].row == 0;
}

struct Packet
{
	int from;
	quint64 id;
	QByteArray data;
};

struct Person
{
	Document doc;
	std::deque<Packet> up, down;
	bool dragging = false;
};

int
main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const int seeds = argc > 1 ? atoi(argv[1]) : 60;
	int edits = 0, conflicts = 0;
	for (int seed = 1; seed <= seeds; seed++) {
		std::mt19937 rng(static_cast<unsigned>(seed));
		auto rnd = [&](int n) { return int(rng() % unsigned(n)); };
		Simfile f;
		f.tags = { { "TITLE", "a" }, { "MUSIC", "a.mp3" }, { "ARTIST", "b" } };
		f.bpms = { { 0, 150. } };
		for (int i = 0; i < 2; i++) {
			Chart c;
			c.stepsType = i ? "dance-single" : "kb7-single";
			c.difficulty = "Hard";
			c.cols = i ? 4 : 7;
			f.charts.push_back(c);
		}
		const int people = 2 + rnd(3);
		std::vector<std::unique_ptr<Person>> p;
		for (int i = 0; i < people; i++) {
			p.push_back(std::make_unique<Person>());
			Person* me = p.back().get();
			if (!i)
				me->doc.open(f, "a.sm", false);
			else {
				Simfile g;
				if (!SongFromJson(QJsonDocument::fromJson(Text(p[0]->doc.file())).object(), g))
					check("song from json", false);
				g.setTag("MUSIC", QString::number(i) + ".ogg");
				me->doc.open(g, "b.sm", false);
			}
			me->doc.startShared();
			QObject::connect(&me->doc, &Document::localPatch, &me->doc, [me, i](quint64 id, const Patch& x) {
				me->up.push_back({ i, id, QJsonDocument(x.toJson()).toJson() });
			});
		}
		auto note = [&](Document& d) {
			const int row = rnd(64) * 24;
			Note n{ row, row, -1, quint8(rnd(d.cols())), NoteType::Tap };
			if (rnd(3) == 0) {
				n.type = NoteType::Hold;
				n.end = row + 24 * (1 + rnd(8));
			}
			return n;
		};
		auto act = [&](Person& me) {
			Document& d = me.doc;
			edits++;
			if (me.dragging) { // a drag goes on or ends
				if (rnd(3)) {
					d.restart();
					d.insert(note(d));
				} else {
					rnd(4) ? d.commit() : d.rollback();
					me.dragging = false;
				}
				return;
			}
			const QString before = d.file().tag("MUSIC");
			switch (rnd(18)) {
				case 0:
				case 1:
				case 2:
				case 3: {
					d.begin("note");
					d.insert(note(d));
					d.commit();
					break;
				}
				case 4:
					d.begin("drag");
					d.insert(note(d));
					me.dragging = true;
					break;
				case 5: {
					d.begin("many");
					QVector<Note> v;
					for (int i = 0; i < 12; i++) {
						Note n{ 24 * (rnd(8) * 8 + i % 8), 0, -1, quint8(i % d.cols()), NoteType::Tap };
						n.end = n.row;
						if (d.find(n.row, n.col) < 0)
							v.push_back(n);
					}
					std::sort(v.begin(), v.end());
					v.erase(std::unique(v.begin(), v.end()), v.end());
					d.insertMany(v);
					d.commit();
					break;
				}
				case 6:
				case 7: {
					QSet<qint64> k;
					for (const auto& n : d.notes())
						if (!rnd(6))
							k.insert(NoteKey(n));
					d.select(k);
					switch (rnd(5)) {
						case 0:
							d.deleteSelection();
							break;
						case 1:
							d.mirrorSelection(true, rnd(2));
							break;
						case 2:
							d.shiftSelection(24 * (rnd(9) - 4), rnd(3) - 1);
							break;
						case 3:
							d.fillSelection(24);
							break;
						default:
							d.convertSelection(NoteType::Hold, 48);
					}
					break;
				}
				case 8:
				case 9:
				case 10:
					d.undo();
					break;
				case 11:
					d.redo();
					break;
				case 12:
					d.setBpmAt(rnd(5) * 192, 100 + rnd(100));
					break;
				case 13:
					rnd(2) ? d.removeBpmAt(rnd(5) * 192) : d.setStopAt(rnd(5) * 192, rnd(3) * 0.25);
					break;
				case 14:
					rnd(3) ? d.setOffset(rnd(100) / 1000.) : d.shiftGrid(24 * rnd(3));
					break;
				case 15:
					d.setChartIndex(rnd(std::max(1, int(d.file().charts.size()))));
					break;
				case 16:
					if (rnd(4) == 0 && d.file().charts.size() > 1)
						d.removeChart(rnd(int(d.file().charts.size())));
					else if (rnd(4) == 0 && d.file().charts.size() < 5) {
						Chart c = d.chart();
						c.description = "copy " + QString::number(rnd(9));
						d.addChart(c);
					}
					break;
				default:
					d.begin("tag");
					if (rnd(2) && d.hasChart())
						d.edit(Document::InfoChanged).charts[d.chartIndex()].meter = rnd(30);
					else
						d.edit(Document::InfoChanged).setTag(rnd(2) ? "TITLE" : "GENRE", QString("a;#B:%1\\").arg(rnd(9)));
					d.commit();
			}
			if (d.file().tag("MUSIC") != before)
				check("the music keeps its name", false);
		};
		// the room: puts packets in one order; `count` of them move on
		auto server = [&](int count) {
			while (count--) {
				const int i = rnd(people);
				if (p[i]->up.empty())
					continue;
				for (auto& q : p)
					q->down.push_back(p[i]->up.front());
				p[i]->up.pop_front();
			}
		};
		auto receive = [&](int i) {
			Person& me = *p[i];
			if (me.down.empty())
				return;
			const Packet k = me.down.front();
			me.down.pop_front();
			Patch x;
			const bool good = Patch::fromJson(QJsonDocument::fromJson(k.data).object(), x);
			if (!good)
				check("patch from json " + k.data, false);
			if (k.from != i && !me.doc.waiting().isEmpty())
				conflicts++;
			me.doc.applyShared(x, k.from == i ? k.id : 0);
		};
		for (int step = 0; step < 500; step++) {
			act(*p[rnd(people)]);
			server(rnd(4));
			for (int k = rnd(6); k > 0; k--)
				receive(rnd(people));
			if (seed % 5 == 0 && step == 250) {
				// somebody loses the connection and comes back
				Person& me = *p[1];
				if (me.dragging) {
					me.doc.commit();
					me.dragging = false;
				}
				me.up.clear();
				me.down = p[0]->down;
				Simfile g;
				SongFromJson(QJsonDocument::fromJson(Text(p[0]->doc.agreed())).object(), g);
				// those that got through before it broke are in g or in `down`
				me.doc.resync(g);
				for (const auto& w : me.doc.waiting())
					me.up.push_back({ 1, w.first, QJsonDocument(w.second.toJson()).toJson() });
			}
		}
		for (auto& q : p)
			if (q->dragging)
				q->doc.commit();
		for (int i = 0; i < people; i++)
			while (!p[i]->up.empty())
				server(1);
		for (int i = 0; i < people; i++)
			while (!p[i]->down.empty())
				receive(i);
		const QByteArray all = Text(p[0]->doc.file());
		bool same = true, legal = true, empty = true;
		for (auto& q : p) {
			same = same && Text(q->doc.file()) == all && Text(q->doc.agreed()) == all;
			legal = legal && Legal(q->doc.file());
			empty = empty && q->doc.waiting().isEmpty();
		}
		check(QString(".seed %1: %2 people have the same song").arg(seed).arg(people), same);
		check(QString(".seed %1: notes don't overlap").arg(seed), legal);
		check(QString(".seed %1: nothing is waiting").arg(seed), empty);
		check(QString(".seed %1: own music").arg(seed), p[1]->doc.file().tag("MUSIC") == "1.ogg");
		// alone again: undo goes on, back over everything done here
		Document& d = p[1]->doc;
		d.stopShared();
		check(QString(".seed %1: the song stays").arg(seed), Text(d.file()) == all);
		const bool could = d.canUndo();
		int n = 0;
		while (d.canUndo() && n++ < 300)
			d.undo();
		while (d.canRedo())
			d.redo();
		check(QString(".seed %1: undo and redo after leaving").arg(seed), could && Text(d.file()) == all);
	}
	check(QString("%1 runs, %2 edits, %3 patches that crossed").arg(seeds).arg(edits).arg(conflicts), conflicts > seeds);

	// ---- one's own undo leaves the others' notes alone
	{
		Simfile f;
		f.bpms = { { 0, 150. } };
		Chart c;
		c.stepsType = "kb7-single";
		c.cols = 7;
		f.charts.push_back(c);
		Document a;
		a.open(f, "a.sm", false);
		auto put = [&a](const Note& n) {
			a.begin("note");
			a.insert(n);
			a.commit();
		};
		put({ 0, 0, -1, 0, NoteType::Tap }); // before the room
		a.startShared();
		quint64 last = 0;
		QObject::connect(&a, &Document::localPatch, &a, [&](quint64 id, const Patch& p) {
			last = id;
			a.applyShared(p, id);
		});
		put({ 48, 48, -1, 1, NoteType::Tap });
		Patch o;
		ChartPatch cp;
		cp.uid = a.chart().uid;
		cp.put = { { 96, 96, -1, 2, NoteType::Tap } };
		o.charts = { cp };
		a.applyShared(o, 0);
		check("somebody's note is there", a.find(96, 2) >= 0 && a.notes().size() == 3);
		a.undo();
		check("undo takes back my note only", a.find(48, 1) < 0 && a.find(96, 2) >= 0);
		a.undo();
		check("undo from before the room", a.find(0, 0) < 0 && a.notes().size() == 1 && !a.canUndo());
		a.redo();
		check("redo", a.find(0, 0) >= 0 && a.notes().size() == 2 && a.isDirty());

		// ---- things that aren't patches
		auto bad = [&](const char* json) {
			Patch p;
			const auto d = QJsonDocument::fromJson(json);
			check(QString("refused: ") + json, !d.isNull() && !Patch::fromJson(d.object(), p));
		};
		bad(R"({"bpms":[0,0]})");
		bad(R"({"bpms":[0]})");
		bad(R"({"bpms":[-48,150]})");
		bad(R"({"bpms":[0.5,150]})");
		bad(R"({"off":"x"})");
		bad(R"({"stops":[0,1e300]})");
		bad(R"({"tags":[["MUSIC","/etc/passwd"]]})");
		bad(R"({"tags":[["TITLE","a;#MUSIC:x"]]})");
		bad(R"({"tags":[["TITLE:x","a"]]})");
		bad(R"({"charts":[{"uid":0}]})");
		bad(R"({"charts":[{"uid":1,"p":[0,0]}]})");
		bad(R"({"charts":[{"uid":1,"p":[0,0,9999]}]})");
		bad(R"({"charts":[{"uid":1,"p":[0,48,0]}]})");
		bad(R"({"charts":[{"uid":1,"p":[0,0,0,0,0,0]}]})");
		bad(R"({"charts":[{"uid":1,"info":{"diff":"a:b"}}]})");
		bad(R"({"charts":[{"uid":1,"info":{"x":1}}]})");
		bad(R"({"new":[{"uid":5,"cols":7,"p":[0,0,9],"info":{},"at":0}]})");
		bad(R"({"new":[{"uid":5,"cols":900,"p":[],"info":{},"at":0}]})");
	}

	// ---- how long a change of a whole large chart takes
	{
		Simfile f;
		f.bpms = { { 0, 150. } };
		Chart c;
		c.stepsType = "kb7-single";
		c.cols = 7;
		for (int i = 0; i < 12000; i++)
			c.notes.push_back({ i * 12, i * 12, -1, quint8(i * 5 % 7), NoteType::Tap });
		c.uid = 7;
		f.charts.push_back(c);
		Simfile g = f;
		for (auto& n : g.charts[0].notes)
			n.row += 24, n.end += 24;
		QElapsedTimer t;
		t.start();
		const Patch p = Diff(f, g);
		const QByteArray j = QJsonDocument(p.toJson()).toJson(QJsonDocument::Compact), z = qCompress(j);
		Patch q;
		const bool good = Patch::fromJson(QJsonDocument::fromJson(j).object(), q);
		Apply(f, q);
		check(QString("12000 notes moved in %1 ms, %2 KB, %3 KB packed").arg(t.elapsed()).arg(j.size() / 1024).arg(z.size() / 1024),
			  good && Text(f) == Text(g));
	}
	out << (gBad ? QString("%1 bad\n").arg(gBad) : QString("all good\n"));
	return gBad ? 1 : 0;
}
