#pragma once
// Меню у курсора (клавиша S): кольцо из восьми команд вокруг курсора.
// Щелчок по сектору — команда. Быстро: держите S, мазните мышью к сектору и отпустите S.
// Центр — повтор последней команды из кольца. Esc или щелчок мимо — закрыть.
#include <QIcon>
#include <QWidget>
#include <functional>
#include <vector>

namespace f3d {

class RadialMenu : public QWidget {
    Q_OBJECT
public:
    struct Item {
        QIcon icon;
        QString text, hint;
        std::function<void()> run;
        bool enabled = true;
    };
    // items — по часовой стрелке от верха (до 8); center — повтор (может быть пустым)
    RadialMenu(std::vector<Item> items, Item center, QWidget* parent = nullptr);
    void popupAt(const QPoint& globalPos, int triggerKey);

protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void keyReleaseEvent(QKeyEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    int sectorAt(const QPointF& p) const;   // −1 — мимо, −2 — центр
    void fire(int s);

    std::vector<Item> items_;
    Item center_;
    int hover_ = -1;
    int key_ = 0;
    QPointF start_;
    bool moved_ = false;
    static constexpr int kR = 132, kR0 = 34;
};

}  // namespace f3d
