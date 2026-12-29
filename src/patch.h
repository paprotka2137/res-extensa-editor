// What one edit changed, so that people who chart together can send it to each
// other. A patch names notes by row and lane and charts by their number, not by
// place in a list: it also fits a song somebody else has changed meanwhile.
// Applying the same patches in the same order gives the same song everywhere.
#pragma once
#include "simfile.h"
#include <QJsonObject>
#include <QMap>
#include <optional>

struct ChartPatch
{
	quint32 uid = 0;
	QVector<QPair<int, int>> gone; // row, lane
	QVector<Note> put; // in order
	QJsonObject info; // the other fields that changed

	bool touchesNotes() const { return !gone.isEmpty() || !put.isEmpty(); }
	bool isEmpty() const { return !touchesNotes() && info.isEmpty(); }
};

struct Patch
{
	std::optional<double> offset;
	// row -> new value, nothing when it was removed
	QMap<int, std::optional<double>> bpms, stops, delays;
	QMap<int, std::optional<int>> warps;
	QVector<QPair<QString, std::optional<QString>>> tags; // escaped, as in the file
	QVector<ChartPatch> charts;
	QVector<QPair<int, Chart>> newCharts; // place in the list
	QVector<quint32> goneCharts;

	bool isEmpty() const;
	int changes() const; // Document::Change flags

	QJsonObject toJson() const;
	// false when it is not a patch; everything in it is checked, because it
	// comes from another computer
	static bool fromJson(const QJsonObject& o, Patch& p);
};

Patch
Diff(const Simfile& from, const Simfile& to);
void
Apply(Simfile& f, const Patch& p);

// the whole song; #MUSIC stays out of it, each computer has its own file name
QJsonObject
SongToJson(const Simfile& f);
bool
SongFromJson(const QJsonObject& o, Simfile& f);

quint32
NewChartUid();
