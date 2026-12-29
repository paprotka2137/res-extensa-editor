// Charts in memory, and reading and writing of .sm and .ssc files.
#pragma once
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
#include <memory>
#include <vector>

struct O2Source;

constexpr int kRowsPerBeat = 48; // same as the game
constexpr int kRowsPerMeasure = 192;

enum class NoteType : quint8
{
	Tap,
	Hold,
	Roll,
	Mine,
	Lift,
	Fake,
	Keysound, // 'K', plays by itself
};

struct Note
{
	int row = 0;
	int end = 0; // last row; the same as row for everything but holds and rolls
	int key = -1; // keysound number, kept as it was in the file
	quint8 col = 0;
	NoteType type = NoteType::Tap;

	bool isLong() const { return type == NoteType::Hold || type == NoteType::Roll; }
	bool operator==(const Note&) const = default;
	bool operator<(const Note& o) const
	{
		return row != o.row ? row < o.row : col < o.col;
	}
};

using Tags = QVector<QPair<QString, QString>>;

// One key mode the editor knows by name. Files with other modes open too, with
// plain lanes.
struct ChartStyle
{
	const char* id;	  // steps type in the file
	const char* name; // what the user sees
	int cols;
	// lane kinds from left to right: w white, b blue, y yellow, s scratch
	const char* lanes;
	// file column shown at each place, or null when they are in order
	const signed char* order;
};

const std::vector<ChartStyle>&
ChartStyles();
const ChartStyle*
FindStyle(const QString& id);

struct Chart
{
	QString stepsType = "kb7-single";
	QString description;
	QString difficulty = "Challenge";
	int meter = 1;
	QString radar = "0,0,0,0,0";
	int cols = 7;
	QVector<Note> notes; // sorted, one note per row and column
	Tags tags; // the other tags of an .ssc chart, values as in the file
	bool keysounds = false;
	int slotBits = 0; // in an .ojn: a bit for each difficulty it is stored as
	quint32 uid = 0; // names it while the song is open, see patch.h

	int noteCount() const; // what the player has to hit
	int holdCount() const;
};

struct BpmChange
{
	int row = 0;
	double bpm = 120.;
	bool operator==(const BpmChange&) const = default;
};

struct Pause
{
	int row = 0;
	double sec = 0.;
	bool operator==(const Pause&) const = default;
};

struct Simfile
{
	// every song tag in file order, values still escaped, so tags the editor
	// knows nothing about (#TOTAL, #JUDGERANK, ...) are saved back untouched
	Tags tags;
	double offset = 0.; // #OFFSET: beat 0 is at -offset seconds
	QVector<BpmChange> bpms{ { 0, 120. } };
	QVector<Pause> stops;
	QVector<Pause> delays;
	QVector<QPair<int, int>> warps; // row, length in rows
	QVector<Chart> charts;
	std::shared_ptr<const O2Source> o2; // set when the song came from an .ojn

	QString tag(const QString& name) const; // unescaped, "" when missing
	bool hasTag(const QString& name) const;
	void setTag(const QString& name, const QString& value);
	void removeTag(const QString& name);

	static Simfile createNew(const QString& title,
							 const QString& artist,
							 const QString& music);
	// false + error when the file can't be used; warnings are for the user
	bool load(const QString& path, QString& error, QStringList& warnings);
	bool parse(const QByteArray& data, bool ssc, QString& error, QStringList& warnings);
	QByteArray toBytes(bool ssc) const;
};

// Time <-> row for one song
class Timing
{
  public:
	Timing() { build(Simfile()); }
	explicit Timing(const Simfile& s) { build(s); }
	void build(const Simfile& s);
	double timeAt(double row) const; // when a note on that row is hit
	double rowAt(double time) const;
	double bpmAt(double row) const;

  private:
	struct Seg
	{
		double row;
		double arrive; // time the row is reached
		double note;   // time its notes are hit
		double leave;  // time the rows after it start moving
		double spr;	   // seconds per row after it
		double bpm;
	};
	std::vector<Seg> segs_;
};

QString
EscapeTag(const QString& s);
QString
UnescapeTag(const QString& s);

// lowest of the usual note values (4, 8, 12 ... 192) the row falls on
int
RowQuant(int row);

const QStringList&
Difficulties();
