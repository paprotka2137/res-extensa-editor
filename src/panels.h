// The pages of the side bar
#pragma once
#include "canvas.h"
#include "document.h"
#include <QWidget>
#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;

class SyncPanel : public QWidget
{
	Q_OBJECT
  public:
	SyncPanel(Document* doc, Canvas* canvas, QWidget* parent = nullptr);
	void analysisReady();
	void songLoading();
	// for the tests and the menu
	void findBpm();
	void applyResult(int i);
	const std::vector<TempoResult>& results() const { return results_; }

  signals:
	void message(const QString& text);

  private:
	void refresh();
	void tap();

	Document* doc_;
	Canvas* canvas_;
	QPushButton* find_;
	QPushButton* apply_;
	QLabel* scope_;
	QSpinBox *min_, *max_;
	QListWidget* list_;
	QLabel* bpm_;
	QDoubleSpinBox* offset_;
	QCheckBox* onsets_;
	QPushButton* tap_;
	std::vector<TempoResult> results_;
	bool regionResults_ = false;
	std::vector<double> taps_;
	QElapsedTimer tapClock_;
	bool filling_ = false;
};

class TempoPanel : public QWidget
{
	Q_OBJECT
  public:
	TempoPanel(Document* doc, Canvas* canvas, QWidget* parent = nullptr);
	void editAt(int row);

  private:
	void refresh();
	void refreshList();
	int row() const;

	Document* doc_;
	Canvas* canvas_;
	QLabel* where_;
	QDoubleSpinBox* bpm_;
	QDoubleSpinBox* stop_;
	QPushButton* removeBpm_;
	QListWidget* list_;
	int shownRow_ = -1;
};

class SongPanel : public QWidget
{
	Q_OBJECT
  public:
	SongPanel(Document* doc, Canvas* canvas, QWidget* parent = nullptr);

  private:
	void refresh();
	void commitTag(const char* tag, const QString& value);
	QString pickFile(const QString& title, const QString& filter);

	Document* doc_;
	Canvas* canvas_;
	QVector<QPair<const char*, QLineEdit*>> edits_;
	QVector<QPushButton*> pickers_;
	QComboBox* rank_;
	QLineEdit* total_;
	QDoubleSpinBox *sampleStart_, *sampleLen_;
	bool filling_ = false;
};

class ChartPanel : public QWidget
{
	Q_OBJECT
  public:
	ChartPanel(Document* doc, Canvas* canvas, QWidget* parent = nullptr);
	void newChart(); // asks for the mode
	void duplicateChart();
	void deleteChart();

  private:
	void refresh();
	void refreshStats();

	Document* doc_;
	Canvas* canvas_;
	QListWidget* list_;
	QComboBox* diff_;
	QSpinBox* meter_;
	QLineEdit* name_;
	QLabel* stats_;
	QTimer* statsTimer_;
	bool filling_ = false;
};

// numbers about a chart, also used by the tests
struct ChartStats
{
	int notes = 0, holds = 0;
	double seconds = 0., avg = 0., peak = 0.;
};
ChartStats
StatsOf(const Chart& c, const Timing& t);
QString
ChartTitle(const Chart& c);
