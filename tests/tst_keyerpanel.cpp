#include "KeyerPanel.h"
#include "SimulatorTransport.h"
#include "VoiceKeyer.h"
#include "VoiceMessage.h"

#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

using namespace ts590;

// The panel on the simulator, with no sound card: its buttons, what they
// say, and which set shows in each mode.
class TestKeyerPanel : public QObject
{
    Q_OBJECT

    std::unique_ptr<QTemporaryDir> m_dir;
    std::unique_ptr<Radio> m_radio;
    std::unique_ptr<VoiceKeyer> m_keyer;
    std::unique_ptr<KeyerPanel> m_panel;
    SimulatorTransport *m_sim = nullptr;
    qsizetype m_queued = 0;

    QList<QPushButton *> buttons(int set) const
    {
        QList<QPushButton *> found;
        for (QPushButton *button : m_panel->findChild<QStackedWidget *>()->widget(set)->findChildren<QPushButton *>()) {
            if (button->property("keyer").isValid())
                found << button;
        }
        return found;
    }
    static QString look(const QPushButton *button) { return button->property("keyer").toString(); }
    int shown() const { return m_panel->findChild<QStackedWidget *>()->currentIndex(); }

    void setMode(Mode mode)
    {
        m_radio->setMode(mode);
        QTRY_COMPARE(m_radio->mode(), mode);
    }

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(QStringLiteral("590Ctrl-test"));
        QCoreApplication::setApplicationName(QStringLiteral("tst_keyerpanel"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
    }

    void init()
    {
        m_dir = std::make_unique<QTemporaryDir>();
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir->path());
        {
            QSettings settings;
            settings.clear();
            settings.setValue(QStringLiteral("cwMacros/1/label"), QStringLiteral("CQ"));
            settings.setValue(QStringLiteral("cwMacros/1/text"), QStringLiteral("CQ CQ TEST"));
            settings.setValue(QStringLiteral("voiceMessages/2/label"), QStringLiteral("Report"));
        }
        QVERIFY(voice::save(m_dir->filePath(QStringLiteral("message-2.wav")), QList<float>(24'000, 0.5f)));
        m_queued = 0;
        m_radio = std::make_unique<Radio>();
        auto transport = std::make_unique<SimulatorTransport>();
        m_sim = transport.get();
        m_radio->connectTransport(std::move(transport));
        m_radio->setMeterPolling(false);
        QTRY_VERIFY(m_radio->state() == Radio::State::Connected && m_radio->link()->pendingCount() == 0);
        m_radio->writeMenuItem(MenuBank::A, menuNumbersFor(m_radio->modelId()).dataModulation, "1");
        m_keyer = std::make_unique<VoiceKeyer>(
            m_radio.get(), VoiceKeyer::Audio{[](QString *) { return true; }, [] {},
                                             [this](const float *, qsizetype count) { m_queued += count; },
                                             [this] { m_queued = 0; }, [this] { return m_queued; }});
        m_panel = std::make_unique<KeyerPanel>(m_radio.get(), m_keyer.get(), m_dir->path());
    }

    void cleanup()
    {
        m_panel.reset();
        m_keyer.reset();
        m_radio.reset();
    }

    void showsWhatIsAssigned()
    {
        QCOMPARE(buttons(0).size(), 6);
        QCOMPARE(buttons(1).size(), 6);
        QCOMPARE(look(buttons(0)[0]), QStringLiteral("blank"));
        QCOMPARE(look(buttons(0)[1]), QStringLiteral("ready"));
        QCOMPARE(look(buttons(1)[0]), QStringLiteral("ready"));
        QCOMPARE(look(buttons(1)[1]), QStringLiteral("blank"));
    }

    void followsTheMode()
    {
        QCOMPARE(shown(), 0);
        setMode(Mode::CW);
        QCOMPARE(shown(), 1);
        setMode(Mode::CWR);
        QCOMPARE(shown(), 1);
        for (Mode mode : {Mode::LSB, Mode::FSK, Mode::FM, Mode::AM}) {
            setMode(mode);
            QCOMPARE(shown(), 0);
        }
    }

    void sendsCw()
    {
        setMode(Mode::CW);
        m_panel->activate(0);
        QCOMPARE(look(buttons(1)[0]), QStringLiteral("sending"));
        QTRY_VERIFY(m_sim->keyedCw().contains("CQ CQ TEST"));
        m_panel->activate(0);   // again: stop
        QCOMPARE(look(buttons(1)[0]), QStringLiteral("ready"));
        QTRY_VERIFY(m_sim->received().contains("KY0"));

        QSignalSpy messages(m_panel.get(), &KeyerPanel::message);
        m_panel->activate(1);   // empty: says so
        QCOMPARE(messages.count(), 1);
    }

    void sendsVoice()
    {
        m_panel->activate(1);
        QTRY_VERIFY(m_sim->transmitting());
        QCOMPARE(look(buttons(0)[1]), QStringLiteral("sending"));
        m_panel->activate(1);
        QTRY_VERIFY(!m_sim->transmitting());
        QCOMPARE(look(buttons(0)[1]), QStringLiteral("ready"));
    }

    void leavingVoiceModesStopsTheMessage()
    {
        m_panel->activate(1);
        QTRY_VERIFY(m_sim->transmitting());
        setMode(Mode::CW);
        QCOMPARE(m_keyer->activeSlot(), -1);
        QTRY_VERIFY(!m_sim->transmitting());
    }
};

QTEST_MAIN(TestKeyerPanel)
#include "tst_keyerpanel.moc"
