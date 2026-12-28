#include "i18n.h"
#include "mainwindow.h"
#include "style.h"

#include <QApplication>
#include <QFontDatabase>
#include <QLocale>
#include <QSettings>
#include <QStyleFactory>
#include <QStyleHints>
#include <QTimer>
#include <algorithm>

int
main(int argc, char** argv)
{
	QApplication app(argc, argv);
	QCoreApplication::setOrganizationName("res-extensa");
	QCoreApplication::setApplicationName("res-extensa-editor");
	QCoreApplication::setApplicationVersion(EDITOR_VERSION);
	QGuiApplication::setApplicationDisplayName("Res Extensa Editor");
	QGuiApplication::setDesktopFileName("res-extensa-editor");
	QGuiApplication::setWindowIcon(QIcon(":/icon.png"));
	const QString lang = QSettings().value("language").toString();
	gPolish = lang.isEmpty() ? QLocale::system().language() == QLocale::Polish : lang == "pl";
	// numbers are written with a point, as in the chart files
	QLocale::setDefault(QLocale::c());
#if defined(Q_OS_WIN) && QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
	// the title bar is the system's; a white one would not go with the rest
	QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Dark);
#endif
	QApplication::setStyle(QStyleFactory::create("Fusion"));
	QFont f = QApplication::font();
	if (QFontDatabase::families().contains("Inter"))
		f.setFamily("Inter");
	f.setPointSizeF(std::clamp(f.pointSizeF(), 9., 11.));
	QApplication::setFont(f);
	app.setStyleSheet(Style::sheet());

	MainWindow w;
	w.show();
	const auto args = QCoreApplication::arguments();
	if (args.size() > 1)
		QTimer::singleShot(0, &w, [&w, p = args[1]] { w.openPath(p); });
	return app.exec();
}
