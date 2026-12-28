#include "newsong.h"
#include "audiofile.h"
#include "i18n.h"

#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProcess>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>

QString
FindSongsDir()
{
	const QString saved = QSettings().value("songsDir").toString();
	if (!saved.isEmpty() && QDir(saved).exists())
		return saved;
	QDir d(QCoreApplication::applicationDirPath());
	for (int i = 0; i < 6; i++) {
		if (d.exists("Songs") && d.exists("Themes"))
			return d.absoluteFilePath("Songs");
		if (!d.cdUp())
			break;
	}
	return {};
}

void
SaveSongsDir(const QString& dir)
{
	QSettings().setValue("songsDir", dir);
}

QString
SafeName(QString s)
{
	static const QRegularExpression bad("[\\\\/:*?\"<>|\\x00-\\x1f]");
	s.replace(bad, "_");
	// Windows drops dots and spaces at the end, and keeps some names for itself
	static const QRegularExpression taken("^(con|prn|aux|nul|com[0-9]|lpt[0-9])(\\.|$)", QRegularExpression::CaseInsensitiveOption);
	s = s.trimmed().left(100);
	while (s.endsWith('.') || s.endsWith(' '))
		s.chop(1);
	if (s.contains(taken))
		s.prepend('_');
	return s;
}

QString
DataDir(const char* sub)
{
	const QString d =
	  QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + '/' + sub;
	QDir().mkpath(d);
	return d;
}

QString
MusicFile(const Simfile& f, const QString& chartPath)
{
	const QDir dir(QFileInfo(chartPath).absolutePath());
	const QString music = f.tag("MUSIC").trimmed();
	if (!music.isEmpty() && QFileInfo(dir.absoluteFilePath(music)).isFile())
		return dir.absoluteFilePath(music);
	// names that differ only in case, then any sound file in the folder
	const auto files = dir.entryList({ "*.mp3", "*.ogg", "*.wav" }, QDir::Files);
	for (const auto& n : files)
		if (n.compare(music, Qt::CaseInsensitive) == 0)
			return dir.absoluteFilePath(n);
	return files.size() == 1 ? dir.absoluteFilePath(files[0]) : QString();
}

bool
WriteFile(const QString& path, const QByteArray& data, QString& error)
{
	const QFileInfo info(path);
	static const QStringList charts{ "sm", "ssc", "ojn" };
	// the version that is about to be replaced is kept for a while
	if (info.isFile() && charts.contains(info.suffix().toLower())) {
		const QString dir = DataDir("backups");
		const QString key =
		  QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Md5).toHex().left(8));
		const QString base = SafeName(info.completeBaseName()).left(60) + '-' + key;
		QFile::copy(path,
					dir + '/' + base + '-' + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss") + '.' +
					  info.suffix());
		auto old = QDir(dir).entryList({ "*-" + key + "-*" }, QDir::Files, QDir::Name);
		while (old.size() > 20)
			QFile::remove(dir + '/' + old.takeFirst());
	}
	QSaveFile f(path);
	f.setDirectWriteFallback(true);
	if (f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit())
		return true;
	error = f.errorString();
	return false;
}

