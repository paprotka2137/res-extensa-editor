#pragma once
#include <QColor>
#include <QIcon>
#include <QString>

// Colours of the game's Res Extensa theme and noteskin
namespace Style {
inline const QColor kBack(12, 12, 12);
inline const QColor kField(18, 18, 18);
inline const QColor kPanel(17, 17, 17);
inline const QColor kLine(34, 34, 34);
inline const QColor kLaneLine(38, 38, 38);
inline const QColor kMeasure(245, 245, 245);
inline const QColor kBeat(205, 205, 205);
inline const QColor kText(237, 237, 237);
inline const QColor kDim(130, 130, 130);
inline const QColor kLime(212, 255, 58);
inline const QColor kWhite(237, 237, 237);
inline const QColor kScratch(230, 40, 40);
inline const QColor kBlue(52, 120, 255);
inline const QColor kYellow(255, 214, 40);
inline const QColor kSelect(77, 195, 255);

QColor
quant(int q);
QString
sheet();
// up to `digits` decimals, without zeros at the end
QString
number(double v, int digits);
// drawn icons: pen brush select eraser tempo play pause note beat loop
// spectrum
QIcon
icon(const char* name, const QColor& color = kText);
} // namespace Style
