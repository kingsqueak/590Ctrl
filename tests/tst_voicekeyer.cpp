#include "PcmFormat.h"
#include "SimulatorTransport.h"
#include "VoiceKeyer.h"
#include "VoiceMessage.h"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace ts590;

namespace {

QList<float> tone(double seconds, float amplitude)
{
    QList<float> samples(qsizetype(seconds * kAudioRate));
    for (qsizetype i = 0; i < samples.size(); ++i)
        samples[i] = amplitude * float(std::sin(2 * std::numbers::pi * 1000 * double(i) / kAudioRate));
    return samples;
}

}   // namespace

class TestVoiceKeyer : public QObject
{
    Q_OBJECT

    // The radio's USB audio, played by hand.
    struct FakeAudio {
        bool works = true;
        bool held = false;
        qsizetype played = 0;
        qsizetype queued = 0;

        VoiceKeyer::Audio functions()
        {
            return {[this](QString *error) {
                        held = works;
                        if (!works)
                            *error = QStringLiteral("no audio");
                        return works;
                    },
                    [this] { held = false; },
                    [this](const float *, qsizetype count) {
                        played += count;
                        queued += count;
                    },
                    [this] { queued = 0; }, [this] { return queued; }};
        }
    };

    SimulatorTransport *connectSim(Radio &radio, const QByteArray &dataMenu = "1")
    {
        auto transport = std::make_unique<SimulatorTransport>();
        SimulatorTransport *sim = transport.get();
        radio.connectTransport(std::move(transport));
        radio.setMeterPolling(false);
        settle(radio);
        radio.writeMenuItem(MenuBank::A, menuNumbersFor(radio.modelId()).dataModulation, dataMenu);
        settle(radio);
        return sim;
    }

    static void settle(Radio &radio)
    {
        QTRY_VERIFY(radio.state() == Radio::State::Connected && radio.link()->pendingCount() == 0);
    }

private slots:
    void sendsAndUnkeys()
    {
        Radio radio;
        SimulatorTransport *sim = connectSim(radio);
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        QVERIFY(keyer.transmit(2, tone(0.5, 0.5f)));
        QCOMPARE(keyer.activeSlot(), 2);
        QTRY_VERIFY(sim->transmitting());
        QVERIFY(sim->received().contains("TX1"));   // USB audio, not the microphone
        QVERIFY(audio.held);
        QVERIFY(audio.played > kAudioRate / 2);     // the message and its lead-in
        QTest::qWait(300);
        QVERIFY(sim->transmitting());               // still playing
        audio.queued = 0;
        QTRY_VERIFY(!sim->transmitting());
        QTRY_COMPARE(keyer.activeSlot(), -1);
        QVERIFY(!audio.held);
    }

    void stopUnkeysAtOnce()
    {
        Radio radio;
        SimulatorTransport *sim = connectSim(radio);
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        keyer.transmit(0, tone(5, 0.5f));
        QTRY_VERIFY(sim->transmitting());
        keyer.stop();
        QCOMPARE(keyer.activeSlot(), -1);
        QCOMPARE(audio.queued, 0);
        QTRY_VERIFY(!sim->transmitting());
    }

    void stopBeforeKeyingNeverKeys()
    {
        Radio radio;
        SimulatorTransport *sim = connectSim(radio);
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        keyer.transmit(0, tone(1, 0.5f));
        keyer.stop();
        QTest::qWait(200);
        QVERIFY(!sim->received().contains("TX1"));
    }

    void refusesWhenItCant()
    {
        Radio radio;
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        QSignalSpy messages(&keyer, &VoiceKeyer::message);
        QVERIFY(!keyer.transmit(0, tone(1, 0.5f)));   // not connected
        QCOMPARE(messages.count(), 1);

        SimulatorTransport *sim = connectSim(radio, "0");   // DATA SEND from ACC2
        QVERIFY(keyer.transmit(0, tone(1, 0.5f)));
        QTRY_COMPARE(keyer.activeSlot(), -1);
        QCOMPARE(messages.count(), 2);

        radio.writeMenuItem(MenuBank::A, menuNumbersFor(radio.modelId()).dataModulation, "1");
        settle(radio);
        audio.works = false;
        QVERIFY(keyer.transmit(0, tone(1, 0.5f)));
        QTRY_COMPARE(keyer.activeSlot(), -1);
        QCOMPARE(messages.last().first().toString(), QStringLiteral("no audio"));

        radio.setMode(Mode::CW);
        QTRY_COMPARE(radio.mode(), Mode::CW);
        QVERIFY(!keyer.transmit(0, tone(1, 0.5f)));
        QVERIFY(!sim->received().contains("TX1"));
    }

