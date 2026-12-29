#pragma once

#include "Radio.h"

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QTimer>

#include <functional>

namespace ts590 {

// Transmits recorded voice messages: keys the radio with DATA SEND, which
// takes its audio from USB instead of the microphone, plays the message into
// the USB codec and unkeys. However it ends (played out, stopped, refused,
// audio lost, or stalled) the radio is unkeyed, unless someone else has
// taken over the transmission in the meantime.
class VoiceKeyer : public QObject
{
    Q_OBJECT

public:
    // The radio's USB audio output, as functions so tests need no sound card.
    struct Audio {
        std::function<bool(QString *error)> hold;   // start it
        std::function<void()> drop;
        std::function<void(const float *, qsizetype)> play;
        std::function<void()> clear;
        std::function<qsizetype()> queued;          // frames not yet played, at 48 kHz
    };

    VoiceKeyer(Radio *radio, Audio audio, QObject *parent = nullptr);
    ~VoiceKeyer() override;

    static bool modeSupported(Mode mode);   // LSB, USB, FM, AM

    // Sends `samples` (mono, 48 kHz). `slot` is the caller's number for it.
    // False, with a message, if it can't be sent now.
    bool transmit(int slot, const QList<float> &samples);
    void stop();
    // The USB audio stopped by itself.
    void audioFailed(const QString &error);
    int activeSlot() const { return m_slot; }   // -1: idle

signals:
    void activeChanged(int slot);
    void message(const QString &text);

private:
    enum class Stage { Idle, Checking, Playing, Tail };

    void onMenuItem(MenuBank bank, int number, const QByteArray &value);
    void onTransmitRequested(bool on);
    void keyUp();
    void tick();
    void finish(bool unkey);

    Radio *m_radio;
    Audio m_audio;
    Stage m_stage = Stage::Idle;
    int m_slot = -1;
    bool m_keying = false;   // our own transmit request is being made
    QList<float> m_samples;
    QTimer m_timer;
    QElapsedTimer m_elapsed;   // since the stage began
    qint64 m_limitMs = 0;
};

}   // namespace ts590
