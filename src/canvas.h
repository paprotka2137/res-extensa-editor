// The note field: draws the chart and turns the mouse into edits.
#pragma once
#include "analysis.h"
#include "document.h"
#include "patterns.h"
#include "player.h"
#include "spectrogram.h"
#include <QElapsedTimer>
#include <QPixmap>
#include <QTimer>
#include <QWidget>
#include <memory>

class Room;

class Canvas : public QWidget
{
	Q_OBJECT
  public:
	enum class Tool
	{
		Pen,
		Brush,
		Wave,
		Select,
		Eraser,
		Tempo,
	};

	Canvas(Document* doc, Player* player, QWidget* parent = nullptr);

	void setAnalysis(std::shared_ptr<const Analysis> a);
	const Analysis* analysis() const { return analysis_.get(); }
	void setSpectrogram(std::shared_ptr<const Spectrogram> s);
	const Spectrogram* spectrogram() const { return spectrogram_.get(); }

	Tool tool() const { return tool_; }
	void setTool(Tool t);
	int snap() const { return snap_; }
	void setSnap(int quant);
	void stepSnap(int dir);
	NoteType noteType() const { return noteType_; }
	void setNoteType(NoteType t);

	const WaveStyle& waveStyle() const { return wave_; }
	void setWaveStyle(const WaveStyle& w);

	double now() const { return now_; }
	double targetTime() const { return target_; }
	int cursorRow() const; // the playhead on the snap grid
	double cursorRowExact() const;
	void seek(double time, bool smooth = true);
	void seekRow(double row) { seek(doc_->timing().timeAt(row)); }
	void stepRows(int dir, double rows); // to the next line of a grid
	double songEnd() const;

	bool isPlaying() const { return player_->playing(); }
	void togglePlay();
	void stopPlay(bool back);

	double zoom() const { return pps_; }
	void setZoom(double pps);

	// strips beside the lanes: they can be dragged to any side and resized
	enum
	{
		WaveStrip,
		SpectrumStrip,
		kStrips,
	};
	struct Strip
	{
		bool on = false;
		bool left = false;
		int gap = 0; // from the lanes, or from the measure numbers
		int width = 150;
	};
	struct View
	{
		bool downscroll = true;
		bool timeBased = true;
		bool waveform = true;
		bool spectrogram = false; // in place of the waveform
		bool onsets = false;
		bool colorByRhythm = false;
		bool minimap = true;
		int laneWidth = 54;
		Strip strips[kStrips] = { { true, false }, { false, true } };
		int inner = WaveStrip; // nearer to the lanes when both are on one side
		bool wantsSpectrogram() const { return spectrogram || strips[SpectrumStrip].on; }
		bool loop = false;
	};
	const View& view() const { return view_; }
	void setView(const View& v);

	// keyboard charting: lane keys pressed and released
	void laneKey(int col, bool down);

	void selectRegionNotes();
	// where a row and column are on the screen; for the tests
	QPointF pointAt(double row, int col) const;
	QRectF stripRect(int strip) const; // empty when it is off
	int snapRow(double row, bool fine = false) const;

	// the people of a room: their cursors, playheads and what they change
	void setRoom(const Room* room);
	// row and lane under the mouse; false when it isn't over the lanes
	bool pointer(double& row, double& lane) const;

  signals:
	void pointed(); // the mouse moved
	void toolChanged();
	void snapChanged();
	void zoomChanged();
	void moved();
	void playChanged();
	void viewChanged();
	void tempoEditRequested(int row);

  protected:
	void paintEvent(QPaintEvent*) override;
	void mousePressEvent(QMouseEvent*) override;
	void mouseMoveEvent(QMouseEvent*) override;
	void mouseReleaseEvent(QMouseEvent*) override;
	void mouseDoubleClickEvent(QMouseEvent*) override;
	void wheelEvent(QWheelEvent*) override;
	void leaveEvent(QEvent*) override;
	void resizeEvent(QResizeEvent*) override;

  private:
	enum class Drag
	{
		None,
		Pan,
		NewNote,
		MoveNotes,
		ResizeTail,
		BoxSelect,
		Erase,
		Brush,
		Wave,
		Minimap,
		Region,
		TempoLine,
		StripMove,
		StripResize,
	};
	struct Hit
	{
		int index = -1;
		bool tail = false;
	};
	struct Held
	{
		int col, row, end;
		double time;
		bool down;
	};

