// o2_test outdir file.ojn... : opens every O2Jam chart, saves it the way the
// editor does and opens the result. Nothing may change. With an outdir other
// than "-" the saved files stay there, for a check by another reader.
// o2_test --mix file.ojn out.wav : the song as the editor plays it
#include "../src/i18n.h"
#include "../src/o2jam.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTextStream>
#include <algorithm>
#include <cmath>

static QVector<O2Sound>
Sorted(QVector<O2Sound> v)
{
	std::stable_sort(v.begin(), v.end(), [](const O2Sound& a, const O2Sound& b) { return a.time < b.time; });
	for (auto i = v.begin(); i != v.end();) {
		auto j = i;
		while (j != v.end() && j->time - i->time < 1e-5)
			++j;
		std::sort(i, j, [](const O2Sound& a, const O2Sound& b) {
			return std::tuple(a.channel, a.key, a.type) < std::tuple(b.channel, b.key, b.type);
		});
		i = j;
	}
	return v;
}

static QString
Differs(const Simfile& a, const Simfile& b)
{
	if (a.charts.size() != b.charts.size()) {
		// charts that were the same but for how they are written are one now
		for (const auto& c : a.charts)
			if (c.notes != a.charts.last().notes)
				return QString("charts %1 %2").arg(a.charts.size()).arg(b.charts.size());
		return b.charts.size() == 1 && b.charts[0].notes == a.charts[0].notes ? QString() : "charts";
	}
	if (a.tags != b.tags)
		return "tags";
	if (a.bpms != b.bpms) {
		QString t = QString("tempo %1 %2").arg(a.bpms.size()).arg(b.bpms.size());
		for (int i = 0; i < std::min(a.bpms.size(), b.bpms.size()); i++)
			if (!(a.bpms[i] == b.bpms[i]))
				return t + QString(" at %1=%2 / %3=%4").arg(a.bpms[i].row).arg(a.bpms[i].bpm).arg(b.bpms[i].row).arg(b.bpms[i].bpm);
		int last = 0;
		for (const auto& c : a.charts)
			for (const auto& n : c.notes)
				last = std::max(last, n.end);
		return t + QString(" end, first missing %1, last note %2").arg(a.bpms.value(b.bpms.size()).row).arg(last);
	}
	if (a.warps != b.warps) {
		QString t = "jumps";
		for (const auto& w : a.warps)
			t += QString(" %1+%2").arg(w.first).arg(w.second);
		t += " /";
		for (const auto& w : b.warps)
			t += QString(" %1+%2").arg(w.first).arg(w.second);
		return t;
	}
	if (a.o2->lengths != b.o2->lengths)
	{
		QString t = "measure lengths";
		for (auto i = a.o2->lengths.begin(); i != a.o2->lengths.end(); ++i)
			t += QString(" %1:%2").arg(i.key()).arg(i.value());
		t += " /";
		for (auto i = b.o2->lengths.begin(); i != b.o2->lengths.end(); ++i)
			t += QString(" %1:%2").arg(i.key()).arg(i.value());
		return t;
	}
	if (a.o2->slotBits != b.o2->slotBits)
		return "places";
	for (int i = 0; i < a.charts.size(); i++) {
		const auto &x = a.charts[i], &y = b.charts[i];
		if (x.notes != y.notes)
		{
			for (int k = 0; k < std::min(x.notes.size(), y.notes.size()); k++)
				if (!(x.notes[k] == y.notes[k]))
					return QString("notes %1 of %2 / %3: %4-%5@%6 / %7-%8@%9").arg(k).arg(x.notes.size()).arg(y.notes.size())
					  .arg(x.notes[k].row).arg(x.notes[k].end).arg(x.notes[k].col).arg(y.notes[k].row).arg(y.notes[k].end).arg(y.notes[k].col);
			return "notes " + x.difficulty;
		}
		if (x.meter != y.meter || x.difficulty != y.difficulty || x.slotBits != y.slotBits)
			return "chart details";
	}
	for (int i = 0; i < kO2Slots; i++) {
		const auto x = Sorted(a.o2->sounds[i]), y = Sorted(b.o2->sounds[i]);
		if (x.size() != y.size()) {
			QString t = QString("sounds %1: %2 %3").arg(i).arg(x.size()).arg(y.size());
			for (int k = 0; k < std::min(x.size(), y.size()); k++)
				if (x[k].key != y[k].key || std::abs(x[k].time - y[k].time) > 1e-4)
					return t + QString(" from id %1 lane %2 at %3").arg(x[k].id()).arg(x[k].channel).arg(x[k].time);
			return t;
		}
		for (int k = 0; k < x.size(); k++)
			// (a long note without its end is a plain one)
			if (x[k].key != y[k].key || (x[k].channel > 8 && x[k].type != y[k].type) || std::abs(x[k].time - y[k].time) > 1e-4)
				return QString("sound %1 at %2 lane %3 type %4 / %5 at %6 lane %7 type %8")
				  .arg(x[k].id()).arg(x[k].time, 0, 'f', 6).arg(x[k].channel).arg(x[k].type)
				  .arg(y[k].id()).arg(y[k].time, 0, 'f', 6).arg(y[k].channel).arg(y[k].type);
	}
	return {};
}

