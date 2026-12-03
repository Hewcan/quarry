#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QtTest>

// Guards CLAUDE.md's "no literal measures or colours in QML": sizes come from Theme.
class TstQmlLiterals : public QObject
{
    Q_OBJECT

private:
    static QStringList qmlFiles(const QString &sub)
    {
        QStringList out;
        QDirIterator it(QStringLiteral(QUARRY_QML_DIR) + sub, { QStringLiteral("*.qml") },
                        QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext())
            out << it.next();
        return out;
    }

    // Returns "file:line: text" for each line matching `pattern`.
    static QStringList scan(const QStringList &files, const QRegularExpression &pattern)
    {
        QStringList hits;
        for (const QString &path : files) {
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
                continue;
            int n = 0;
            while (!f.atEnd()) {
                const QString line = QString::fromUtf8(f.readLine()).trimmed();
                ++n;
                if (line.startsWith(QLatin1String("//")))
                    continue;
                if (pattern.match(line).hasMatch())
                    hits << QStringLiteral("%1:%2: %3")
                                .arg(QDir(QStringLiteral(QUARRY_QML_DIR)).relativeFilePath(path))
                                .arg(n)
                                .arg(line);
            }
        }
        return hits;
    }

private slots:
    void noLiteralBorderWidth()
    {
        // Any non-zero digit not part of a Theme.* token; `0` (no border) is allowed.
        const QRegularExpression re(
            QStringLiteral(R"(\bborder\.width:\s*[^/]*(?<![\w.])[1-9]\d*(?![\w.]))"));
        const QStringList hits = scan(qmlFiles({}), re);
        QVERIFY2(hits.isEmpty(),
                 qPrintable(QStringLiteral("Use Theme.borderWidth / Theme.focusRingWidth:\n")
                            + hits.join('\n')));
    }

    void controlsUseThemeMetrics()
    {
        const QRegularExpression re(QStringLiteral(
            R"(Qt\.rgba\(|\bopacity:.*\b0\.\d|\boverlap:\s*[1-9]|\bpadding:\s*[1-9]|\banchors\.margins:\s*[1-9])"));
        const QStringList hits = scan(qmlFiles(QStringLiteral("/Quarry/Controls")), re);
        QVERIFY2(hits.isEmpty(),
                 qPrintable(QStringLiteral("Use Theme metrics in controls:\n") + hits.join('\n')));
    }
};

QTEST_APPLESS_MAIN(TstQmlLiterals)
#include "tst_qml_literals.moc"
