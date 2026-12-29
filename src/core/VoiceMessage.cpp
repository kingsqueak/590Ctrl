#include "VoiceMessage.h"

#include "PcmFormat.h"
#include "Resampler.h"

#include <QCoreApplication>
#include <QFile>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ts590::voice {

namespace {

constexpr float kSilence = 0.003f;   // -50 dBFS
constexpr float kPeak = 0.89f;       // -1 dBFS
constexpr float kMaxGain = 31.6f;    // 30 dB
constexpr float kSpeech = 0.01f;     // quieter than this, next to the peak, is silence
constexpr qsizetype kMargin = kAudioRate / 10;   // kept around the speech

QString text(const char *source)
{
    return QCoreApplication::translate("VoiceMessage", source);
}

template <typename T>
void append(QByteArray &out, T value)
{
    char bytes[sizeof(T)];
    qToLittleEndian(value, bytes);
    out.append(bytes, sizeof bytes);
}

}   // namespace

bool save(const QString &path, const QList<float> &samples, QString *error)
{
    const quint32 dataBytes = quint32(samples.size() * 2);
    QByteArray out;
    out.reserve(44 + dataBytes);
    out += "RIFF";
    append<quint32>(out, 36 + dataBytes);
    out += "WAVEfmt ";
    append<quint32>(out, 16);
    append<quint16>(out, 1);   // PCM
    append<quint16>(out, 1);   // mono
    append<quint32>(out, kAudioRate);
    append<quint32>(out, kAudioRate * 2);
    append<quint16>(out, 2);
    append<quint16>(out, 16);
    out += "data";
    append<quint32>(out, dataBytes);
    for (float v : samples)
        append<qint16>(out, qint16(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f)));

    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly) && file.write(out) == out.size() && file.commit())
        return true;
    if (error)
        *error = file.errorString();
    return false;
}

std::optional<QList<float>> load(const QString &path, QString *error)
{
    const auto fail = [error](const QString &message) -> std::optional<QList<float>> {
        if (error)
            *error = message;
        return std::nullopt;
    };
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(file.errorString());
    const QByteArray header = file.read(12);
    if (header.size() < 12 || !header.startsWith("RIFF") || header.sliced(8) != "WAVE")
        return fail(text("not a WAV file"));

    int channels = 0;
    int rate = 0;
    for (;;) {
        const QByteArray chunk = file.read(8);
        if (chunk.size() < 8)
            return fail(text("no audio in the file"));
        const quint32 size = qFromLittleEndian<quint32>(chunk.constData() + 4);
        if (chunk.startsWith("fmt ")) {
            const QByteArray format = file.read(std::min<quint32>(size, 64));
            if (format.size() < 16)
                return fail(text("not a WAV file"));
            const char *p = format.constData();
            channels = qFromLittleEndian<quint16>(p + 2);
            rate = int(qFromLittleEndian<quint32>(p + 4));
            if (qFromLittleEndian<quint16>(p) != 1 || qFromLittleEndian<quint16>(p + 14) != 16 || channels < 1
                || channels > 8 || rate < 8'000 || rate > 192'000)
                return fail(text("only 16-bit PCM WAV files can be used"));
            file.seek(file.pos() + (size - format.size()) + (size & 1));
        } else if (chunk.startsWith("data")) {
            if (channels == 0)
                return fail(text("not a WAV file"));
            const qint64 limit = qint64(kMaxSeconds) * rate * channels * 2;
            const QByteArray data = file.read(std::min<qint64>(size, limit + channels * 2));
            if (data.size() > limit)
                return fail(text("longer than %1 seconds").arg(kMaxSeconds));
            const qsizetype frames = data.size() / (channels * 2);
            QList<float> mono(frames);
            const char *p = data.constData();
            for (float &out : mono) {
                float sum = 0;
                for (int c = 0; c < channels; ++c, p += 2)
                    sum += qFromLittleEndian<qint16>(p) / 32768.f;
                out = sum / channels;
            }
            if (mono.isEmpty())
                return fail(text("no audio in the file"));
            return rate == kAudioRate ? mono : RateConverter(rate, kAudioRate).process(mono.constData(), frames);
        } else {
            file.seek(file.pos() + size + (size & 1));
        }
    }
}

bool prepare(QList<float> &samples)
{
    float peak = 0;
    for (float v : std::as_const(samples))
        peak = std::max(peak, std::abs(v));
    if (peak < kSilence)
        return false;
    const auto loud = [threshold = peak * kSpeech](float v) { return std::abs(v) >= threshold; };
    const auto first = std::find_if(samples.cbegin(), samples.cend(), loud);
    const auto last = std::find_if(samples.crbegin(), samples.crend(), loud);
    const qsizetype start = std::max<qsizetype>(first - samples.cbegin() - kMargin, 0);
    const qsizetype end = std::min<qsizetype>(samples.crend() - last + kMargin, samples.size());
    samples = samples.sliced(start, end - start);
    const float gain = std::min(kPeak / peak, kMaxGain);
    for (float &v : samples)
        v *= gain;
    return true;
}

}   // namespace ts590::voice