int
main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	QTextStream out(stdout);
	gPolish = false;
	const auto args = app.arguments();
	if (args.size() == 4 && args[1] == "--mix") {
		Simfile f;
		QVector<O2Group> g;
		QString error;
		AudioData a;
		std::string why;
		if (!ReadOjn(args[2], {}, 0, f, g, error) || !MixO2(*f.o2, a, why)) {
			out << error << ' ' << QString::fromStdString(why) << '\n';
			return 1;
		}
		QFile w(args[3]);
		if (!w.open(QIODevice::WriteOnly))
			return 1;
		const quint32 n = quint32(a.pcm.size() * 2), rate = quint32(a.rate);
		const quint32 h[11]{ 0x46464952, n + 36, 0x45564157, 0x20746d66, 16, 0x00020001, rate, rate * 4, 0x00100004, 0x61746164, n };
		w.write(reinterpret_cast<const char*>(h), 44);
		w.write(reinterpret_cast<const char*>(a.pcm.data()), n);
		return 0;
	}
	if (args.value(1) == "--info") {
		for (int i = 2; i < args.size(); i++) {
			Simfile f;
			QVector<O2Group> g;
			QString error;
			if (!ReadOjn(args[i], {}, 0, f, g, error))
				continue;
			int heard = 0, keyed = 0;
			for (const auto& s : f.o2->sounds[f.o2->hardest()])
				if (f.o2->plays(s))
					(s.channel < 9 ? keyed : heard)++;
			out << args[i] << "\tgroups " << g.size() << "\tcharts " << f.charts.size() << "\tsamples " << f.o2->samples.size()
				<< "\tsong " << f.o2->song << " at " << f.o2->songAt << "\tbackground " << heard << "\tkeyed " << keyed
				<< "\tbpms " << f.bpms.size() << "\tjumps " << f.warps.size() << "\tlengths " << f.o2->lengths.size() << '\n';
		}
		return 0;
	}
	if (args.value(1) == "--dump") { // every note: row, end, lane, seconds in the music
		for (int i = 2; i < args.size(); i++) {
			Simfile f;
			QVector<O2Group> g;
			QString error;
			for (int k = 0; k == 0 || k < g.size(); k++) {
				if (!ReadOjn(args[i], {}, g.isEmpty() ? 0 : g[k].slotBits, f, g, error))
					break;
				const Timing t(f);
				for (const auto& c : f.charts) {
					out << args[i] << '|' << c.difficulty << '|' << f.o2->songAt << '|';
					for (const auto& n : c.notes)
						out << n.row << ':' << n.end << ':' << int(n.col) << '@' << QString::number(t.timeAt(n.row), 'f', 5) << ' ';
					out << '\n';
				}
			}
		}
		return 0;
	}
	QTemporaryDir tmp;
	const bool keep = args.value(1) != "-";
	const QString dir = keep ? args.value(1) : tmp.path();
	int good = 0, bad = 0, unreadable = 0, groupsSeen = 0;
	for (int i = 2; i < args.size(); i++) {
		const QString path = args[i];
		Simfile a;
		QVector<O2Group> groups;
		QString error;
		if (!ReadOjn(path, {}, 0, a, groups, error)) {
			out << "can't open " << path << ": " << error << '\n';
			unreadable++;
			continue;
		}
		const auto all = groups;
		for (const auto& g : all) {
			groupsSeen++;
			QByteArray data;
			O2Job job;
			Simfile b;
			QString why;
			const QString saved = QString("%1/%2_%3.ojn").arg(dir).arg(i).arg(g.slotBits);
			if (!ReadOjn(path, {}, g.slotBits, a, groups, error))
				why = "second read: " + error;
			else if (!PlanO2Save(a, job, error) || !WriteOjn(a, job, data, error))
				why = "write: " + error;
			else {
				QFile f(saved);
				if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
					why = "disk";
				f.close();
				if (why.isEmpty() && !ReadOjn(saved, path, g.slotBits, b, groups, error))
					why = "read back: " + error;
				else if (why.isEmpty())
					why = Differs(a, b);
				if (!keep)
					QFile::remove(saved);
			}
			if (why.isEmpty())
				good++;
			else {
				bad++;
				if (bad < 40)
					out << "DIFFERS " << path << " [" << g.name << "]: " << why << '\n';
			}
		}
	}
	out << good << " good, " << bad << " bad, " << unreadable << " unreadable, " << groupsSeen << " groups\n";
	return bad ? 1 : 0;
}
