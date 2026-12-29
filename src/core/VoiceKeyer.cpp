#include "VoiceKeyer.h"

#include "PcmFormat.h"

#include <utility>

namespace ts590 {

namespace {

constexpr int kTickMs = 20;
constexpr int kMenuAnswerMs = 1500;
// Silence before the message, while the radio switches to transmit.
constexpr int kLeadMs = 200;
// After the last sample leaves our buffer, the codec still has some to play.
constexpr int kTailMs = 150;
// Longer than the message by this much means the sound device has stalled.
constexpr int kStallMs = 3000;

}   // namespace

VoiceKeyer::VoiceKeyer(Radio *radio, Audio audio, QObject *parent)
    : QObject(parent)
    , m_radio(radio)
    , m_audio(std::move(audio))
{
    m_timer.setInterval(kTickMs);
    connect(&m_timer, &QTimer::timeout, this, &VoiceKeyer::tick);
    connect(m_radio, &Radio::menuItemRead, this, &VoiceKeyer::onMenuItem);
    connect(m_radio, &Radio::transmitRequested, this, &VoiceKeyer::onTransmitRequested);
    // Back on receive: refused, the radio's time-out timer, or its own keys.
    connect(m_radio, &Radio::transmitChanged, this, [this](bool transmitting) {
        if (!transmitting && (m_stage == Stage::Playing || m_stage == Stage::Tail))
            finish(true);
    });
    connect(m_radio, &Radio::modeChanged, this, [this](Mode mode, bool) {
        if (!modeSupported(mode))
            finish(true);
    });
    connect(m_radio, &Radio::stateChanged, this, [this](Radio::State state) {
        if (state != Radio::State::Connected)
            finish(false);   // Radio has unkeyed it on the way out
    });
}

VoiceKeyer::~VoiceKeyer()
{
    stop();
}

bool VoiceKeyer::modeSupported(Mode mode)
{
    return mode == Mode::LSB || mode == Mode::USB || mode == Mode::FM || mode == Mode::AM;
}

bool VoiceKeyer::transmit(int slot, const QList<float> &samples)
{
    if (m_stage != Stage::Idle || samples.isEmpty())
        return false;
    if (m_radio->state() != Radio::State::Connected) {
        emit message(tr("Connect the radio to transmit a voice message."));
        return false;
    }
    if (!modeSupported(m_radio->mode())) {
        emit message(tr("Voice messages are sent in LSB, USB, FM and AM."));
        return false;
    }
    if (m_radio->transmitting()) {
        emit message(tr("The radio is already transmitting."));
        return false;
    }
    m_samples = samples;
    m_slot = slot;
    m_stage = Stage::Checking;
    m_elapsed.start();
    m_timer.start();
    emit activeChanged(m_slot);
    // With DATA SEND set to ACC2 the radio would transmit silence.
    m_radio->readMenuItems(m_radio->menuBank().value_or(MenuBank::A),
                           {menuNumbersFor(m_radio->modelId()).dataModulation});
    return true;
}

void VoiceKeyer::stop()
{
    finish(true);
}

void VoiceKeyer::audioFailed(const QString &error)
{
    if (m_stage == Stage::Idle)
        return;
    finish(true);
    emit message(error);
}

void VoiceKeyer::onMenuItem(MenuBank bank, int number, const QByteArray &value)
{
    if (m_stage != Stage::Checking || number != menuNumbersFor(m_radio->modelId()).dataModulation
        || bank != m_radio->menuBank().value_or(bank))
        return;
    if (value.trimmed().toInt() != 1) {
        finish(false);
        emit message(tr("Not sent: the radio takes DATA SEND audio from ACC2. Set menu %1, DATA modulation line, "
                        "to USB on the Menu tab.")
                         .arg(number, 3, 10, QLatin1Char('0')));
        return;
    }
    keyUp();
}

void VoiceKeyer::keyUp()
{
    // Someone may have keyed it while the menu was being read.
    if (m_radio->transmitting()) {
        finish(false);
        emit message(tr("The radio is already transmitting."));
        return;
    }
    QString error;
    if (!m_audio.hold(&error)) {
        finish(false);
        emit message(error);
        return;
    }
    m_audio.clear();
    m_stage = Stage::Playing;
    m_elapsed.start();
    m_limitMs = kLeadMs + m_samples.size() * 1000 / kAudioRate + kStallMs;
    m_keying = true;
    m_radio->setDataTransmit(true);
    m_keying = false;
    const QList<float> lead(qsizetype(kLeadMs) * kAudioRate / 1000, 0.f);
    m_audio.play(lead.constData(), lead.size());
    m_audio.play(m_samples.constData(), m_samples.size());
}

// The TX buttons and TCI clients key the same radio. Keying hands the
// transmission over to them; unkeying ends the message too.
void VoiceKeyer::onTransmitRequested(bool)
{
    if (!m_keying)
        finish(false);
}

void VoiceKeyer::tick()
{
    switch (m_stage) {
    case Stage::Idle:
        break;
    case Stage::Checking:
        if (m_elapsed.elapsed() > kMenuAnswerMs) {
            finish(false);
            emit message(tr("Not sent: the radio didn't say where its DATA SEND audio comes from."));
        }
        break;
    case Stage::Playing:
        if (m_audio.queued() <= 0) {
            m_stage = Stage::Tail;
            m_elapsed.start();
        } else if (m_elapsed.elapsed() > m_limitMs) {
            finish(true);
            emit message(tr("The radio's USB audio stalled, so transmit was released."));
        }
        break;
    case Stage::Tail:
        if (m_elapsed.elapsed() >= kTailMs)
            finish(true);
        break;
    }
}

void VoiceKeyer::finish(bool unkey)
{
    const Stage stage = std::exchange(m_stage, Stage::Idle);
    if (stage == Stage::Idle)
        return;
    m_timer.stop();
    if (stage != Stage::Checking) {
        if (unkey) {
            m_keying = true;
            m_radio->setDataTransmit(false);
            m_keying = false;
        }
        m_audio.clear();
        m_audio.drop();
    }
    m_samples.clear();
    m_slot = -1;
    emit activeChanged(-1);
}

}   // namespace ts590
