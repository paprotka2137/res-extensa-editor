// The "Together" page of the side panel: rooms for charting with other people
#pragma once
#include "canvas.h"
#include "room.h"
#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

class TogetherPanel : public QWidget
{
	Q_OBJECT
  public:
	TogetherPanel(Document* doc, Canvas* canvas, Room* room, QWidget* parent = nullptr);
	void setMusicPart(double part); // of the download, 0..1

  signals:
	void createAsked(const QString& name);
	void joinAsked(const QString& code, const QString& name);
	void message(const QString& text);

  private:
	void refresh();
	void refreshPlaces();
	QString name();
	void join();
	void goTo(int id);

	Document* doc_;
	Canvas* canvas_;
	Room* room_;
	QWidget *out_, *in_;
	QLineEdit *name_, *typed_;
	QPushButton *create_, *join_, *go_, *copy_;
	QLabel *code_, *state_, *hint_, *peopleHead_;
	QListWidget* people_;
	double part_ = -1.;
	QTimer places_;
};
