#pragma once
#include "analysis.h"
#include "canvas.h"
#include "document.h"
#include "panels.h"
#include "player.h"
#include "room.h"
#include <QMainWindow>
#include <memory>

class TogetherPanel;
class QActionGroup;
class QComboBox;
class QLabel;
class QProgressBar;
class QSlider;
class QStackedWidget;
class QTabBar;
class QToolButton;

class MainWindow : public QMainWindow
{
	Q_OBJECT
  public:
	MainWindow();
	~MainWindow() override;

	bool openPath(const QString& path); // chart or sound file
	bool save();
	bool saveAs();
	bool leaveOjn(QString path); // an .ojn becomes an .sm
	void exportOjn();

	Document* document() { return &doc_; }
	Canvas* canvas() { return canvas_; }
	SyncPanel* sync() { return sync_; }
	bool songReady() const { return canvas_->analysis() != nullptr; }
	void showPage(int i);
	void autosave(); // every now and then by itself

	// ---- charting with others
	Room* room() { return room_; }
	bool createRoom(const QString& name);
	bool joinRoom(const QString& code, const QString& name);

  protected:
	void closeEvent(QCloseEvent*) override;
	void dragEnterEvent(QDragEnterEvent*) override;
	void dropEvent(QDropEvent*) override;
	bool eventFilter(QObject*, QEvent*) override;

  private:
	void buildMenus();
	QWidget* buildBar();
	QWidget* buildSide();
	bool handleKey(QKeyEvent* e, bool down);
	bool openChart(const QString& path);
	void newFromAudio(const QString& audio);
	void loadMusic();
	void loadSpectrogram(); // when it is wanted and not there yet
	bool maybeSave();
	bool writeTo(const QString& path);
	bool bytesFor(const QString& path, QByteArray& data, QString& error) const;
	void addRecent(const QString& path);
	void refreshRecent();
	void refreshTitle();
	void refreshStatus();
	void refreshActions();
	void setRate(double r);
	void setVolume(int v);
	void applyVolumes();
	QString autosavePath(const QString& chart) const;
	void dropAutosave();
	void showHelp();
	void fullLn();
	void refreshTool();
	void fitBar();
	void say(const QString& text);
	void songArrived(); // from the room
	void openArrived();
	void showPlace(); // to the others

	Room* room_ = nullptr;
	TogetherPanel* together_ = nullptr;
	QString arrivedPath_, arrivedMusic_;
	quint64 askedAt_ = 0; // the state of the song when it was asked to be saved

	Document doc_;
	Player player_;
	Canvas* canvas_ = nullptr;
	SyncPanel* sync_ = nullptr;
	TempoPanel* tempo_ = nullptr;
	SongPanel* song_ = nullptr;
	ChartPanel* charts_ = nullptr;
	QTabBar* tabs_ = nullptr;
	QStackedWidget* pages_ = nullptr;
	QWidget* side_ = nullptr;
	QProgressBar* progress_ = nullptr;
	QToolButton* toolButtons_[6] = {};
	QToolButton *play_ = nullptr, *noteTick_ = nullptr, *beatTick_ = nullptr, *loop_ = nullptr,
				*spectrumButton_ = nullptr;
	QComboBox *snap_ = nullptr, *rate_ = nullptr, *type_ = nullptr;
	QComboBox *waveShape_ = nullptr, *waveRows_ = nullptr, *waveFill_ = nullptr;
	QSlider *volume_ = nullptr, *tickVolume_ = nullptr;
	QLabel *place_ = nullptr, *message_ = nullptr, *info_ = nullptr;
	QTimer messageTimer_, autosaveTimer_;
	QMenu* recent_ = nullptr;
	QAction *undo_ = nullptr, *redo_ = nullptr;
	QList<QAction*> needSelection_, needFile_;
	QAction *downscroll_ = nullptr, *timeBased_ = nullptr, *waveform_ = nullptr, *spectrogram_ = nullptr,
			*strips_[Canvas::kStrips] = {},
			*rhythm_ = nullptr, *minimap_ = nullptr, *sideAction_ = nullptr;
	int regionAnchor_ = -1;
	quint64 loadId_ = 0;
	std::shared_ptr<std::atomic<bool>> cancel_;
	QWidget* bar_ = nullptr;
	QList<QLabel*> barLabels_;
	std::vector<QThread*> loaders_;
	std::shared_ptr<const AudioData> audio_; // what is loaded now
	quint64 spectrogramId_ = 0; // the load it was made for
	bool autosavePending_ = false;
};
