#include "KeyerPanel.h"

#include "KeyerDialogs.h"
#include "RadioAudio.h"
#include "VoiceKeyer.h"
#include "VoiceMessage.h"

#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QKeySequence>
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStyle>

#include <algorithm>
#include <optional>

using namespace ts590;

// Elides its label to fit, so long labels never widen the window. It takes no
// keyboard focus: a stray space bar must not transmit.
class KeyerButton : public QPushButton
{
public:
    KeyerButton()
    {
        setFocusPolicy(Qt::NoFocus);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setMinimumWidth(56);
        setContextMenuPolicy(Qt::CustomContextMenu);
    }

    void setLabel(const QString &label)
    {
        m_label = label;
        elide();
    }

    // "blank", "ready", "sending" or "listening": the look is in AppStyle's sheet.
    void setLook(const char *look)
    {
        const QString value = QLatin1String(look);
        if (property("keyer").toString() == value)
            return;
        setProperty("keyer", value);
        style()->unpolish(this);
        style()->polish(this);
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QPushButton::resizeEvent(event);
        elide();
    }

private:
    void elide()
    {
        QString text = fontMetrics().elidedText(m_label, Qt::ElideRight, width() - 16);
        setText(text.replace(QLatin1Char('&'), QLatin1String("&&")));
    }

    QString m_label;
};

namespace {

QString settingsKey(int set, int index, const char *name)
{
    return QStringLiteral("%1/%2/%3")
        .arg(set == 1 ? QStringLiteral("cwMacros") : QStringLiteral("voiceMessages"))
        .arg(index + 1)
        .arg(QLatin1String(name));
}

QString shortcutText(int index)
{
    return QKeySequence(QKeyCombination(Qt::CTRL, Qt::Key(Qt::Key_1 + index))).toString(QKeySequence::NativeText);
}

}   // namespace

KeyerPanel::KeyerPanel(Radio *radio, VoiceKeyer *keyer, const QString &directory, QWidget *parent)
    : QFrame(parent)
    , m_radio(radio)
    , m_keyer(keyer)
    , m_directory(directory)
{
    setProperty("panel", QStringLiteral("true"));

    // Names the set showing. Clicking it looks at the other one, to set its
    // buttons up without changing the radio's mode.
    m_setButton = new QPushButton;
    m_setButton->setFocusPolicy(Qt::NoFocus);
    m_setButton->setFlat(true);
    m_setButton->setProperty("keyerSet", true);
    m_setButton->setFixedWidth(fontMetrics().horizontalAdvance(QStringLiteral("VOICE ⇄")) + 16);
    connect(m_setButton, &QPushButton::clicked, this, [this] { showSet(m_set == Voice ? Cw : Voice); });

    m_rows = new QStackedWidget;
    m_rows->addWidget(createRow(Voice));
    m_rows->addWidget(createRow(Cw));
    m_rows->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 6, 10, 6);
    layout->setSpacing(6);
    layout->addWidget(m_setButton);
    layout->addWidget(m_rows, 1);

    connect(m_radio, &Radio::modeChanged, this, &KeyerPanel::followMode);
    connect(m_radio, &Radio::stateChanged, this, [this](Radio::State state) {
        if (state != Radio::State::Connected)
            cwFinished();
    });
    connect(m_radio, &Radio::cwStopped, this, &KeyerPanel::cwFinished);
    connect(m_keyer, &VoiceKeyer::activeChanged, this, &KeyerPanel::refresh);
    connect(&m_local, &LocalAudio::playbackFinished, this, [this] {
        m_listening = -1;
        refresh();
    });
    m_clock.start();
    m_sendingTimer.setSingleShot(true);
    connect(&m_sendingTimer, &QTimer::timeout, this, [this] {
        while (!m_sending.isEmpty() && m_sending.first().endMs <= m_clock.elapsed())
            m_sending.removeFirst();
        if (!m_sending.isEmpty())
            m_sendingTimer.start(int(m_sending.first().endMs - m_clock.elapsed()) + 1);
        refresh();
    });

    load();
    showSet(Voice);
}

QWidget *KeyerPanel::createRow(Set set)
{
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    for (int i = 0; i < kButtons; ++i) {
        auto *button = new KeyerButton;
        m_slots[set][i].button = button;
        connect(button, &QPushButton::clicked, this, [this, set, i] { press(set, i, false); });
        connect(button, &QWidget::customContextMenuRequested, this,
                [this, set, i](const QPoint &position) { showMenu(set, i, position); });
        layout->addWidget(button, 1);
    }
    if (set == Voice) {
        m_listenButton = new QPushButton(tr("LISTEN"));
        m_listenButton->setFocusPolicy(Qt::NoFocus);
        m_listenButton->setCheckable(true);
        m_listenButton->setToolTip(tr("While this is on, the voice buttons play on this computer's speakers and "
                                      "don't transmit"));
        layout->addWidget(m_listenButton);
    }
    return row;
}

