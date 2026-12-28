#include "o2dialog.h"
#include "i18n.h"
#include "newsong.h"
#include "o2jam.h"
#include "panels.h"

#include <QApplication>
#include <QBuffer>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <algorithm>

namespace {

constexpr int kFirstNumber = 10001; // O2Jam's own songs are far below

QString
MemoryKey(const QString& chart)
{
	return "o2export/" + QString::fromLatin1(QCryptographicHash::hash(chart.toUtf8(), QCryptographicHash::Md5).toHex());
}

// the part of a picture that fills w x h
QImage
Fill(const QImage& i, int w, int h)
{
	const QImage s = i.scaled(w, h, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
	QImage out(w, h, QImage::Format_RGB888);
	out.fill(Qt::black);
	QPainter p(&out);
	p.drawImage((w - s.width()) / 2, (h - s.height()) / 2, s);
	return out;
}

QByteArray
Pack(const QImage& i, const char* format, int quality)
{
	QBuffer b;
	b.open(QIODevice::WriteOnly);
	i.save(&b, format, quality);
	return b.data();
}

} // namespace

O2ExportDialog::O2ExportDialog(const Document& doc, QWidget* parent)
  : QDialog(parent)
  , doc_(doc)
{
	setWindowTitle(T("Eksport do O2Jam", "Export to O2Jam"));
	setMinimumWidth(560);
	auto* f = new QFormLayout(this);
	f->setContentsMargins(18, 18, 18, 18);
	f->setVerticalSpacing(10);
	f->setHorizontalSpacing(14);
	f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

	// easy to hard, only what O2Jam can hold
	const auto& charts = doc.file().charts;
	std::vector<int> v;
	for (int i = 0; i < charts.size(); i++)
		if (charts[i].stepsType == "kb7-single" && charts[i].noteCount() > 0)
			v.push_back(i);
	std::stable_sort(v.begin(), v.end(), [&](int a, int b) {
		const auto x = Difficulties().indexOf(charts[a].difficulty), y = Difficulties().indexOf(charts[b].difficulty);
		return x != y ? x < y : charts[a].meter < charts[b].meter;
	});
	const int n = int(v.size());
	// one chart is stored three times, the way O2Jam songs do it
	int start[3] = { -1, -1, -1 };
	if (n > 0) {
		start[2] = v[size_t(n - 1)];
		start[1] = v[size_t(std::max(0, n - 2))];
		start[0] = v[size_t(std::max(0, n - 3))];
	}
	if (doc.file().o2)
		for (int i = 0; i < 3; i++) {
			start[i] = -1;
			for (int c = 0; c < charts.size(); c++)
				if (charts[c].slotBits & 1 << i)
					start[i] = c;
		}
	for (int i = 0; i < 3; i++) {
		chart_[i] = new QComboBox;
		chart_[i]->addItem(T("pusty", "empty"), -1);
		for (const int c : v)
			chart_[i]->addItem(ChartTitle(charts[c]) + "  ·  " + T("nut: %1", "notes: %1").arg(charts[c].noteCount()), c);
		level_[i] = new QSpinBox;
		level_[i]->setRange(0, 999);
		chart_[i]->setCurrentIndex(std::max(0, chart_[i]->findData(start[i])));
		auto level = [this, i, &charts] {
			const int c = chart_[i]->currentData().toInt();
			level_[i]->setEnabled(c >= 0);
			if (c >= 0) {
				const auto& src = doc_.file().o2;
				const bool stored = src && charts[c].slotBits & 1 << i && O2SlotOf(charts[c].difficulty) != i;
				level_[i]->setValue(stored ? src->level[i] : charts[c].meter);
			}
			if (target_)
				refresh();
		};
		target_ = nullptr;
		level();
		connect(chart_[i], &QComboBox::activated, this, level);
		auto* row = new QHBoxLayout;
		row->setSpacing(8);
		row->addWidget(chart_[i], 1);
		row->addWidget(new QLabel(T("poziom", "level")));
		row->addWidget(level_[i]);
		f->addRow(O2SlotName(i), row);
	}
	genre_ = new QComboBox;
	genre_->addItems(O2Genres());
	genre_->setCurrentText("Etc");
	for (const auto& g : O2Genres())
		if (g.compare(doc.file().tag("GENRE").trimmed(), Qt::CaseInsensitive) == 0)
			genre_->setCurrentText(g);
	f->addRow(T("Gatunek", "Genre"), genre_);

	QSettings s;
	number_ = new QSpinBox;
	number_->setRange(1, 999999);
	number_->setToolTip(T("Numer utworu w O2Jam, z niego bierze się nazwa pliku",
						  "The number of the song in O2Jam, the file is named after it"));
	dir_ = s.value("o2export/dir").toString();
	if (dir_.isEmpty() || !QDir(dir_).exists()) {
		// the pack the song is in: Res Extensa reads .ojn files lying in a pack
		const QDir song = QFileInfo(doc.path()).absoluteDir();
		dir_ = song.absolutePath();
		if (!doc.file().o2 && QFileInfo(dir_).dir() != QDir(FindSongsDir()))
			dir_ = QFileInfo(dir_).absolutePath();
	}
	const QFileInfo last(s.value(MemoryKey(doc.path())).toString());
	if (last.exists()) { // exported before: the same place again
		dir_ = last.absolutePath();
		number_->setValue(last.completeBaseName().mid(4).toInt());
	} else {
		int id = std::max(kFirstNumber, s.value("o2export/next", kFirstNumber).toInt());
		while (QFileInfo::exists(QStringLiteral("%1/o2ma%2.ojn").arg(dir_).arg(id)))
			id++;
		number_->setValue(id);
	}
	f->addRow(T("Numer utworu", "Song number"), number_);
	auto* pick = new QPushButton(T("Zmień folder…", "Change folder…"));
	target_ = new QLabel;
	target_->setObjectName("hint");
	target_->setWordWrap(true);
	f->addRow(target_);

	auto* box = new QDialogButtonBox;
	ok_ = box->addButton(T("Eksportuj", "Export"), QDialogButtonBox::AcceptRole);
	ok_->setObjectName("accent");
	box->addButton(pick, QDialogButtonBox::ActionRole);
	box->addButton(T("Anuluj", "Cancel"), QDialogButtonBox::RejectRole);
	f->addRow(box);
	connect(number_, &QSpinBox::valueChanged, this, &O2ExportDialog::refresh);
	connect(pick, &QPushButton::clicked, this, [this] {
		const QString d = QFileDialog::getExistingDirectory(this, T("Folder na .ojn i .ojm", "Folder for the .ojn and .ojm"), dir_);
		if (!d.isEmpty()) {
			dir_ = d;
			refresh();
		}
	});
	connect(box, &QDialogButtonBox::accepted, this, &O2ExportDialog::write);
	connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
	refresh();
}

QString
O2ExportDialog::path() const
{
	return QStringLiteral("%1/o2ma%2.ojn").arg(dir_).arg(number_->value());
}

void
O2ExportDialog::refresh()
{
	bool any = false;
	for (const auto* c : chart_)
		any = any || c->currentData().toInt() >= 0;
	ok_->setEnabled(any);
	if (chart_[0]->count() == 1) {
		target_->setText(T("O2Jam zna tylko 7K, a w tym utworze nie ma chartu 7K z nutami.",
						   "O2Jam knows 7K only, and this song has no 7K chart with notes."));
		return;
	}
	QString t = path() + "\n" + T("Obok powstanie .ojm z muzyką.", "The .ojm with the music goes next to it.");
	const QString songs = FindSongsDir();
	if (!songs.isEmpty() && QFileInfo(dir_).dir() == QDir(songs))
		t += ' ' + T("Gra pokaże to jako osobny utwór (Ctrl+Q na liście).",
					 "The game shows it as a song of its own (Ctrl+Q in the song list).");
	target_->setText(t);
}

void
O2ExportDialog::write()
{
	const auto& file = doc_.file();
	const QString ojn = path();
	const QString base = QFileInfo(ojn).completeBaseName();
	const QString ojm = dir_ + '/' + base + ".ojm";
	auto fail = [&](const QString& why) { QMessageBox::warning(this, windowTitle(), why); };
	if (QFileInfo(ojn).absoluteFilePath() == QFileInfo(doc_.path()).absoluteFilePath()) {
		fail(T("To jest otwarty plik. Wybierz inny numer albo folder.",
			   "That is the file you have open. Pick another number or folder."));
		return;
	}
	if ((QFileInfo::exists(ojn) || QFileInfo::exists(ojm)) &&
		QMessageBox::question(this,
							  windowTitle(),
							  T("%1 już istnieje. Zastąpić?", "%1 already exists. Replace it?").arg(base + ".ojn")) !=
		  QMessageBox::Yes)
		return;

	O2Job job;
	for (int i = 0; i < 3; i++) {
		const int c = chart_[i]->currentData().toInt();
		if (c >= 0)
			job.slot[i] = { &file.charts[c], false, level_[i]->value() };
	}
	job.id = number_->value();
	job.bankName = base + ".ojm";
	job.genre = genre_->currentIndex();

	QApplication::setOverrideCursor(Qt::WaitCursor);
	auto done = [] { QApplication::restoreOverrideCursor(); };
	QByteArray bank;
	if (file.o2) {
		QFile b(file.o2->bank);
		if (!file.o2->bank.isEmpty() && b.open(QIODevice::ReadOnly))
			bank = b.readAll();
	} else {
		const QString music = MusicFile(file, doc_.path());
		AudioData a;
		std::string why;
		if (music.isEmpty() || !LoadAudioFile(music.toStdString(), a, why)) {
			done();
			fail(T("Nie można wczytać muzyki: %1", "Can't load the music: %1")
				   .arg(music.isEmpty() ? file.tag("MUSIC") : QString::fromStdString(why)));
			return;
		}
		job.seconds = a.seconds();
		QByteArray ogg;
		if (music.endsWith(".ogg", Qt::CaseInsensitive)) {
			QFile m(music);
			if (m.open(QIODevice::ReadOnly))
				ogg = m.readAll();
		} else {
			// O2Jam plays .ogg. Made from the samples the game plays, so the
			// music stays where the chart has it.
			std::vector<unsigned char> v;
			if (EncodeOgg(a, 0.7f, v))
				ogg = QByteArray(reinterpret_cast<const char*>(v.data()), qsizetype(v.size()));
		}
		if (ogg.isEmpty()) {
			done();
			fail(T("Nie udało się zamienić muzyki na OGG.", "The music could not be converted to OGG."));
			return;
		}
		bank = WriteOjm(ogg, base + ".ogg");
		for (const char* tag : { "BACKGROUND", "JACKET", "BANNER" }) {
			const QString name = file.tag(tag).trimmed();
			const QImage i(QFileInfo(doc_.path()).absoluteDir().absoluteFilePath(name));
			if (name.isEmpty() || i.isNull())
				continue;
			job.cover = Pack(Fill(i, 800, 600), "JPG", 90);
			job.thumb = Pack(Fill(i, 80, 80), "BMP", -1);
			break;
		}
	}
	QByteArray data;
	QString error;
	O2Report report;
	if (!WriteOjn(file, job, data, error, &report)) {
		done();
		fail(error);
		return;
	}
	const bool ok = (bank.isEmpty() || WriteFile(ojm, bank, error)) && WriteFile(ojn, data, error);
	done();
	if (!ok) {
		fail(T("Nie udało się zapisać:\n%1", "Saving failed:\n%1").arg(error));
		return;
	}
	QStringList notes;
	if (report.dropped)
		notes << T("O2Jam nie ma min ani fałszywych nut, pominięto: %1.", "O2Jam has no mines or fake notes, left out: %1.")
				   .arg(report.dropped);
	if (report.rolls)
		notes << T("Rolle są teraz zwykłymi LN: %1.", "Rolls are plain LNs now: %1.").arg(report.rolls);
	note_ = notes.join(' ');
	QSettings s;
	s.setValue("o2export/dir", dir_);
	s.setValue(MemoryKey(doc_.path()), ojn);
	if (number_->value() >= s.value("o2export/next", kFirstNumber).toInt())
		s.setValue("o2export/next", number_->value() + 1);
	accept();
}
