#include "together.h"
#include "i18n.h"
#include "panels.h"
#include "style.h"

#include <QGuiApplication>
#include <QClipboard>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>
#include <cmath>

namespace {
QLabel*
Label(const QString& text, const char* kind)
{
	auto* l = new QLabel(text);
	l->setObjectName(kind);
	l->setWordWrap(true);
	return l;
}

QPushButton*
Button(const QString& text, const QString& tip = {})
{
	auto* b = new QPushButton(text);
	b->setFocusPolicy(Qt::TabFocus);
	b->setToolTip(tip);
	return b;
}

QIcon
Dot(const QColor& c)
{
	QPixmap m(32, 32);
	m.fill(Qt::transparent);
	QPainter p(&m);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(c);
	p.drawEllipse(6, 6, 20, 20);
	QIcon i(m);
	i.addPixmap(m, QIcon::Selected); // without the tint of the selection
	return i;
}
} // namespace

TogetherPanel::TogetherPanel(Document* doc, Canvas* canvas, Room* room, QWidget* parent)
  : QWidget(parent)
  , doc_(doc)
  , canvas_(canvas)
  , room_(room)
{
	auto* v = new QVBoxLayout(this);
	v->setContentsMargins(14, 8, 14, 14);
	v->setSpacing(7);

	// ---- not in a room
	out_ = new QWidget;
	auto* o = new QVBoxLayout(out_);
	o->setContentsMargins(0, 0, 0, 0);
	o->setSpacing(7);
	o->addWidget(Label(T("Wspólne edytowanie", "Charting together"), "head"));
	o->addWidget(Label(T("Do 8 osób edytuje ten sam chart na żywo przez internet. Kto dołącza, dostaje "
						 "chart razem z muzyką.",
						 "Up to 8 people edit the same chart live over the internet. Whoever joins gets "
						 "the chart and its music."),
					   "hint"));
	o->addWidget(Label(T("Twoja nazwa", "Your name"), "head"));
	QSettings s;
	name_ = new QLineEdit(s.value("room/name", s.value("credit")).toString());
	name_->setMaxLength(24);
	o->addWidget(name_);
	o->addWidget(Label(T("Zaproś innych do otwartego utworu", "Invite others to the open song"), "head"));
	create_ = Button(T("Utwórz pokój", "Create a room"));
	create_->setObjectName("accent");
	o->addWidget(create_);
	o->addWidget(Label(T("Dołącz do kogoś", "Join somebody"), "head"));
	typed_ = new QLineEdit;
	typed_->setPlaceholderText(T("Kod pokoju", "Room code"));
	typed_->setMaxLength(12);
	join_ = Button(T("Dołącz", "Join"));
	auto* h = new QHBoxLayout;
	h->setSpacing(6);
	h->addWidget(typed_, 1);
	h->addWidget(join_);
	o->addLayout(h);
	o->addStretch();
	v->addWidget(out_, 1);

	// ---- in one
	in_ = new QWidget;
	auto* i = new QVBoxLayout(in_);
	i->setContentsMargins(0, 0, 0, 0);
	i->setSpacing(7);
	i->addWidget(Label(T("Kod pokoju", "Room code"), "head"));
	code_ = Label({}, "big");
	code_->setTextInteractionFlags(Qt::TextSelectableByMouse);
	copy_ = Button(T("Kopiuj", "Copy"));
	auto* c = new QHBoxLayout;
	c->addWidget(code_, 1);
	c->addWidget(copy_);
	i->addLayout(c);
	state_ = Label({}, "hint");
	i->addWidget(state_);
	peopleHead_ = Label(T("W pokoju", "In the room"), "head");
	i->addWidget(peopleHead_);
	people_ = new QListWidget;
	people_->setFocusPolicy(Qt::ClickFocus);
	people_->setMinimumHeight(120);
	i->addWidget(people_, 1);
	go_ = Button(T("Idź do tej osoby", "Go to this person"),
				 T("Przechodzi do miejsca, które ta osoba teraz edytuje. Działa też dwuklik na liście.",
				   "Goes to the place this person is editing now. A double click in the list does it too."));
	i->addWidget(go_);
	hint_ = Label(T("Każdy zapisuje chart u siebie (Ctrl+S). Cofnij cofa tylko twoje zmiany.",
					"Everyone saves the chart on their own computer (Ctrl+S). Undo takes back only your changes."),
				  "hint");
	i->addWidget(hint_);
	auto* leave = Button(T("Wyjdź z pokoju", "Leave the room"),
						 T("Chart zostaje otwarty u ciebie", "The chart stays open here"));
	i->addWidget(leave);
	v->addWidget(in_, 1);

	places_.setInterval(500);
	connect(&places_, &QTimer::timeout, this, &TogetherPanel::refreshPlaces);
	connect(name_, &QLineEdit::editingFinished, this, [this] {
		QSettings().setValue("room/name", name_->text().trimmed());
	});
	connect(create_, &QPushButton::clicked, this, [this] { emit createAsked(name()); });
	connect(join_, &QPushButton::clicked, this, &TogetherPanel::join);
	connect(typed_, &QLineEdit::returnPressed, this, &TogetherPanel::join);
	connect(copy_, &QPushButton::clicked, this, [this] {
		QGuiApplication::clipboard()->setText(room_->code());
		emit message(T("Kod skopiowany", "Code copied"));
	});
	connect(leave, &QPushButton::clicked, room_, &Room::leave);
	connect(people_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* w) { goTo(w->data(Qt::UserRole).toInt()); });
	connect(people_, &QListWidget::currentRowChanged, this, &TogetherPanel::refreshPlaces);
	connect(go_, &QPushButton::clicked, this, [this] {
		if (auto* w = people_->currentItem())
			goTo(w->data(Qt::UserRole).toInt());
	});
	connect(room_, &Room::changed, this, &TogetherPanel::refresh);
	connect(doc_, &Document::changed, this, [this](int what) {
		if (what & Document::FileChanged)
			create_->setEnabled(doc_->isOpen());
	});
	refresh();
}

