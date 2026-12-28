// roundtrip files... : loads every chart, saves it, loads the result and
// compares. Also checks the time <-> row conversion on its timing.
#include "../src/simfile.h"
#include <QCoreApplication>
#include <QFileInfo>
#include <QTextStream>
#include <cmath>

int
main(int argc, char** argv)
{
	QCoreApplication app(argc, argv);
	const auto args = app.arguments();
	QTextStream out(stdout);
	int ok = 0, bad = 0, notes = 0;
	for (int i = 1; i < args.size(); i++) {
		const QString& path = args[i];
		Simfile a, b;
		QString err;
		QStringList w, w2;
		if (!a.load(path, err, w)) {
			out << "LOAD " << path << ' ' << err << '\n';
			bad++;
			continue;
		}
		const bool ssc = path.endsWith(".ssc", Qt::CaseInsensitive);
		const auto bytes = a.toBytes(ssc);
		if (!b.parse(bytes, ssc, err, w2)) {
			out << "PARSE " << path << '\n';
			bad++;
			continue;
		}
		QString why;
		if (a.charts.size() != b.charts.size())
			why = "chart count";
		else
			for (int c = 0; c < a.charts.size(); c++) {
				if (a.charts[c].notes != b.charts[c].notes)
					why = "notes";
				if (a.charts[c].stepsType != b.charts[c].stepsType ||
					a.charts[c].description != b.charts[c].description ||
					a.charts[c].difficulty != b.charts[c].difficulty ||
					a.charts[c].meter != b.charts[c].meter)
					why = "chart header";
				notes += int(a.charts[c].notes.size());
			}
		if (a.bpms.size() != b.bpms.size() || a.stops != b.stops ||
			std::abs(a.offset - b.offset) > 1e-6)
			why = "timing";
		for (const auto& t : a.tags)
			if (t.first != "BPMS" && t.first != "STOPS" && t.first != "OFFSET" &&
				t.first != "DELAYS" && t.first != "WARPS" && a.tag(t.first) != b.tag(t.first))
				why = "tag " + t.first;
		if (b.toBytes(ssc) != bytes)
			why += " second save differs";
		const Timing tm(a);
		if (!w.contains("negative-bpm"))
			for (double r = 0; r < 60000; r += 997) {
				const double back = tm.rowAt(tm.timeAt(r) + 1e-9);
				if (std::abs(back - r) > 0.01 && a.warps.isEmpty()) {
					why += " time";
					break;
				}
			}
		if (!w.isEmpty())
			out << "warn " << w.join(',') << ' ' << path << '\n';
		if (!why.isEmpty()) {
			bad++;
			out << "BAD " << why << ' ' << path << '\n';
		} else
			ok++;
	}
	out << "ok " << ok << " bad " << bad << " notes " << notes << '\n';
	return bad != 0;
}