	void tick();
	void wake(); // starts the frame timer when there is something to animate
	void onDocChanged(int what);
	void rebuildTicks();

	// geometry
	void layoutLanes();
	void layoutStrips(); // after the lanes have their place
	int stripAt(QPointF p) const; // or -1
	bool onStripEdge(int strip, QPointF p) const; // the edge away from the lanes
	double stripsEnd(bool left) const; // where the last one on that side ends
	double yOfTime(double t) const;
	double timeOfY(double y) const;
	double yOfRow(double row) const;
	double rowOfY(double y) const;
	double pxPerRow() const; // row based view
	int colOfX(double x, bool clamp = false) const;
	int laneOf(int col) const; // place on the screen of a file column
	double noteHeight() const;
	Hit hitNote(QPointF p) const;
	int hitTempoEvent(QPointF p) const; // row, or -1
	struct Chip
	{
		int row;
		QRectF rect;
		QString text;
		bool stop;
	};
	std::vector<Chip> visibleChips() const;

	// painting
	// as high as the window, filled with the colour of the field
	QImage& backImage(QImage& img, double w);
	void paintWave(QPainter& p, QImage& img, double x, const QRgb (&colours)[3]);
	void paintStrip(QPainter& p, int strip);
	void paintSpectrogram(QPainter& p, QImage& img, double x, bool bright);
	void paintGrid(QPainter& p);
	void paintNotes(QPainter& p);
	void paintNote(QPainter& p, const Note& n, bool selected, double alpha);
	void paintGhost(QPainter& p);
	void paintMinimap(QPainter& p);
	void paintChips(QPainter& p);
	void paintFlashes(QPainter& p);
	void paintPeople(QPainter& p);
	QColor laneColor(int col) const;

	// dragging
	void updateDrag(bool moved);
	void endDrag();
	void eraseAlong(QPointF from, QPointF to);
	void brushAlong(double fromRow, double fromX, double toRow, double toX);
	QVector<Note> waveAt(QPointF from, double fromRow, QPointF to, double toRow) const;
	SweepSize sweepNow() const;
	void refreshHeld();
	void updateCursor();

	Document* doc_;
	Player* player_;
	std::shared_ptr<const Analysis> analysis_;
	std::shared_ptr<const Spectrogram> spectrogram_;
	View view_;
	Tool tool_ = Tool::Pen;
	NoteType noteType_ = NoteType::Tap;
	WaveStyle wave_;
	SweepSize sweep_; // the last one drawn, the next click makes the same
	int snap_ = 16;
	double pps_ = 520.;
	double now_ = 0., target_ = 0., playStart_ = 0.;
	QTimer timer_;
	QElapsedTimer clock_;
	QTimer tickTimer_;

	double lane_ = 54.; // width of a lane as drawn
	std::vector<double> laneX_, laneW_;
	std::vector<int> laneCol_, colLane_;
	double fieldX_ = 0., fieldW_ = 0., recY_ = 0.;
	double stripX_[kStrips] = {}, stripW_[kStrips] = {}; // no width: it is off
	int strip_ = 0; // the one the mouse holds, and where
	double stripGrab_ = 0.;

	QPointF mouse_{ -1, -1 };
	bool hover_ = false;
	Qt::KeyboardModifiers mods_;
	Drag drag_ = Drag::None;
	QPointF press_;
	double pressRow_ = 0.;
	bool dragMoved_ = false;
	bool stretch_ = false; // tempo tool: change the tempo, not the offset
	QElapsedTimer pressClock_;
	Note grabbed_;
	QSet<qint64> dragSel_, baseSel_;
	double lastRow_ = 0.;
	QPointF lastPos_;
	int newCol_ = 0;
	std::vector<Held> held_;
	bool heldEditing_ = false;

	const Room* room_ = nullptr;
	// where people are drawn: they glide to where they are
	struct Seen
	{
		int id;
		double time, row, lane;
	};
	std::vector<Seen> seen_;
	bool followPeople(double dt); // true while somebody moves
	// notes somebody else has just put down
	struct Flash
	{
		int row, end, col;
		QColor color;
		qint64 until;
	};
	std::vector<Flash> flashes_;
	QElapsedTimer flashClock_;

	QImage backImg_, stripImg_[kStrips];
	QPixmap map_;
	bool mapDirty_ = true;
};
