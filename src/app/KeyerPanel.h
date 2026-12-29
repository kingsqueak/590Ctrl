#pragma once

#include "Radio.h"
#include "LocalAudio.h"

#include <QElapsedTimer>
#include <QFrame>
#include <QTimer>

#include <array>

namespace ts590 {
class VoiceKeyer;
}

class KeyerButton;
class QPushButton;
class QStackedWidget;

// The row of six keyer buttons above the tabs. It follows the mode: CW macros
// in CW and CW-R, recorded voice messages in every other mode. Each button
// has the user's own label, and one with nothing assigned is drawn dashed.
class KeyerPanel : public QFrame
{
    Q_OBJECT

public:
    static constexpr int kButtons = 6;
    static constexpr int kMaxLabel = 16;

    // Recordings are kept in `directory`; labels and CW text in the settings.
    KeyerPanel(ts590::Radio *radio, ts590::VoiceKeyer *keyer, const QString &directory, QWidget *parent = nullptr);

    // What a click on button `index` (0-5) of the set showing does; for the
    // keyboard shortcuts.
    void activate(int index);

signals:
    void message(const QString &text);

private:
    enum Set { Voice = 0, Cw = 1 };

    struct Slot {
        KeyerButton *button = nullptr;
        QString label;
        QString text;            // CW: what to key
        bool assigned = false;
    };

    QWidget *createRow(Set set);
    void showSet(Set set);
    void followMode();
    void press(Set set, int index, bool fromKeyboard);
    void setUp(Set set, int index);
    void setUpVoice(int index);
    void setUpCw(int index);
    void showMenu(Set set, int index, const QPoint &position);
    void sendVoice(int index);
    void listen(int index);
    void sendCw(int index);
    void cwFinished();
    void load();
    void save(Set set, int index);
    void refresh();
    QString recordingPath(int index) const;

    ts590::Radio *m_radio;
    ts590::VoiceKeyer *m_keyer;
    QString m_directory;
    LocalAudio m_local;
    int m_listening = -1;        // voice slot playing on the speakers
    std::array<Slot, kButtons> m_slots[2];
    Set m_set = Voice;
    QPushButton *m_setButton = nullptr;
    QPushButton *m_listenButton = nullptr;
    QStackedWidget *m_rows = nullptr;

    // Macros handed to the radio and when each should be done. The radio
    // doesn't say when it has finished keying, so it's worked out from the
    // speed; it's only for showing which one is being sent.
    struct Sending { int index; qint64 endMs; };
    QList<Sending> m_sending;
    QElapsedTimer m_clock;
    QTimer m_sendingTimer;
};
