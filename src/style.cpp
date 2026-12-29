#include "style.h"

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

static void
initResources()
{
	Q_INIT_RESOURCE(ui); // the pictures lie in a static library
}

QColor
Style::quant(int q)
{
	switch (q) {
		case 4: return { 255, 86, 86 };
		case 8: return { 96, 140, 255 };
		case 12: return { 190, 100, 255 };
		case 16: return { 255, 214, 64 };
		case 24: return { 255, 120, 205 };
		case 32: return { 255, 156, 66 };
		case 48: return { 80, 220, 255 };
		case 64: return { 84, 240, 140 };
		default: return { 160, 160, 160 };
	}
}

QString
Style::number(double v, int digits)
{
	QString s = QString::number(v, 'f', digits);
	if (s.contains('.')) {
		while (s.endsWith('0'))
			s.chop(1);
		if (s.endsWith('.'))
			s.chop(1);
	}
	return s;
}

QIcon
Style::icon(const char* name, const QColor& color)
{
	const QString n = QString::fromLatin1(name);
	const int size = 48; // drawn on a 24 unit grid
	QPixmap pm(size, size);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.scale(size / 24., size / 24.);
	QPen pen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	QPainterPath a;
	if (n == "pen") {
		a.moveTo(4, 20);
		a.lineTo(5, 15.5);
		a.lineTo(16, 4.5);
		a.lineTo(19.5, 8);
		a.lineTo(8.5, 19);
		a.closeSubpath();
		a.moveTo(13.5, 7);
		a.lineTo(17, 10.5);
		p.drawPath(a);
	} else if (n == "brush") {
		// a run of notes, going up
		p.setBrush(color);
		p.setPen(Qt::NoPen);
		p.drawRect(QRectF(3, 17, 5, 3));
		p.drawRect(QRectF(8, 12.6, 5, 3));
		p.drawRect(QRectF(13, 8.2, 5, 3));
		p.drawRect(QRectF(18, 3.8, 3.5, 3));
	} else if (n == "wave") {
		// holds that make a "("
		p.setBrush(color);
		p.setPen(Qt::NoPen);
		p.drawRect(QRectF(3, 7, 3.6, 10));
		p.drawRect(QRectF(7.8, 4.6, 3.6, 4));
		p.drawRect(QRectF(7.8, 15.4, 3.6, 4));
		p.drawRect(QRectF(12.6, 3.2, 3.6, 3));
		p.drawRect(QRectF(12.6, 17.8, 3.6, 3));
		p.drawRect(QRectF(17.4, 2.4, 3.6, 2));
		p.drawRect(QRectF(17.4, 19.6, 3.6, 2));
	} else if (n == "select") {
		pen.setDashPattern({ 1.6, 2.2 });
		p.setPen(pen);
		p.drawRect(QRectF(4, 5, 16, 14));
	} else if (n == "eraser") {
		a.moveTo(9, 19);
		a.lineTo(4, 14);
		a.lineTo(13.5, 4.5);
		a.lineTo(20, 11);
		a.lineTo(12, 19);
		a.closeSubpath();
		a.moveTo(8.5, 9.5);
		a.lineTo(15, 16);
		a.moveTo(12, 19);
		a.lineTo(20, 19);
		p.drawPath(a);
	} else if (n == "tempo") {
		a.moveTo(8, 4);
		a.lineTo(16, 4);
		a.lineTo(19, 20);
		a.lineTo(5, 20);
		a.closeSubpath();
		a.moveTo(12, 16);
		a.lineTo(17.5, 6.5);
		p.drawPath(a);
	} else if (n == "play") {
		p.setBrush(color);
		a.moveTo(7, 4.5);
		a.lineTo(19, 12);
		a.lineTo(7, 19.5);
		a.closeSubpath();
		p.drawPath(a);
	} else if (n == "pause") {
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawRect(QRectF(6, 5, 4, 14));
		p.drawRect(QRectF(14, 5, 4, 14));
	} else if (n == "note") {
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		p.drawRect(QRectF(3, 9, 8, 5));
		p.setBrush(Qt::NoBrush);
		p.setPen(pen);
		p.drawArc(QRectF(8, 5, 9, 13), -55 * 16, 110 * 16);
		p.drawArc(QRectF(10, 2, 11, 19), -55 * 16, 110 * 16);
	} else if (n == "spectrum") {
		// sounds over time: louder squares are brighter
		p.setPen(Qt::NoPen);
		const int loud[4][4] = { { 1, 0, 2, 0 }, { 2, 1, 4, 1 }, { 4, 2, 3, 2 }, { 4, 4, 4, 3 } };
		for (int y = 0; y < 4; y++)
			for (int x = 0; x < 4; x++) {
				QColor c = color;
				c.setAlphaF(float(0.12 + 0.22 * loud[y][x]));
				p.setBrush(c);
				p.drawRect(QRectF(3.5 + x * 4.4, 3.5 + y * 4.4, 3.6, 3.6));
			}
	} else if (n == "beat") {
		p.drawLine(QPointF(4, 19), QPointF(4, 5));
		p.drawLine(QPointF(9.3, 19), QPointF(9.3, 12));
		p.drawLine(QPointF(14.6, 19), QPointF(14.6, 12));
		p.drawLine(QPointF(20, 19), QPointF(20, 12));
	} else if (n == "loop") {
		a.moveTo(5, 12);
		a.arcTo(QRectF(5, 7, 14, 10), 180, -150);
		p.drawPath(a);
		QPainterPath b;
		b.moveTo(19, 12);
		b.arcTo(QRectF(5, 7, 14, 10), 0, -150);
		p.drawPath(b);
		p.drawLine(QPointF(18.5, 5), QPointF(18.3, 9.4));
		p.drawLine(QPointF(5.5, 19), QPointF(5.7, 14.6));
	}
	p.end();
	pm.setDevicePixelRatio(2.);
	return QIcon(pm);
}

