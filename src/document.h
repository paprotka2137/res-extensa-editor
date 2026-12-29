// The open song: charts, undo, selection and the edits the tools are made of.
#pragma once
#include "patch.h"
#include "simfile.h"
#include <QObject>
#include <QSet>
#include <deque>

inline qint64
NoteKey(int row, int col)
{
	return qint64(row) * 256 + col;
}
inline qint64
NoteKey(const Note& n)
{
	return NoteKey(n.row, n.col);
}

class Document : public QObject
{
	Q_OBJECT
  public:
	enum Change
	{
		NotesChanged = 1,
		TimingChanged = 2,
		InfoChanged = 4,	// song or chart tags
		ChartsChanged = 8,	// list of charts, or another one was picked
		SelectionChanged = 16,
		RegionChanged = 32,
		FileChanged = 64,	// another file was opened
		Everything = 127,
	};

	explicit Document(QObject* parent = nullptr);

	const Simfile& file() const { return sf_; }
	const Timing& timing() const { return timing_; }
	bool isOpen() const { return open_; }
	QString path() const { return path_; }
	bool isDirty() const { return open_ && state_ != savedState_; }
	quint64 state() const { return state_; } // another number after every change

	void open(const Simfile& sf, const QString& path, bool dirty);
	void close();
	void setPath(const QString& p);
	void markSaved();

	int chartIndex() const { return chart_; }
	void setChartIndex(int i);
	bool hasChart() const { return chart_ >= 0 && chart_ < sf_.charts.size(); }
	const Chart& chart() const;
	const QVector<Note>& notes() const { return chart().notes; }
	int cols() const { return chart().cols; }

	// ---- edits. Everything between begin and commit is one undo step.
	void begin(const QString& label);
	void commit();
	void rollback();			// back to how it was at begin, step over
	void restart();				// back to how it was at begin, step goes on
	bool editing() const { return editing_; }
	// the notes as they were at begin()
	const QVector<Note>& notesBefore() const;

	bool canUndo() const { return shared_ ? !steps_.empty() : !undo_.empty(); }
	bool canRedo() const { return shared_ ? !undone_.empty() : !redo_.empty(); }
	QString undoLabel() const;
	QString redoLabel() const;
	void undo();
	void redo();

	// puts a note down and makes room for it: notes it lies on are removed, a
	// hold it lands in ends before it
	void insert(Note n);
	void insertMany(QVector<Note> add);
	void removeKeys(const QSet<qint64>& keys);
	void removeNoteAt(int index);
	void setNotes(QVector<Note> notes);
	// note whose head is there, or -1
	int find(int row, int col) const;
	// note that covers the row, head or hold body, or -1
	int covering(int row, int col) const;

	Simfile& edit(int what); // direct access inside begin/commit

	// ---- selection
	const QSet<qint64>& selection() const { return sel_; }
	void select(const QSet<qint64>& keys);
	void clearSelection() { select({}); }
	QVector<Note> selectedNotes() const;

	// ---- region (rows), empty when from >= to
	int regionFrom() const { return regFrom_; }
	int regionTo() const { return regTo_; }
	bool hasRegion() const { return regTo_ > regFrom_; }
	void setRegion(int from, int to);

	// ---- whole edits, each its own undo step
	void deleteSelection();
	void mirrorSelection(bool horizontal, bool vertical);
	void shiftSelection(int rows, int cols);
	void quantizeSelection(int quant);
	void convertSelection(NoteType type, int holdRows);
	// "full LN": every selected note is held until `gap` rows before the next
	// note of its lane; what has none there lasts to the end of the measure the
	// selection ends in. Returns the number of holds.
	int fillSelection(int gap);
	void swapHalves(); // for double modes: left side <-> right side
	QString copySelection() const;
	int paste(const QString& text, int row); // number of notes put down
	// the first line of the grid moves by this many rows, the notes stay with
	// the music
	void shiftGrid(int rows);
	// tempo times k with the notes staying with the music
	void scaleTempo(double k);
	void setBpmAt(int row, double bpm);
	void removeBpmAt(int row);
	void setStopAt(int row, double sec);
	void setOffset(double sec);
	// one tempo for the whole song, beat 0 at the given time
	void setTempo(double bpm, double beat0);
	// Tempo from a row on; the row is moved so that it falls on `beatTime`.
	// Tempo changes after it go away, except those at keepFrom or later.
	void setTempoFrom(int row, double bpm, double beatTime, int keepFrom);
	int addChart(const Chart& c);
	void removeChart(int i);

	// ---- charting together. The room puts everybody's patches in one order;
	// `agreed` is the song after all of them so far. What is on screen is that
	// plus the patches of this computer the room hasn't sent back yet, so
	// everyone ends up with the same song. Undo takes back only what was done
	// here.
	bool isShared() const { return shared_; }
	void startShared(); // the song as it is now
	void stopShared(); // it stays open as a song of one's own
	const Simfile& agreed() const { return agreed_; }
	// from the room: id is the one given to localPatch, or 0 for somebody else's
	void applyShared(const Patch& p, quint64 id);
	// the room's song after the connection was lost for a while
	void resync(const Simfile& agreed);
	// nobody else is left in the room: what is on screen is the song
	void takeOver();
	QVector<QPair<quint64, Patch>> waiting() const { return waiting_; }

  signals:
	void changed(int what);
	void localPatch(quint64 id, const Patch& p);

  private:
	struct State
	{
		Simfile sf;
		int chart;
		QSet<qint64> sel;
		QString label;
		quint64 id;
	};
	struct Step
	{
		QString label;
		Patch forth, back;
	};
	void apply(const State& s, int what);
	void touch(int what);
	void commitShared(int what);
	void send(const Patch& p);
	void rebase(int what);

	Simfile sf_;
	Timing timing_;
	QString path_;
	bool open_ = false;
	int chart_ = 0;
	QSet<qint64> sel_;
	int regFrom_ = 0, regTo_ = 0;
	std::deque<State> undo_, redo_;
	State before_;
	bool editing_ = false;
	int touched_ = 0;
	quint64 state_ = 1, savedState_ = 1, lastState_ = 1;

	bool shared_ = false;
	Simfile agreed_;
	QVector<QPair<quint64, Patch>> waiting_;
	std::deque<Step> steps_, undone_;
	quint64 lastPatch_ = 0;
	int late_ = 0; // changes that came in the middle of an edit
};
