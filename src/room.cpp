#include "room.h"
#include "i18n.h"
#include "newsong.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSettings>
#include <QtEndian>
#include <algorithm>
#include <cmath>

namespace {
constexpr int kVersion = 1;
constexpr qint64 kPiece = 256 * 1024;
constexpr int kPieces = 6; // on their way at once
constexpr qint64 kMaxMusic = 200 * 1024 * 1024;
constexpr qsizetype kMaxJson = 64 * 1024 * 1024;
constexpr qsizetype kZipFrom = 4096; // shorter edits go as they are
constexpr int kPlaceMs = 250;
constexpr char kSongData = 1, kMusicData = 2;
// no I, L, O, 0 and 1, which look alike
const QString kLetters = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";

QByteArray
Json(const QJsonObject& o)
{
	return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

// qUncompress makes room for as much as the data says, so that is looked at first
QByteArray
Unzip(const QByteArray& z)
{
	if (z.size() < 5 || qFromBigEndian<quint32>(z.constData()) > quint32(kMaxJson))
		return {};
	return qUncompress(z);
}

QByteArray
ShaOf(const QString& path, qint64& bytes)
{
	QFile f(path);
	QCryptographicHash h(QCryptographicHash::Sha256);
	if (path.isEmpty() || !f.open(QIODevice::ReadOnly) || !h.addData(&f))
		return {};
	bytes = f.size();
	return h.result().toHex();
}

// another person's name for a file, made safe for this disk
QString
FileName(const QString& given, const QStringList& kinds)
{
	const QFileInfo i(given.section('/', -1).section('\\', -1));
	const QString ext = i.suffix().toLower();
	if (!kinds.contains(ext))
		return {};
	QString base = SafeName(i.completeBaseName());
	for (const char c : { ';', ':', '#', '\\' }) // these mean something in chart files
		base.replace(c, '_');
	return (base.isEmpty() ? QStringLiteral("song") : base) + '.' + ext;
}

double
Round(double x, double k)
{
	return std::round(x * k) / k;
}
} // namespace

Room::Room(Document* doc, QObject* parent)
  : QObject(parent)
  , doc_(doc)
{
	clock_.start();
	ping_.setInterval(20000);
	connect(&ping_, &QTimer::timeout, this, [this] {
		if (pong_.elapsed() > 50000)
			onLost(); // the network is gone without a word
		else if (ws_)
			ws_->ping();
	});
	again_.setSingleShot(true);
	connect(&again_, &QTimer::timeout, this, [this] {
		if (haveSong_)
			return;
		if (++asked_ > 3) {
			if (doc_->isShared())
				onLost(); // from the start
			else
				fail(T("Nie udało się pobrać chartu od osób w pokoju.", "Can't get the chart from the people in the room."));
			return;
		}
		sendJson({ { "t", "again" } });
		again_.start(15000);
	});
	retry_.setSingleShot(true);
	connect(&retry_, &QTimer::timeout, this, &Room::connectNow);
	place_.setSingleShot(true);
	connect(&place_, &QTimer::timeout, this, &Room::sendPlace);
	patience_.setSingleShot(true);
	connect(&patience_, &QTimer::timeout, this, [this] {
		// the pieces don't come: from somebody else
		musicNot_.insert(musicFrom_);
		askMusic();
	});
	connect(doc, &Document::localPatch, this, [this](quint64 id, const Patch& p) {
		// while the connection is lost they wait in the document
		if (state_ == State::On)
			sendPatch(id, p);
	});
	connect(doc, &Document::changed, this, &Room::onDocument);
}

Room::~Room()
{
	stop();
}

QString
Room::server()
{
	const QString env = qEnvironmentVariable("EDITOR_ROOMS");
	if (!env.isEmpty())
		return env;
	return QSettings().value("rooms", "wss://rooms.res-extensa.party").toString();
}

QString
Room::cleanCode(const QString& typed)
{
	QString o;
	for (const QChar c : typed.toUpper())
		if (kLetters.contains(c))
			o += c;
		else if (!c.isSpace() && c != '-')
			return {};
	return o.size() == 6 ? o : QString();
}

QColor
Room::colorOf(int id)
{
	// far from each other and from the colours of the notes
	static const QColor all[] = { QColor(255, 120, 60),	QColor(80, 220, 130),  QColor(230, 100, 230),
								  QColor(70, 215, 225),	QColor(255, 110, 140), QColor(170, 140, 255),
								  QColor(200, 175, 110), QColor(150, 200, 60) };
	return all[size_t(std::max(0, id - 1)) % std::size(all)];
}

const Peer*
Room::peer(int id) const
{
	for (const auto& p : peers_)
		if (p.id == id)
			return &p;
	return nullptr;
}

Peer*
Room::find(int id)
{
	return const_cast<Peer*>(peer(id));
}

void
Room::setState(State s)
{
	state_ = s;
	emit changed();
}

void
Room::create(const QString& name, const QString& music)
{
	leave();
	code_.clear();
	for (int i = 0; i < 6; i++)
		code_ += kLetters[QRandomGenerator::system()->bounded(int(kLetters.size()))];
	name_ = name;
	mode_ = "new";
	music_ = music;
	musicSha_.clear();
	haveSong_ = true;
	setState(State::Connecting);
	connectNow();
}

void
Room::join(const QString& code, const QString& name)
{
	leave();
	code_ = code;
	name_ = name;
	mode_ = "join";
	music_.clear();
	musicSha_.clear();
	haveSong_ = false;
	setState(State::Connecting);
	connectNow();
}

void
Room::connectNow()
{
	if (ws_) {
		ws_->disconnect(this);
		ws_->deleteLater();
	}
	ws_ = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
	ws_->setMaxAllowedIncomingMessageSize(quint64(kMaxJson));
	ws_->setMaxAllowedIncomingFrameSize(quint64(kMaxJson));
	// All of it through the event loop: what comes can open a window that waits
	// for an answer, and the socket can't have that in the middle of its work.
	// Some of it may still be on its way when the next socket is there.
	const quint64 id = ++socket_;
	id_ = 0;
	auto now = [this, id](auto fn) {
		return [this, id, fn](auto... args) {
			if (id == socket_ && ws_)
				fn(args...);
		};
	};
	const auto later = Qt::QueuedConnection;
	connect(ws_, &QWebSocket::connected, this, now([this] {
				pong_.start();
				ping_.start();
				sendJson({ { "t", "join" }, { "v", kVersion }, { "name", name_ }, { "mode", mode_ } });
			}), later);
	connect(ws_, &QWebSocket::pong, this, now([this](quint64, const QByteArray&) { pong_.start(); }), later);
	connect(ws_, &QWebSocket::textMessageReceived, this, now([this](const QString& t) { onText(t); }), later);
	connect(ws_, &QWebSocket::binaryMessageReceived, this, now([this](const QByteArray& d) { onBinary(d); }), later);
	connect(ws_, &QWebSocket::disconnected, this, now([this] { onLost(); }), later);
	connect(ws_, &QWebSocket::errorOccurred, this, now([this](QAbstractSocket::SocketError) {
				// one that never opened doesn't say "disconnected"
				if (ws_->state() != QAbstractSocket::ConnectedState)
					onLost();
			}), later);
	QTimer::singleShot(15000, this, now([this] {
				if (!id_)
					onLost(); // no answer
			}));
	ws_->open(QUrl(server() + "/room/" + code_));
}

void
Room::onLost()
{
	if (state_ == State::Off || retry_.isActive())
		return;
	const QString why = ws_ ? ws_->errorString() : QString();
	if (ws_) {
		ws_->disconnect(this);
		ws_->abort();
		ws_->deleteLater();
		ws_ = nullptr;
	}
	ping_.stop();
	place_.stop();
	again_.stop();
	if (!doc_->isShared()) {
		// not in yet, there is nothing to come back to
		fail(T("Nie udało się połączyć z pokojem: %1", "Can't connect to the room: %1").arg(why));
		return;
	}
	mode_ = "back";
	peers_.clear();
	retry_.start(std::min(30000, 1000 << std::min(tries_, 5)));
	tries_++;
	if (state_ != State::Lost) {
		emit said(T("Połączenie z pokojem się zerwało, łączę ponownie. Możesz edytować dalej.",
					"The connection to the room broke, connecting again. You can go on editing."));
		setState(State::Lost);
	}
}

void
Room::stop()
{
	for (auto* t : { &ping_, &again_, &retry_, &place_, &patience_ })
		t->stop();
	if (ws_) {
		ws_->disconnect(this);
		ws_->close();
		ws_->deleteLater();
		ws_ = nullptr;
	}
	state_ = State::Off;
	id_ = 0;
	tries_ = 0;
	peers_.clear();
	early_.clear();
	song_ = Simfile();
	musicData_.clear();
	musicAsked_.clear();
	musicNot_.clear();
	musicPath_.clear();
}

void
Room::leave()
{
	if (state_ == State::Off)
		return;
	stop();
	doc_->stopShared();
	emit changed();
}

void
Room::fail(const QString& why)
{
	leave();
	emit failed(why);
}

void
Room::onDocument(int what)
{
	if ((what & Document::FileChanged) && !opening_ && state_ != State::Off) {
		leave();
		emit said(T("Otworzyłeś inny plik, więc pokój został bez ciebie.",
					"Another file is open now, so you have left the room."));
	}
}

// -------------------------------------------------------------------- sending

void
Room::sendJson(const QJsonObject& o)
{
	if (ws_ && ws_->isValid())
		ws_->sendTextMessage(QString::fromUtf8(Json(o)));
}

void
Room::sendPatch(quint64 id, const Patch& p)
{
	QJsonObject o{ { "t", "op" }, { "n", double(id) } };
	const QJsonObject j = p.toJson();
	const QByteArray raw = Json(j);
	if (raw.size() < kZipFrom)
		o["p"] = j;
	else
		o["z"] = QString::fromLatin1(qCompress(raw).toBase64());
	sendJson(o);
}

void
Room::sendSong(int to)
{
	if (!doc_->isShared() || !ws_)
		return;
	if (musicSha_.isEmpty())
		musicSha_ = ShaOf(music_, musicBytes_);
	QJsonObject o;
	// what the room has agreed on so far, and up to where that goes
	o["seq"] = songSeq_;
	o["song"] = SongToJson(doc_->agreed());
	o["file"] = QFileInfo(doc_->path()).fileName();
	if (doc_->hasChart())
		o["chart"] = double(doc_->chart().uid);
	if (!musicSha_.isEmpty() && musicBytes_ <= kMaxMusic)
		o["music"] = QJsonObject{ { "name", QFileInfo(music_).fileName() },
								  { "bytes", double(musicBytes_) },
								  { "sha", QString::fromLatin1(musicSha_) } };
	QByteArray d;
	d += kSongData;
	d += char(to);
	d += qCompress(Json(o));
	ws_->sendBinaryMessage(d);
}

void
Room::sendMusic(int to, qint64 at, qint64 len)
{
	// only ever the music of this song, whatever is asked for
	QFile f(music_);
	QByteArray data;
	if (!music_.isEmpty() && at >= 0 && len > 0 && len <= kPiece && f.open(QIODevice::ReadOnly) &&
		f.size() == musicBytes_ && f.seek(at))
		data = f.read(len);
	if (data.isEmpty() || !ws_) {
		sendJson({ { "t", "none" }, { "to", to } });
		return;
	}
	QByteArray d;
	d += kMusicData;
	d += char(to);
	char pos[8];
	qToBigEndian<qint64>(at, pos);
	d.append(pos, 8);
	d += data;
	ws_->sendBinaryMessage(d);
}

void
Room::setPlace(quint32 chart, double time, double rate, bool pointing, double row, double lane)
{
	pointing = pointing && rate <= 0.; // the lanes run away under the mouse
	mine_ = { chart, Round(time - rate * seconds(), 1000.), rate, pointing, pointing ? Round(row, 1.) : 0.,
			  pointing ? Round(lane, 20.) : 0. };
	// while it plays it moves by itself on the other screens; only a jump is news
	if (rate > 0. && rate == sent_.rate && std::abs(mine_.time - sent_.time) < 0.08)
		mine_.time = sent_.time;
	if (state_ != State::On || peers_.isEmpty() || mine_ == sent_ || place_.isActive())
		return;
	place_.start(std::clamp(kPlaceMs - int((seconds() - sentAt_) * 1000.), 0, kPlaceMs));
}

void
Room::sendPlace()
{
	if (state_ != State::On || peers_.isEmpty())
		return;
	QJsonObject o{ { "t", "at" },
				   { "c", double(mine_.chart) },
				   { "s", Round(mine_.time + mine_.rate * seconds(), 1000.) } };
	if (mine_.rate > 0.)
		o["v"] = mine_.rate;
	if (mine_.pointing)
		o["h"] = QJsonArray{ mine_.row, mine_.lane };
	sendJson(o);
	sent_ = mine_;
	sentAt_ = seconds();
}

// ------------------------------------------------------------------ receiving

void
Room::onText(const QString& text)
{
	const QJsonObject m = QJsonDocument::fromJson(text.toUtf8()).object();
	const QString t = m["t"].toString();
	const int from = m["from"].toInt();
	if (t == "hi") {
		id_ = m["id"].toInt();
		tries_ = 0;
		peers_.clear();
		for (const auto& v : m["peers"].toArray()) {
			Peer p;
			p.id = v.toObject()["id"].toInt();
			p.name = v.toObject()["name"].toString().left(24);
			p.color = colorOf(p.id);
			peers_.push_back(p);
		}
		sent_ = Place();
		if (!m["first"].toBool()) {
			haveSong_ = false;
			early_.clear();
			asked_ = 0;
			again_.start(15000);
			if (state_ == State::Lost)
				emit changed();
			else
				setState(State::Loading);
			return;
		}
		haveSong_ = true;
		songSeq_ = 0.;
		if (doc_->isShared())
			doc_->takeOver(); // back in an empty room
		else
			doc_->startShared();
		setState(State::On);
	} else if (t == "no") {
		const QString why = m["why"].toString();
		if (why == "taken") { // somebody has the same code; very unlikely
			create(name_, music_);
			return;
		}
		if (doc_->isShared() && (why == "nobody" || why == "full")) {
			onLost(); // back later: the others of this room are coming back too
			return;
		}
		fail(why == "nobody"	? T("Nie ma pokoju o kodzie %1.", "There is no room with the code %1.").arg(code_)
			 : why == "full"	? T("Ten pokój jest pełny.", "This room is full.")
			 : why == "version" ? T("Ten pokój wymaga innej wersji edytora. Zaktualizujcie edytory do tej samej wersji.",
									"This room needs another version of the editor. Everyone should have the same one.")
								: T("Pokój nie przyjął połączenia.", "The room didn't accept the connection."));
	} else if (t == "in") {
		Peer p;
		p.id = m["id"].toInt();
		p.name = m["name"].toString().left(24);
		p.color = colorOf(p.id);
		if (!peer(p.id))
			peers_.push_back(p);
		if (state_ == State::On)
			place_.start(kPlaceMs); // the newcomer doesn't know where I am
		emit said(T("%1 dołącza do pokoju", "%1 joins the room").arg(p.name));
		emit changed();
	} else if (t == "out") {
		const int id = m["id"].toInt();
		if (const auto* p = peer(id))
			emit said(T("%1 wychodzi z pokoju", "%1 leaves the room").arg(p->name));
		peers_.removeIf([id](const Peer& p) { return p.id == id; });
		if (!musicPath_.isEmpty() && musicFrom_ == id) {
			musicNot_.insert(id);
			askMusic();
		}
		if (state_ != State::Off)
			emit changed();
	} else if (t == "want") {
		sendSong(from);
	} else if (t == "op") {
		const double seq = m["seq"].toDouble();
		Patch p;
		const QJsonObject j = m.contains("z") ? QJsonDocument::fromJson(Unzip(QByteArray::fromBase64(m["z"].toString().toLatin1()))).object()
											  : m["p"].toObject();
		// everybody checks it in the same way, so a bad one is left out everywhere
		const bool good = Patch::fromJson(j, p);
		if (!haveSong_) {
			if (good)
				early_.push_back({ seq, p });
			return;
		}
		if (seq <= songSeq_)
			return;
		songSeq_ = seq;
		if (!doc_->isShared()) { // it isn't open yet
			if (good)
				Apply(song_, p);
			return;
		}
		doc_->applyShared(good ? p : Patch(), from == id_ ? quint64(m["n"].toDouble()) : 0);
		if (from != id_ && good)
			emit patched(from, p);
	} else if (t == "at") {
		Peer* p = find(from);
		if (!p)
			return;
		auto num = [](const QJsonValue& v, double lo, double hi) {
			const double d = v.toDouble();
			return std::isfinite(d) ? std::clamp(d, lo, hi) : 0.;
		};
		const bool moved = !p->here || p->chart != quint32(num(m["c"], 0, 4294967295.));
		p->here = true;
		p->chart = quint32(num(m["c"], 0, 4294967295.));
		p->time = num(m["s"], -100., 1e5);
		p->rate = num(m["v"], 0., 8.);
		p->since.start();
		const auto h = m["h"].toArray();
		p->pointing = h.size() == 2;
		if (p->pointing) {
			p->row = num(h[0], 0., 1 << 24);
			p->lane = num(h[1], 0., 64.);
		}
		if (moved)
			emit changed();
		emit this->moved();
	} else if (t == "get") {
		sendMusic(from, qint64(m["at"].toDouble()), qint64(m["len"].toDouble()));
	} else if (t == "none" && !musicPath_.isEmpty() && from == musicFrom_) {
		musicNot_.insert(from);
		askMusic();
	}
}

void
Room::onBinary(const QByteArray& d)
{
	if (d.size() < 3)
		return;
	const int from = quint8(d[1]);
	if (d[0] == kSongData) {
		takeSong(from, d.mid(2));
		return;
	}
	if (d[0] != kMusicData || musicPath_.isEmpty() || d.size() < 11)
		return;
	const qint64 at = qFromBigEndian<qint64>(d.constData() + 2), len = d.size() - 10;
	// only what was asked for, where it was asked for
	if (from != musicFrom_ || !musicAsked_.contains(at) || len != std::min(kPiece, wantBytes_ - at))
		return;
	std::copy(d.constData() + 10, d.constData() + d.size(), musicData_.data() + at);
	musicAsked_.removeOne(at);
	musicDone_ += len;
	emit musicProgress(double(musicDone_) / double(wantBytes_));
	if (musicDone_ < wantBytes_) {
		patience_.start(20000);
		if (musicNext_ < wantBytes_) {
			musicAsked_.push_back(musicNext_);
			sendJson({ { "t", "get" }, { "to", musicFrom_ }, { "at", double(musicNext_) }, { "len", double(std::min(kPiece, wantBytes_ - musicNext_)) } });
			musicNext_ += kPiece;
		}
		return;
	}
	patience_.stop();
	if (QCryptographicHash::hash(musicData_, QCryptographicHash::Sha256).toHex() != wantSha_) {
		musicNot_.insert(from);
		askMusic();
		return;
	}
	const QString path = musicPath_;
	const QByteArray data = musicData_;
	musicPath_.clear();
	musicData_.clear();
	QString error;
	QDir().mkpath(QFileInfo(path).absolutePath());
	if (!WriteFile(path, data, error)) {
		fail(T("Nie udało się zapisać muzyki: %1", "Can't save the music: %1").arg(error));
		return;
	}
	emit musicArrived();
}

void
Room::takeSong(int from, const QByteArray& data)
{
	if (haveSong_)
		return;
	const QJsonObject o = QJsonDocument::fromJson(Unzip(data)).object();
	Simfile f;
	if (!SongFromJson(o["song"].toObject(), f))
		return; // the timer asks somebody else
	again_.stop();
	haveSong_ = true;
	songSeq_ = o["seq"].toDouble();
	for (const auto& e : early_)
		if (e.first > songSeq_) {
			Apply(f, e.second);
			songSeq_ = e.first;
		}
	early_.clear();
	if (doc_->isShared()) {
		// back after the connection was lost: my edits go on top, and out
		doc_->resync(f);
		sendJson({ { "t", "ready" } });
		setState(State::On);
		for (const auto& w : doc_->waiting())
			sendPatch(w.first, w.second);
		place_.start(kPlaceMs);
		emit said(T("Połączono z pokojem", "Connected to the room again"));
		return;
	}
	song_ = f;
	songFrom_ = from;
	songChart_ = quint32(std::clamp(o["chart"].toDouble(), 0., 4294967295.));
	songFile_ = FileName(o["file"].toString(), { "sm", "ssc" });
	if (songFile_.isEmpty())
		songFile_ = "chart.sm";
	const auto m = o["music"].toObject();
	musicName_ = FileName(m["name"].toString(), { "mp3", "ogg", "wav" });
	const double bytes = m["bytes"].toDouble();
	wantBytes_ = bytes > 0. && bytes <= double(kMaxMusic) ? qint64(bytes) : 0;
	wantSha_ = m["sha"].toString().toLatin1();
	if (!wantBytes_)
		musicName_.clear();
	emit songArrived();
}

// ---------------------------------------------------------------------- music

bool
Room::isMusic(const QString& path) const
{
	qint64 bytes = 0;
	return QFileInfo(path).size() == wantBytes_ && ShaOf(path, bytes) == wantSha_;
}

void
Room::fetchMusic(const QString& path)
{
	musicPath_ = path;
	musicNot_.clear();
	musicFrom_ = songFrom_;
	askMusic();
}

void
Room::askMusic()
{
	if (musicNot_.contains(musicFrom_) || !peer(musicFrom_)) {
		musicFrom_ = 0;
		for (const auto& p : peers_)
			if (!musicNot_.contains(p.id)) // one without it says so
				musicFrom_ = p.id;
		if (!musicFrom_) {
			fail(T("Nie udało się pobrać muzyki od osób w pokoju.", "Can't get the music from the people in the room."));
			return;
		}
	}
	musicData_ = QByteArray(wantBytes_, Qt::Uninitialized);
	musicAsked_.clear();
	musicNext_ = musicDone_ = 0;
	for (int i = 0; i < kPieces && musicNext_ < wantBytes_; i++) {
		musicAsked_.push_back(musicNext_);
		sendJson({ { "t", "get" }, { "to", musicFrom_ }, { "at", double(musicNext_) }, { "len", double(std::min(kPiece, wantBytes_ - musicNext_)) } });
		musicNext_ += kPiece;
	}
	patience_.start(20000);
}

void
Room::openSong(const QString& path, const QString& music)
{
	if (state_ != State::Loading || !haveSong_)
		return;
	music_ = music;
	musicSha_.clear();
	Simfile f = song_;
	song_ = Simfile();
	if (!music.isEmpty())
		f.setTag("MUSIC", QFileInfo(music).fileName());
	opening_ = true;
	doc_->open(f, path, false);
	opening_ = false;
	for (int i = 0; i < doc_->file().charts.size(); i++)
		if (doc_->file().charts[i].uid == songChart_)
			doc_->setChartIndex(i);
	doc_->startShared();
	sendJson({ { "t", "ready" } });
	setState(State::On);
	place_.start(kPlaceMs);
}