QString
Style::sheet()
{
	initResources();
	return QStringLiteral(R"(
* { outline: 0; }
QWidget { background: #111111; color: #ededed; }
QMenuBar { background: #0c0c0c; border-bottom: 1px solid #222222; padding: 2px 6px; }
QMenuBar::item { padding: 5px 10px; background: transparent; border-radius: 4px; }
QMenuBar::item:selected { background: #262626; }
QMenu { background: #161616; border: 1px solid #2c2c2c; padding: 5px; }
QMenu::item { padding: 6px 28px 6px 14px; border-radius: 4px; }
QMenu::item:selected { background: #2b2b2b; }
QMenu::item:disabled { color: #5a5a5a; }
QMenu::separator { height: 1px; background: #262626; margin: 5px 8px; }
QToolTip { background: #1c1c1c; color: #ededed; border: 1px solid #333333; padding: 5px; }
#bar { background: #0c0c0c; border-bottom: 1px solid #222222; }
#bar QLabel { background: transparent; color: #828282; }
#side { background: #111111; border-left: 1px solid #222222; }
#status { background: #0c0c0c; border-top: 1px solid #222222; }
#status QLabel { background: transparent; color: #a0a0a0; }
#head { color: #828282; font-weight: 600; padding-top: 6px; }
#hint { color: #828282; }
#big { font-size: 22px; font-weight: 700; }
QToolButton, QPushButton { background: #1b1b1b; border: 1px solid #2a2a2a;
  border-radius: 5px; padding: 6px 10px; }
QToolButton:hover, QPushButton:hover { background: #262626; border-color: #3a3a3a; }
QToolButton:pressed, QPushButton:pressed { background: #303030; }
QToolButton:checked, QPushButton:checked { background: #2b3208; border-color: #d4ff3a; }
QPushButton:disabled, QToolButton:disabled { color: #5a5a5a; background: #151515; }
QPushButton:focus, QToolButton:focus { border-color: #5c6b2a; }
QPushButton#accent { background: #d4ff3a; color: #0c0c0c; border-color: #d4ff3a;
  font-weight: 700; padding: 9px; }
QPushButton#accent:hover { background: #e2ff78; }
QPushButton#accent:disabled { background: #2b3208; color: #7d8a4a; border-color: #2b3208; }
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox { background: #0c0c0c;
  border: 1px solid #2a2a2a; border-radius: 5px; padding: 5px 7px;
  selection-background-color: #5c6b2a; }
QLineEdit:focus, QSpinBox:focus, QDoubleSpinBox:focus, QComboBox:focus { border-color: #8aa626; }
QSpinBox::up-button, QDoubleSpinBox::up-button, QSpinBox::down-button,
QDoubleSpinBox::down-button { width: 0px; border: 0; }
QComboBox::drop-down { border: 0; width: 22px; }
QComboBox::down-arrow { image: url(:/ui/arrow.png); width: 9px; height: 6px; }
QComboBox QAbstractItemView { background: #161616; border: 1px solid #2c2c2c;
  selection-background-color: #2b3208; selection-color: #ededed; }
QCheckBox { spacing: 8px; background: transparent; }
QCheckBox::indicator { width: 15px; height: 15px; border: 1px solid #3a3a3a;
  border-radius: 3px; background: #0c0c0c; }
QCheckBox::indicator:checked { background: #d4ff3a; border-color: #d4ff3a; }
QListWidget, QTreeWidget { background: #0c0c0c; border: 1px solid #222222; border-radius: 5px; }
QListWidget::item { padding: 6px 8px; border-bottom: 1px solid #181818; }
QListWidget::item:selected { background: #2b3208; color: #ededed; }
QListWidget::item:hover:!selected { background: #1b1b1b; }
QTabBar { background: #0c0c0c; }
QTabBar::tab { background: #0c0c0c; color: #828282; padding: 9px 9px; border: 0;
  border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: #ededed; border-bottom: 2px solid #d4ff3a; }
QTabBar::tab:hover:!selected { color: #cfcfcf; }
QScrollArea { border: 0; }
QScrollBar:vertical { background: #111111; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #333333; border-radius: 4px; min-height: 26px; }
QScrollBar::add-line, QScrollBar::sub-line { height: 0; width: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QSlider { background: transparent; }
QSlider::groove:horizontal { height: 4px; background: #2a2a2a; border-radius: 2px; }
QSlider::sub-page:horizontal { background: #8aa626; border-radius: 2px; }
QSlider::handle:horizontal { background: #ededed; width: 12px; margin: -4px 0; border-radius: 6px; }
QProgressBar { background: #0c0c0c; border: 0; height: 4px; }
QProgressBar::chunk { background: #d4ff3a; }
)");
}
