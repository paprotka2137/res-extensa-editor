// Starting a chart from a sound file
#pragma once
#include "simfile.h"
#include <QDialog>

class QComboBox;
class QLabel;
class QLineEdit;
class QSpinBox;

// The game's Songs folder: the saved one, or the one this program lies next to
QString
FindSongsDir();
void
SaveSongsDir(const QString& dir);

class NewSongDialog : public QDialog
{
	Q_OBJECT
  public:
	NewSongDialog(const QString& audio, QWidget* parent = nullptr);
	QString chartPath() const { return path_; }
	const Simfile& file() const { return file_; }

  private:
	void setAudio(const QString& path);
	void refresh();
	void create();
	QString folder() const;

	QLineEdit *audio_, *title_, *artist_, *credit_;
	QComboBox *mode_, *diff_, *pack_, *where_;
	QSpinBox* meter_;
	QLabel* target_;
	QPushButton* ok_;
	QString path_;
	Simfile file_;
};

// "a/b:c" -> "a_b_c", safe as a file name on every system
QString
SafeName(QString s);

// The music of a chart: the file it names, or the only one that can be meant.
// Empty when there is none.
QString
MusicFile(const Simfile& f, const QString& chartPath);

// Saves in one go, so a full disk leaves the old file whole. A chart that is
// replaced is kept among the backups.
bool
WriteFile(const QString& path, const QByteArray& data, QString& error);
// a folder of the editor's own, made when needed
QString
DataDir(const char* sub);
