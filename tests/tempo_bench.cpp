// tempo_bench list.tsv : checks the tempo finder on songs with a known answer.
// Every line of the list: audio path, bpm, time of beat 0 (tab separated).
#include "../src/audiofile.h"
#include "../src/tempo.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

static void
report(const std::vector<TempoResult>& r, double bpm, double beat0, const std::string& path)
{
	int rank = 0;
	double off = 0., off16 = 0., ratio = 0., found = 0.;
	for (size_t i = 0; i < r.size() && !rank; i++)
		for (double k : { 1., 2., 0.5 })
			if (std::abs(r[i].bpm * k - bpm) < bpm * 0.0006) {
				rank = int(i) + 1;
				ratio = k;
				found = r[i].bpm;
				off = std::remainder(r[i].beat - beat0, 60. / std::max(bpm, found)) * 1000.;
				off16 = std::remainder(r[i].beat - beat0, 15. / bpm) * 1000.;
				break;
			}
	printf("%d\t%.3f\t%.4f\t%.2g\t%.1f\t%.1f\t%.2f\t%.3f/%.2f\t%s\n",
		   rank, bpm, found, ratio, off, off16, rank ? r[rank - 1].fitness : 0.,
		   r.empty() ? 0. : r[0].bpm, r.empty() ? 0. : r[0].fitness, path.c_str());
}

int
main(int argc, char** argv)
{
	std::ifstream in(argc > 1 ? argv[1] : "/dev/stdin");
	std::string line;
	while (std::getline(in, line)) {
		std::stringstream ss(line);
		std::string path, sb, so;
		std::getline(ss, path, '\t');
		std::getline(ss, sb, '\t');
		std::getline(ss, so, '\t');
		const double bpm = atof(sb.c_str()), beat0 = atof(so.c_str());
		AudioData a;
		std::string err;
		// tempo_bench list cachedir: keeps the onsets, to tune the finder fast
		if (argc > 2) {
			const auto key = std::string(argv[2]) + "/" +
							 std::to_string(std::hash<std::string>{}(path));
			std::vector<Onset> on;
			if (std::ifstream f(key); f) {
				Onset o;
				while (f >> o.time >> o.strength >> o.low)
					on.push_back(o);
			} else {
				if (!LoadAudioFile(path, a, err))
					continue;
				const auto m = a.mono();
				on = FindOnsets(m.data(), m.size(), a.rate);
				std::ofstream g(key);
				g.precision(9);
				for (const auto& o : on)
					g << o.time << ' ' << o.strength << ' ' << o.low << '\n';
			}
			report(FindTempo(on, 0., 1e9), bpm, beat0, path);
			continue;
		}
		auto t0 = std::chrono::steady_clock::now();
		if (!LoadAudioFile(path, a, err)) {
			printf("ERR\t%s\t%s\n", path.c_str(), err.c_str());
			continue;
		}
		const auto m = a.mono();
		auto t1 = std::chrono::steady_clock::now();
		const auto on = FindOnsets(m.data(), m.size(), a.rate);
		auto t2 = std::chrono::steady_clock::now();
		const auto r = FindTempo(on, 0., a.seconds());
		auto t3 = std::chrono::steady_clock::now();
		auto ms = [](auto x, auto y) {
			return std::chrono::duration<double, std::milli>(y - x).count();
		};
		// rank of the right tempo, half and double count as right
		int rank = 0;
		double off = 0., off16 = 0., ratio = 0., found = 0.;
		for (size_t i = 0; i < r.size() && !rank; i++)
			for (double k : { 1., 2., 0.5 })
				if (std::abs(r[i].bpm * k - bpm) < bpm * 0.0006) {
					rank = int(i) + 1;
					ratio = k;
					found = r[i].bpm;
					const double p = 60. / std::max(bpm, r[i].bpm);
					off = std::remainder(r[i].beat - beat0, p) * 1000.;
					off16 = std::remainder(r[i].beat - beat0, 15. / bpm) * 1000.;
					break;
				}
		printf("%d\t%.3f\t%.4f\t%.2g\t%.1f\t%.1f\t%.2f\t%.3f/%.2f\t%zu\t%.0f/%.0f/%.0f\t%.0fs\t%s\n",
			   rank, bpm, found, ratio, off, off16, rank ? r[rank - 1].fitness : 0.,
			   r.empty() ? 0. : r[0].bpm, r.empty() ? 0. : r[0].fitness, on.size(),
			   ms(t0, t1), ms(t1, t2), ms(t2, t3), a.seconds(), path.c_str());
		fflush(stdout);
	}
}