NewSongDialog::NewSongDialog(const QString& audio, QWidget* parent)
  : QDialog(parent)
{
	setWindowTitle(T("Nowy chart", "New chart"));
	setMinimumWidth(560);
	auto* f = new QFormLayout(this);
	f->setContentsMargins(18, 18, 18, 18);
	f->setVerticalSpacing(10);
	f->setHorizontalSpacing(14);
	f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	QSettings s;

	audio_ = new QLineEdit;
	audio_->setReadOnly(true);
	auto* pick = new QPushButton(T("Wybierz…", "Browse…"));
	auto* row = new QHBoxLayout;
	row->setSpacing(8);
	row->addWidget(audio_);
	row->addWidget(pick);
	f->addRow(T("Plik muzyki", "Music file"), row);
	title_ = new QLineEdit;
	artist_ = new QLineEdit;
	credit_ = new QLineEdit(s.value("credit").toString());
	f->addRow(T("Tytuł", "Title"), title_);
	f->addRow(T("Artysta", "Artist"), artist_);
	f->addRow(T("Autor chartu", "Charter"), credit_);
	mode_ = new QComboBox;
	for (const auto& st : ChartStyles())
		mode_->addItem(st.name, st.id);
	diff_ = new QComboBox;
	diff_->addItems(Difficulties());
	diff_->setCurrentText("Challenge");
	meter_ = new QSpinBox;
	meter_->setRange(0, 999);
	meter_->setValue(1);
	auto* chart = new QHBoxLayout;
	chart->setSpacing(8);
	chart->addWidget(mode_, 2);
	chart->addWidget(diff_, 2);
	chart->addWidget(new QLabel(T("poziom", "level")));
	chart->addWidget(meter_, 1);
	f->addRow("Chart", chart);

	where_ = new QComboBox;
	const QString songs = FindSongsDir();
	if (!songs.isEmpty())
		where_->addItem(T("W grze, w folderze Songs", "In the game's Songs folder"), "game");
	where_->addItem(T("Obok pliku muzyki", "Next to the music file"), "here");
	f->addRow(T("Zapisz", "Save"), where_);
	pack_ = new QComboBox;
	pack_->setEditable(true);
	if (!songs.isEmpty())
		for (const auto& d : QDir(songs).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
			// the converted BMS folders are rebuilt by their tool
			if (!d.startsWith("BMS2SM"))
				pack_->addItem(d);
	pack_->setCurrentText(s.value("pack", T("Moje charty", "My charts")).toString());
	f->addRow("Pack", pack_);
	target_ = new QLabel;
	target_->setObjectName("hint");
	target_->setWordWrap(true);
	f->addRow(target_);

	auto* box = new QDialogButtonBox;
	ok_ = box->addButton(T("Utwórz", "Create"), QDialogButtonBox::AcceptRole);
	ok_->setObjectName("accent");
	box->addButton(T("Anuluj", "Cancel"), QDialogButtonBox::RejectRole);
	f->addRow(box);

	connect(pick, &QPushButton::clicked, this, [this] {
		const QString p = QFileDialog::getOpenFileName(
		  this,
		  T("Plik muzyki", "Music file"),
		  QFileInfo(audio_->text()).absolutePath(),
		  T("Muzyka", "Music") + " (*.mp3 *.ogg *.wav *.flac *.m4a *.opus *.aac *.wma)");
		if (!p.isEmpty())
			setAudio(p);
	});
	connect(box, &QDialogButtonBox::accepted, this, &NewSongDialog::create);
	connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(title_, &QLineEdit::textChanged, this, &NewSongDialog::refresh);
	connect(pack_, &QComboBox::editTextChanged, this, &NewSongDialog::refresh);
	connect(where_, &QComboBox::currentIndexChanged, this, &NewSongDialog::refresh);
	setAudio(audio);
}

void
NewSongDialog::setAudio(const QString& path)
{
	audio_->setText(path);
	// "Artist - Title"
	QString base = QFileInfo(path).completeBaseName();
	static const QRegularExpression junk("\\s*\\[[\\w-]{11}\\]$"); // youtube ids
	base.remove(junk);
	const int dash = int(base.indexOf(" - "));
	if (dash > 0) {
		artist_->setText(base.left(dash).trimmed());
		title_->setText(base.mid(dash + 3).trimmed());
	} else
		title_->setText(base.trimmed());
	refresh();
}

QString
NewSongDialog::folder() const
{
	if (where_->currentData().toString() == "here")
		return QFileInfo(audio_->text()).absolutePath();
	const QString pack = SafeName(pack_->currentText());
	const QString name = SafeName(title_->text());
	if (pack.isEmpty() || name.isEmpty())
		return {};
	const QString base = FindSongsDir() + '/' + pack + '/' + name;
	QString d = base;
	for (int i = 2; QDir(d).exists(); i++)
		d = base + QStringLiteral(" (%1)").arg(i);
	return d;
}

void
NewSongDialog::refresh()
{
	const bool game = where_->currentData().toString() == "game";
	pack_->setEnabled(game);
	const QString dir = folder();
	const bool ok = !dir.isEmpty() && !SafeName(title_->text()).isEmpty() &&
					QFileInfo::exists(audio_->text());
	ok_->setEnabled(ok);
	if (!ok) {
		target_->setText(T("Wybierz plik muzyki i podaj tytuł.",
						   "Pick a music file and give a title."));
		return;
	}
	QString t = dir + '/' + SafeName(title_->text()) + ".sm";
	if (!GameReadsAudio(audio_->text().toStdString()))
		t += "\n" + T("Gra nie czyta tego formatu, więc muzyka zostanie zamieniona na OGG.",
					  "The game can't read this format, so the music will be converted to OGG.");
	target_->setText(t);
}

void
NewSongDialog::create()
{
	const QString src = audio_->text();
	const QString dir = folder();
	const QString name = SafeName(title_->text());
	const QString path = dir + '/' + name + ".sm";
	auto fail = [&](const QString& why) {
		QMessageBox::warning(this, windowTitle(), why);
	};
	if (QFileInfo::exists(path)) {
		fail(T("Ten chart już istnieje:\n%1", "This chart already exists:\n%1").arg(path));
		return;
	}
	if (!QDir().mkpath(dir)) {
		fail(T("Nie można utworzyć folderu:\n%1", "Can't create the folder:\n%1").arg(dir));
		return;
	}
	// these mean something in chart files
	static const QRegularExpression special("[;:#\\\\]");
	QString music = QFileInfo(src).fileName();
	if (where_->currentData().toString() == "game")
		music.replace(special, "_");
	if (GameReadsAudio(src.toStdString())) {
		const QString dest = dir + '/' + music;
		if (QFileInfo(src).absoluteFilePath() != QFileInfo(dest).absoluteFilePath() &&
			!QFile::exists(dest) && !QFile::copy(src, dest)) {
			fail(T("Nie udało się skopiować muzyki.", "The music could not be copied."));
			return;
		}
	} else {
		const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
		if (ffmpeg.isEmpty()) {
			fail(T("Do zamiany tego formatu potrzebny jest program ffmpeg. Użyj pliku mp3, ogg "
				   "albo wav.",
				   "Converting this format needs ffmpeg. Use an mp3, ogg or wav file."));
			return;
		}
		music = QFileInfo(src).completeBaseName().replace(special, "_") + ".ogg";
		QProcess p;
		const bool there = QFile::exists(dir + '/' + music); // converted earlier, used as it is
		QApplication::setOverrideCursor(Qt::WaitCursor);
		if (!there)
			p.start(ffmpeg,
				{ "-v", "error", "-n", "-i", src, "-vn", "-map_metadata", "-1", "-c:a",
				  "libvorbis", "-q:a", "7", dir + '/' + music });
		const bool done = there || (p.waitForFinished(300000) && p.exitCode() == 0);
		QApplication::restoreOverrideCursor();
		if (!done) {
			p.kill();
			p.waitForFinished(2000);
			QFile::remove(dir + '/' + music); // half a file
			fail(T("Zamiana na OGG nie powiodła się:\n%1", "Converting to OGG failed:\n%1")
				   .arg(QString::fromLocal8Bit(p.readAllStandardError()).left(500)));
			return;
		}
	}
	QSettings s;
	s.setValue("credit", credit_->text());
	s.setValue("pack", pack_->currentText());

	file_ = Simfile::createNew(title_->text(), artist_->text(), music);
	file_.setTag("CREDIT", credit_->text());
	auto& c = file_.charts[0];
	c.stepsType = mode_->currentData().toString();
	c.cols = FindStyle(c.stepsType)->cols;
	c.difficulty = diff_->currentText();
	c.meter = meter_->value();
	path_ = path;
	accept();
}