    void lostAudioUnkeys()
    {
        Radio radio;
        SimulatorTransport *sim = connectSim(radio);
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        keyer.transmit(0, tone(5, 0.5f));
        QTRY_VERIFY(sim->transmitting());
        keyer.audioFailed(QStringLiteral("unplugged"));
        QTRY_VERIFY(!sim->transmitting());
    }

    void stalledAudioUnkeys()
    {
        Radio radio;
        SimulatorTransport *sim = connectSim(radio);
        FakeAudio audio;   // never plays anything out
        VoiceKeyer keyer(&radio, audio.functions());
        keyer.transmit(0, tone(0.2, 0.5f));
        QTRY_VERIFY(sim->transmitting());
        QTRY_VERIFY_WITH_TIMEOUT(!sim->transmitting(), 6000);
        QCOMPARE(keyer.activeSlot(), -1);
    }

    // The operator presses TX during a message: the message ends, and the
    // radio stays keyed for them.
    void anotherKeyTakesOver()
    {
        Radio radio;
        SimulatorTransport *sim = connectSim(radio);
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        keyer.transmit(0, tone(5, 0.5f));
        QTRY_VERIFY(sim->transmitting());
        radio.setTransmit(true);
        QCOMPARE(keyer.activeSlot(), -1);
        QTest::qWait(300);
        QVERIFY(sim->transmitting());
        QCOMPARE(sim->received().last(), QByteArray("TX0"));
    }

    void radioBackOnReceiveEndsIt()
    {
        Radio radio;
        SimulatorTransport *sim = connectSim(radio);
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        keyer.transmit(0, tone(5, 0.5f));
        QTRY_VERIFY(radio.transmitting());
        sim->simulateTransmit(false);   // its time-out timer
        QTRY_COMPARE(keyer.activeSlot(), -1);
        QVERIFY(!audio.held);
    }

    void disconnectUnkeys()
    {
        Radio radio;
        connectSim(radio);
        FakeAudio audio;
        VoiceKeyer keyer(&radio, audio.functions());
        keyer.transmit(0, tone(5, 0.5f));
        QTRY_VERIFY(audio.held);
        radio.disconnectFromRadio();
        QCOMPARE(keyer.activeSlot(), -1);
        QVERIFY(!audio.held);
    }

    void savesAndLoads()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("m.wav"));
        const QList<float> samples = tone(0.25, 0.5f);
        QVERIFY(voice::save(path, samples));
        const auto loaded = voice::load(path);
        QVERIFY(loaded);
        QCOMPARE(loaded->size(), samples.size());
        for (qsizetype i = 0; i < samples.size(); ++i)
            QVERIFY(std::abs(loaded->at(i) - samples[i]) < 0.001f);

        QString error;
        QVERIFY(!voice::load(dir.filePath(QStringLiteral("none.wav")), &error));
        QVERIFY(!error.isEmpty());
        QFile bad(path);
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("RIFFxxxxWAVEfmt ");
        bad.close();
        QVERIFY(!voice::load(path));
        QVERIFY(voice::save(path, QList<float>(qsizetype(voice::kMaxSeconds + 1) * kAudioRate, 0.1f)));
        QVERIFY(!voice::load(path));   // too long
    }

    void preparesRecordings()
    {
        QList<float> samples(kAudioRate, 0.f);   // a second of silence each side
        samples += tone(1, 0.1f);
        samples += QList<float>(kAudioRate, 0.f);
        QVERIFY(voice::prepare(samples));
        QVERIFY(std::abs(double(samples.size()) / kAudioRate - 1.2) < 0.01);
        QVERIFY(std::abs(*std::max_element(samples.cbegin(), samples.cend()) - 0.89f) < 0.01f);

        QList<float> silence(kAudioRate, 0.0005f);
        QVERIFY(!voice::prepare(silence));
    }

    void timesCw()
    {
        // PARIS with its word gap is 50 units: 60 s / (20 x 50) each.
        QCOMPARE(cwDurationMs("PARIS ", 20), 3000);
        QCOMPARE(cwDurationMs("PARIS PARIS ", 40), 3000);
    }
};

QTEST_GUILESS_MAIN(TestVoiceKeyer)
#include "tst_voicekeyer.moc"
