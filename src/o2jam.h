// O2Jam charts: the notes are in an .ojn, up to three charts of one song, and
// the sounds in an .ojm next to it. Read the way Res Extensa reads them.
#pragma once
#include "audiofile.h"
#include "simfile.h"
#include <QByteArray>
#include <QMap>
#include <atomic>

// The three charts of a file are EX, NX and HX. In the game and in the editor
// they are Easy, Medium and Hard.
constexpr int kO2Slots = 3;
const char*
O2SlotName(int slot);
int
O2SlotOf(const QString& difficulty);
const QStringList&
O2Genres();

// A sound of the chart, from a note or by itself. The key is what Note::key
// holds for these charts: number, volume and pan, and which half of the bank.
struct O2Sound
{
	double time = 0.; // seconds, in the tempo the file was read with
	int key = 0;
	quint8 type = 0;	// 0 plain, 2 and 3 the ends of a long one
	quint8 channel = 9; // below 9 it belonged to a note
	int id() const { return (key & 0xffff) - 1 + (key >> 24 & 1) * 1000; }
};

// What a chart on screen keeps from the .ojn it came from, so that saving
// changes only what was edited. Never changed after reading.
struct O2Source
{
	QByteArray data;		// the whole file
	QString bank;			// path of the .ojm, empty when there is none
	QMap<int, int> samples; // number in the bank -> size in bytes
	int slotBits = 0;			// the charts that were read, a bit for each
	QMap<int, double> lengths; // measures that aren't 4/4, in measures
	QVector<O2Sound> sounds[kO2Slots];
	int level[kO2Slots] = {};
	Tags tags; // as they were read
	double offset = 0.;
	QVector<BpmChange> bpms;
	QVector<QPair<int, int>> warps;
	// the backing track: a big sample, started once
	int song = -1;
	double songAt = 0.;

	bool plays(const O2Sound& s) const
	{
		return !(s.channel > 8 && s.type == 3) && samples.contains(s.id());
	}
	int hardest() const;
};

// Charts of one file that share a tempo. The editor has one tempo for all
// charts of a song, so only one such group is open at a time.
struct O2Group
{
	int slotBits = 0;
	QString name; // "HX 76, NX 45"
};

// home: where the .ojm lies, when it isn't next to the file.
// slotBits: one of the charts to read, 0 for the hardest and all that share its
// tempo.
bool
ReadOjn(const QString& path,
		const QString& home,
		int slotBits,
		Simfile& out,
		QVector<O2Group>& groups,
		QString& error);

// The song the way it sounds: every sample at its time, from the first row on.
bool
MixO2(const O2Source& src, AudioData& out, std::string& error, const std::atomic<bool>* cancel = nullptr);

// Music for a chart that leaves the .ojn: the song's own .ogg when nothing else
// plays, or everything mixed into one. `at` is when it starts.
bool
O2Music(const O2Source& src, QByteArray& ogg, double& at, QString& error);
// the picture in the file, and its extension
QByteArray
O2Cover(const O2Source& src, QString& ext);

// One of the three charts of a file to be written
struct O2Slot
{
	const Chart* chart = nullptr; // null: nothing there
	bool keep = false;			  // or what the file had
	int level = 0;
};

struct O2Job
{
	O2Slot slot[kO2Slots];
	// for a file of its own; saving over the old one leaves these out
	int id = -1;
	QString bankName;
	int genre = -1;
	double seconds = 0.; // of the music
	QByteArray cover, thumb;
};

struct O2Report
{
	int dropped = 0; // mines and fakes
	int rolls = 0;
};

// Which chart goes where when an opened .ojn is saved
bool
PlanO2Save(const Simfile& f, O2Job& job, QString& error);
bool
WriteOjn(const Simfile& f, const O2Job& job, QByteArray& out, QString& error, O2Report* report = nullptr);
// a bank with nothing but the song in it
QByteArray
WriteOjm(const QByteArray& ogg, const QString& name);
