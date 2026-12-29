// Charting together: the connection to a room and what goes through it.
// server/src/rooms.js is the other end and describes the messages.
#pragma once
#include "document.h"
#include <QColor>
#include <QElapsedTimer>
#include <QFile>
#include <QTimer>
#include <QWebSocket>

// where somebody else is in the song
struct Peer
{
	int id = 0;
	QString name;
	QColor color;
	bool here = false; // has the song and has said where it is
	quint32 chart = 0;
	double time = 0.; // of the playhead when `since` started
	double rate = 0.; // 0 while it stands still
	QElapsedTimer since;
	bool pointing = false; // the mouse is over the lanes
	double row = 0., lane = 0.; // lane 1.5: the middle of the second one

	double now() const { return time + (rate > 0. ? rate * double(since.elapsed()) / 1000. : 0.); }
};

class Room : public QObject
{
	Q_OBJECT
  public:
	enum class State
	{
		Off,
		Connecting,
		Loading, // the song is on its way
		On,
		Lost, // the connection broke, it is being made again
	};

	explicit Room(Document* doc, QObject* parent = nullptr);
	~Room() override;

	static QString server(); // "wss://…"
	static QString cleanCode(const QString& typed); // "" when it can't be one

	// the open song to a new room; music may be empty
	void create(const QString& name, const QString& music);
	void join(const QString& code, const QString& name);
	void leave();

	State state() const { return state_; }
	bool isOn() const { return state_ != State::Off; }
	QString code() const { return code_; }
	QString myName() const { return name_; }
	QColor myColor() const { return colorOf(id_); }
	const QVector<Peer>& peers() const { return peers_; }
	const Peer* peer(int id) const;
	static QColor colorOf(int id);

	// ---- a song that has come, after songArrived
	const Simfile& song() const { return song_; }
	QString songFile() const { return songFile_; } // "name.sm"
	quint32 songChart() const { return songChart_; } // the one the sender looks at
	QString musicName() const { return musicName_; } // "" when the sender has none
	bool isMusic(const QString& path) const; // the same bytes as the sender's
	void fetchMusic(const QString& path); // then musicArrived or failed
	// opens it in the document as `path`; music: where that lies here, or ""
	void openSong(const QString& path, const QString& music);

	// where I am; sent a few times a second at most
	void setPlace(quint32 chart, double time, double rate, bool pointing, double row, double lane);

  signals:
	void changed(); // state or people
	void moved();	// somebody is somewhere else
	void songArrived();
	void musicProgress(double part);
	void musicArrived();
	void patched(int peer, const Patch& p); // is in the document already
	void failed(const QString& why); // the room is off now
	void said(const QString& text);

  private:
	void connectNow();
	void onText(const QString& text);
	void onBinary(const QByteArray& data);
	void onLost();
	void onDocument(int what);
	void sendJson(const QJsonObject& o);
	void sendPatch(quint64 id, const Patch& p);
	void sendSong(int to);
	void sendMusic(int to, qint64 at, qint64 len);
	void sendPlace();
	void takeSong(int from, const QByteArray& data);
	void askMusic();
	void fail(const QString& why);
	void stop();
	void setState(State s);
	Peer* find(int id);

	Document* doc_;
	QWebSocket* ws_ = nullptr;
	State state_ = State::Off;
	QString code_, name_, mode_;
	int id_ = 0;
	QVector<Peer> peers_;
	QTimer ping_, again_, retry_, place_, patience_;
	QElapsedTimer pong_;
	int tries_ = 0, asked_ = 0;
	quint64 socket_ = 0; // counts them
	bool opening_ = false; // the document changes because of the room

	// my music, for those who come
	QString music_;
	QByteArray musicSha_; // counted when it is wanted first
	qint64 musicBytes_ = 0;

	// a song that comes
	Simfile song_;
	double songSeq_ = 0.;
	QVector<QPair<double, Patch>> early_; // edits that were faster than the song
	bool haveSong_ = false;
	QString songFile_, musicName_;
	quint32 songChart_ = 0;
	int songFrom_ = 0, musicFrom_ = 0;
	qint64 wantBytes_ = 0;
	QByteArray wantSha_;
	QString musicPath_;
	QByteArray musicData_;
	QVector<qint64> musicAsked_; // pieces that are on their way
	qint64 musicNext_ = 0, musicDone_ = 0;
	QSet<int> musicNot_; // these don't have it

	struct Place
	{
		quint32 chart = 0;
		double time = 0., rate = 0.; // while it plays: the time when clock_ was 0
		bool pointing = false;
		double row = 0., lane = 0.;
		bool operator==(const Place&) const = default;
	} mine_, sent_;
	QElapsedTimer clock_;
	double sentAt_ = -1.;
	double seconds() const { return double(clock_.elapsed()) / 1000.; }
};
