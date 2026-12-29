#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace ts590 {

// A recorded voice message: mono at 48 kHz, kept as an ordinary 16-bit WAV
// file so it can also be made or edited in any audio program.
namespace voice {

constexpr int kMaxSeconds = 60;

bool save(const QString &path, const QList<float> &samples, QString *error = nullptr);
// 16-bit PCM WAV at any rate; the channels are mixed. Longer than
// kMaxSeconds is refused, so a wrong file can't hold the radio in transmit.
std::optional<QList<float>> load(const QString &path, QString *error = nullptr);

// Readies a fresh recording: cuts the silence before and after the speech and
// brings the loudest peak to just under full scale, boosting by at most
// 30 dB so noise isn't blown up. False if there's nothing there: a muted or
// wrong microphone.
bool prepare(QList<float> &samples);

}   // namespace voice
}   // namespace ts590