QString
TogetherPanel::name()
{
	const QString n = name_->text().trimmed();
	QSettings().setValue("room/name", n);
	return n.isEmpty() ? T("Bez nazwy", "Nameless") : n;
}

void
TogetherPanel::join()
{
	const QString code = Room::cleanCode(typed_->text());
	if (code.isEmpty()) {
		emit message(T("Kod pokoju ma 6 liter i cyfr", "A room code has 6 letters and digits"));
		typed_->setFocus();
		return;
	}
	emit joinAsked(code, name());
}

void
TogetherPanel::setMusicPart(double part)
{
	part_ = part;
	refresh();
}

void
TogetherPanel::refresh()
{
	const bool on = room_->isOn();
	if (room_->state() != Room::State::Loading)
		part_ = -1.;
	out_->setVisible(!on);
	in_->setVisible(on);
	create_->setEnabled(doc_->isOpen());
	if (!on) {
		places_.stop();
		return;
	}
	code_->setText(room_->code());
	QString t;
	switch (room_->state()) {
		case Room::State::Connecting:
			t = T("Łączę z pokojem…", "Connecting to the room…");
			break;
		case Room::State::Loading:
			t = part_ < 0. ? T("Pobieram chart…", "Getting the chart…")
						   : T("Pobieram muzykę: %1%", "Getting the music: %1%").arg(int(part_ * 100.));
			break;
		case Room::State::Lost:
			t = T("Połączenie się zerwało, łączę ponownie. Twoje zmiany zostaną wysłane po połączeniu.",
				  "The connection broke, connecting again. Your changes will be sent then.");
			break;
		default:
			t = room_->peers().isEmpty()
				  ? T("Podaj ten kod osobom, z którymi chcesz edytować. Pokój istnieje, dopóki ktoś w nim jest.",
					  "Give this code to the people you want to chart with. The room is there as long as somebody is in it.")
				  : QString();
	}
	state_->setText(t);
	state_->setVisible(!t.isEmpty());
	// the list anew, with the same person picked
	const int picked = people_->currentItem() ? people_->currentItem()->data(Qt::UserRole).toInt() : 0;
	const QSignalBlocker quiet(people_);
	people_->clear();
	auto add = [this](int id, const QColor& color, const QString& name) {
		auto* w = new QListWidgetItem(Dot(color), name);
		w->setData(Qt::UserRole, id);
		people_->addItem(w);
		return w;
	};
	if (room_->state() == Room::State::On)
		add(0, room_->myColor(), T("%1 (ty)", "%1 (you)").arg(room_->myName()))->setFlags(Qt::ItemIsEnabled);
	for (const auto& p : room_->peers()) {
		auto* w = add(p.id, p.color, p.name);
		if (p.id == picked || (!picked && !people_->currentItem()))
			people_->setCurrentItem(w);
	}
	refreshPlaces();
	places_.start();
}

void
TogetherPanel::refreshPlaces()
{
	for (int i = 0; i < people_->count(); i++) {
		auto* w = people_->item(i);
		const Peer* p = room_->peer(w->data(Qt::UserRole).toInt());
		if (!p)
			continue;
		QString t = p->name + '\n';
		if (!p->here)
			t += T("dołącza…", "joining…");
		else {
			const int s = std::max(0, int(p->now()));
			t += QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QChar('0'));
			if (p->rate > 0.)
				t += T(", słucha", ", listening");
			if (doc_->hasChart() && p->chart != doc_->chart().uid)
				for (const auto& c : doc_->file().charts)
					if (c.uid == p->chart)
						t += "  ·  " + ChartTitle(c);
		}
		if (w->text() != t)
			w->setText(t);
	}
	const Peer* p = people_->currentItem() ? room_->peer(people_->currentItem()->data(Qt::UserRole).toInt()) : nullptr;
	go_->setEnabled(p && p->here && doc_->isShared());
	go_->setVisible(!room_->peers().isEmpty());
}

void
TogetherPanel::goTo(int id)
{
	const Peer* p = room_->peer(id);
	if (!p || !p->here || !doc_->isShared())
		return;
	for (int i = 0; i < doc_->file().charts.size(); i++)
		if (doc_->file().charts[i].uid == p->chart)
			doc_->setChartIndex(i);
	canvas_->stopPlay(false);
	canvas_->seek(p->now());
	canvas_->setFocus();
}
