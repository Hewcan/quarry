#include "single_instance.h"

#include <QSignalSpy>
#include <QTest>
#include <QThread>
#include <QUuid>

#include <memory>

using quarry::ui::SingleInstance;

class TstSingleInstance : public QObject
{
    Q_OBJECT

private slots:
    void aSecondLaunchHandsItsFilesOver()
    {
        const QString name = QUuid::createUuid().toString(QUuid::Id128);
        QVERIFY(!SingleInstance::send(name, {}));
        SingleInstance first;
        QVERIFY(first.listen(name));
        QSignalSpy received(&first, &SingleInstance::received);
        const QStringList files { QStringLiteral("/a.sql"), QStringLiteral("/a\u00f1o.sql") };
        bool sent = false;
        // send() blocks, the server needs this thread's event loop.
        const std::unique_ptr<QThread> second(
            QThread::create([&] { sent = SingleInstance::send(name, files); }));
        second->start();
        QTRY_COMPARE(received.size(), 1);
        QVERIFY(second->wait(5000));
        QVERIFY(sent);
        QCOMPARE(received.at(0).at(0).toStringList(), files);
    }
};

QTEST_GUILESS_MAIN(TstSingleInstance)
#include "tst_single_instance.moc"
