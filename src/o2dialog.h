// Export of a chart as an O2Jam song: o2ma<number>.ojn and .ojm
#pragma once
#include "document.h"
#include <QDialog>

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

class O2ExportDialog : public QDialog
{
	Q_OBJECT
  public:
	O2ExportDialog(const Document& doc, QWidget* parent = nullptr);
	// the .ojn that was written, after accept()
	QString path() const;
	QString note() const { return note_; } // what could not be kept

  private:
	void refresh();
	void write();

	const Document& doc_;
	QComboBox* chart_[3];
	QSpinBox* level_[3];
	QComboBox* genre_;
	QSpinBox* number_;
	QString dir_, note_;
	QLabel* target_;
	QPushButton* ok_;
};
