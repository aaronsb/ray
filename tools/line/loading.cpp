#include "loading.h"
#include "letters.h"
#include <QJsonDocument>
#include <QPainter>

LoadingStrip::LoadingStrip(Link& link, const Look& look) : link(link), look(look) {
    setFont(letters::font(look.small, look.scale));
    setFixedHeight(fontMetrics().height() + 10);
    steps.setInterval(150), steps.callOnTimeout(this, [this] { update(); });
    leave.setSingleShot(true), leave.callOnTimeout(this, [this] { wrong.clear(), update(); });
    link.listeners.push_back([this](const QJsonObject& o) {
        if (o.contains("now") || o["changed"].toString() == "loading") take(this->link.now["loading"].toObject());
    });
}

void LoadingStrip::take(const QJsonObject& loading) {
    if (loading.isEmpty()) return;
    of = loading["of"].toString();
    const auto how = loading["done"].toString();
    busy = how.isEmpty();
    if (busy) {
        before = loading["for"].toInteger(), since.start();
        steps.start(), leave.stop();
    } else {
        wrong = how == "shows" ? "" : how == "refused" ? "Ray did not open " + of + "." : how.startsWith("has ") ? "Ray " + how.chopped(1) + " while it was loading " + of + "." : "Ray " + how;
        steps.stop(), leave.start(12000);
    }
    update();
    if (link.tell) link.tell(QJsonDocument(QJsonObject{{"loading", busy}, {"strip", text()}}).toJson(QJsonDocument::Compact));
}

QString LoadingStrip::text() const {
    if (!busy) return wrong;
    const auto seconds = (before + since.elapsed()) / 1000;
    return "Ray is loading " + of + (seconds ? ", " + QString::number(seconds) + " s" : "");
}

void LoadingStrip::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(look.page));
    int x = 6;
    if (busy) { // a mark that goes to and fro
        constexpr int size = 5, gap = 4, count = 5;
        const int step = int(since.elapsed() / steps.interval() % (2 * count - 2)), lit = step < count ? step : 2 * count - 2 - step;
        for (int k = 0; k < count; ++k) p.fillRect(x + k * (size + gap), (height() - size) / 2, size, size, QColor(k == lit ? look.accent : look.faint));
        x += count * (size + gap) + 6;
    }
    p.setPen(QColor(busy ? look.ink : look.thin));
    p.drawText(QRect(x, 0, width() - x, height()), Qt::AlignLeft | Qt::AlignVCenter, text());
}