QString KeyerPanel::recordingPath(int index) const
{
    return QDir(m_directory).filePath(QStringLiteral("message-%1.wav").arg(index + 1));
}

void KeyerPanel::load()
{
    const QSettings settings;
    for (const Set set : {Voice, Cw}) {
        for (int i = 0; i < kButtons; ++i) {
            Slot &slot = m_slots[set][i];
            slot.label = settings.value(settingsKey(set, i, "label")).toString();
            slot.text = settings.value(settingsKey(set, i, "text")).toString();
            slot.assigned = set == Cw ? !slot.text.isEmpty() : QFile::exists(recordingPath(i));
        }
    }
}

void KeyerPanel::save(Set set, int index)
{
    const Slot &slot = m_slots[set][index];
    QSettings settings;
    settings.setValue(settingsKey(set, index, "label"), slot.label);
    if (set == Cw)
        settings.setValue(settingsKey(set, index, "text"), slot.text);
}

void KeyerPanel::showSet(Set set)
{
    m_set = set;
    m_rows->setCurrentIndex(set);
    m_setButton->setText(set == Cw ? tr("CW ⇄") : tr("VOICE ⇄"));
    m_setButton->setToolTip((set == Cw ? tr("CW macros. Click to see the voice messages.")
                                       : tr("Voice messages. Click to see the CW macros."))
                            + QLatin1Char('\n') + tr("The row follows the radio's mode."));
    refresh();
}

void KeyerPanel::followMode()
{
    const bool cw = isCwMode(m_radio->mode());
    if (!cw)
        cwFinished();
    showSet(cw ? Cw : Voice);
}

void KeyerPanel::refresh()
{
    for (const Set set : {Voice, Cw}) {
        for (int i = 0; i < kButtons; ++i) {
            const Slot &slot = m_slots[set][i];
            const bool sending = set == Voice ? m_keyer->activeSlot() == i
                                              : std::any_of(m_sending.cbegin(), m_sending.cend(),
                                                            [i](const Sending &s) { return s.index == i; });
            slot.button->setLook(sending                              ? "sending"
                                 : set == Voice && m_listening == i ? "listening"
                                 : slot.assigned                    ? "ready"
                                                                    : "blank");
            const QString name = !slot.label.isEmpty() ? slot.label
                                 : !slot.assigned      ? tr("empty")
                                 : set == Cw           ? slot.text
                                                       : tr("Message %1").arg(i + 1);
            slot.button->setLabel(QStringLiteral("%1  %2").arg(i + 1).arg(name));

            QStringList tip;
            if (!slot.assigned) {
                tip << (set == Cw ? tr("Nothing assigned. Click to enter a CW macro.")
                                  : tr("Nothing recorded. Click to record a message."));
            } else {
                tip << name;
                if (set == Cw && name != slot.text)
                    tip << slot.text;
                tip << (set == Cw ? tr("Click or %1 to send it, again to stop. Right-click to change it.")
                                  : tr("Click or %1 to transmit it, again to stop. Right-click to listen or "
                                       "change it."))
                           .arg(shortcutText(i));
            }
            slot.button->setToolTip(tip.join(QLatin1Char('\n')));
        }
    }
}

void KeyerPanel::activate(int index)
{
    if (index >= 0 && index < kButtons)
        press(m_set, index, true);
}

void KeyerPanel::press(Set set, int index, bool fromKeyboard)
{
    if (!m_slots[set][index].assigned) {
        if (fromKeyboard)
            emit message(tr("Button %1 is empty. Click it to set it up.").arg(index + 1));
        else
            setUp(set, index);
    } else if (set == Cw) {
        sendCw(index);
    } else if (m_listenButton->isChecked() && m_keyer->activeSlot() < 0) {
        listen(index);
    } else {
        sendVoice(index);
    }
}

void KeyerPanel::showMenu(Set set, int index, const QPoint &position)
{
    QMenu menu;
    if (set == Voice && m_slots[set][index].assigned) {
        QAction *play = menu.addAction(m_listening == index ? tr("Stop Listening") : tr("Listen (No Transmit)"), this,
                                       [this, index] { listen(index); });
        play->setEnabled(m_keyer->activeSlot() < 0);
    }
    menu.addAction(tr("Set Up…"), this, [this, set, index] { setUp(set, index); });
    menu.exec(m_slots[set][index].button->mapToGlobal(position));
}

// --------------------------------------------------------------------- voice

void KeyerPanel::sendVoice(int index)
{
    const int active = m_keyer->activeSlot();
    if (active >= 0) {
        if (active == index)
            m_keyer->stop();
        else
            emit message(tr("Another message is being sent. Press its button to stop it."));
        return;
    }
    m_local.stopPlaying();
    m_listening = -1;
    refresh();
    QString error;
    auto samples = voice::load(recordingPath(index), &error);
    if (!samples) {
        emit message(tr("Couldn't use the recording: %1.").arg(error));
        return;
    }
    const float level = float(voiceTransmitLevel()) / 100.f;
    for (float &v : *samples)
        v *= level;
    m_keyer->transmit(index, *samples);
}

void KeyerPanel::listen(int index)
{
    const bool stopping = m_listening == index;
    m_local.stopPlaying();
    m_listening = -1;
    if (!stopping) {
        QString error;
        const auto samples = voice::load(recordingPath(index), &error);
        if (!samples)
            emit message(tr("Couldn't use the recording: %1.").arg(error));
        else if (!m_local.play(*samples, savedSpeakers(), &error))
            emit message(error);
        else
            m_listening = index;
    }
    refresh();
}

// ------------------------------------------------------------------------ CW

void KeyerPanel::sendCw(int index)
{
    if (std::any_of(m_sending.cbegin(), m_sending.cend(), [index](const Sending &s) { return s.index == index; })) {
        m_radio->stopCw();   // cwStopped clears m_sending
        return;
    }
    if (m_radio->state() != Radio::State::Connected) {
        emit message(tr("Connect the radio to send a CW macro."));
        return;
    }
    if (!isCwMode(m_radio->mode())) {
        emit message(tr("CW macros are sent in CW and CW-R."));
        return;
    }
    if (!m_radio->vox())
        emit message(tr("Sidetone only: BREAK-IN is off."));
    const QString text = m_slots[Cw][index].text;
    // Another macro still going: this one follows it.
    const qint64 start = m_sending.isEmpty() ? m_clock.elapsed() : m_sending.last().endMs;
    constexpr int kMarginMs = 400;   // the trip to the radio, and its word gap
    m_sending.append({index, start + kMarginMs + cwDurationMs(cwText(text), m_radio->keyerSpeed().value_or(20))});
    m_radio->sendCw(text);
    if (!m_sending.isEmpty())
        m_sendingTimer.start(int(std::max<qint64>(m_sending.first().endMs - m_clock.elapsed(), 0)) + 1);
    refresh();
}

void KeyerPanel::cwFinished()
{
    m_sendingTimer.stop();
    m_sending.clear();
    refresh();
}

// -------------------------------------------------------------------- set-up

void KeyerPanel::setUp(Set set, int index)
{
    m_local.stopPlaying();
    m_listening = -1;
    refresh();
    if (set == Cw)
        setUpCw(index);
    else
        setUpVoice(index);
    refresh();
}

void KeyerPanel::setUpVoice(int index)
{
    if (m_keyer->activeSlot() >= 0) {
        emit message(tr("Wait until the message has been sent."));
        return;
    }
    Slot &slot = m_slots[Voice][index];
    const QString path = recordingPath(index);
    QString error;
    std::optional<QList<float>> recording;
    if (slot.assigned) {
        recording = voice::load(path, &error);
        if (!recording)
            emit message(tr("Couldn't use the recording: %1.").arg(error));
    }
    VoiceDialog dialog(index + 1, slot.label, recording.value_or(QList<float>()), window());
    if (dialog.exec() != QDialog::Accepted)
        return;
    if (dialog.recordingChanged()) {
        if (dialog.recording().isEmpty()) {
            if (QFile::exists(path) && !QFile::remove(path)) {
                emit message(tr("Couldn't delete the recording."));
                return;
            }
        } else {
            QDir().mkpath(m_directory);
            if (!voice::save(path, dialog.recording(), &error)) {
                emit message(tr("Couldn't save the recording: %1").arg(error));
                return;
            }
        }
    }
    slot.label = dialog.label();
    slot.assigned = QFile::exists(path);
    save(Voice, index);
}

void KeyerPanel::setUpCw(int index)
{
    Slot &slot = m_slots[Cw][index];
    CwMacroDialog dialog(index + 1, slot.label, slot.text, m_radio->keyerSpeed().value_or(20), window());
    if (dialog.exec() != QDialog::Accepted)
        return;
    slot.label = dialog.label();
    slot.text = dialog.text();
    slot.assigned = !slot.text.isEmpty();
    save(Cw, index);
}
