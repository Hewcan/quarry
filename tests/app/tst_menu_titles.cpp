#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QStringList>
#include <QtTest>

#include <algorithm>

namespace {

bool isIdentChar(QChar c)
{
    return c.isLetterOrNumber() || c == u'_';
}

// Skips a single-line or block comment or a quoted string starting at `i`. Returns the next index
// and adds any newlines crossed to `line`.
qsizetype skipTriviaOrString(QStringView src, qsizetype i, int &line)
{
    const qsizetype n = src.size();
    const QChar c = src[i];
    if (c == u'/' && i + 1 < n && src[i + 1] == u'/') {
        i += 2;
        while (i < n && src[i] != u'\n')
            ++i;
        return i;
    }
    if (c == u'/' && i + 1 < n && src[i + 1] == u'*') {
        i += 2;
        while (i + 1 < n && !(src[i] == u'*' && src[i + 1] == u'/')) {
            if (src[i] == u'\n')
                ++line;
            ++i;
        }
        return std::min(i + 2, n);
    }
    if (c == u'"' || c == u'\'') {
        const QChar quote = c;
        ++i;
        while (i < n) {
            if (src[i] == u'\\' && i + 1 < n) {
                if (src[i + 1] == u'\n')
                    ++line;
                i += 2;
                continue;
            }
            if (src[i] == u'\n')
                ++line;
            if (src[i] == quote)
                return i + 1;
            ++i;
        }
        return n;
    }
    return i;
}

bool isNonEmptyBindingValue(QStringView src, qsizetype i)
{
    const qsizetype n = src.size();
    while (i < n && (src[i] == u' ' || src[i] == u'\t'))
        ++i;
    if (i >= n || src[i] == u'\n' || src[i] == u'\r' || src[i] == u';' || src[i] == u'}')
        return false;
    if ((src[i] == u'"' || src[i] == u'\'') && i + 1 < n && src[i + 1] == src[i])
        return false;
    return true;
}

// Returns true if the QML object body starting at `{` (index `openBrace`) defines a non-empty
// top-level `title:` property binding.
bool blockHasTitle(QStringView src, qsizetype openBrace)
{
    const qsizetype n = src.size();
    int depth = 1;
    int unusedLine = 0;
    QChar lastSignificant = u'{';
    for (qsizetype i = openBrace + 1; i < n && depth > 0;) {
        const QChar c = src[i];
        const qsizetype skipped = skipTriviaOrString(src, i, unusedLine);
        if (skipped != i) {
            i = skipped;
            continue;
        }
        if (c == u'{') {
            ++depth;
            lastSignificant = c;
            ++i;
            continue;
        }
        if (c == u'}') {
            --depth;
            lastSignificant = c;
            ++i;
            continue;
        }
        if (depth == 1
            && (lastSignificant == u'{' || lastSignificant == u'\n' || lastSignificant == u';')
            && src.mid(i).startsWith(u"title") && (i + 5 >= n || !isIdentChar(src[i + 5]))) {
            qsizetype j = i + 5;
            while (j < n && (src[j] == u' ' || src[j] == u'\t'))
                ++j;
            if (j < n && src[j] == u':' && isNonEmptyBindingValue(src, j + 1))
                return true;
        }
        if (c == u'\n' || !c.isSpace())
            lastSignificant = c;
        ++i;
    }
    return false;
}

struct ScanResult
{
    int menuCount = 0;
    QStringList missing;
};

ScanResult scanQmlMenus(QStringView src, const QString &label)
{
    ScanResult result;
    const qsizetype n = src.size();
    int line = 1;
    for (qsizetype i = 0; i < n;) {
        const qsizetype skipped = skipTriviaOrString(src, i, line);
        if (skipped != i) {
            i = skipped;
            continue;
        }
        if (src[i] == u'\n') {
            ++line;
            ++i;
            continue;
        }
        if (src.mid(i).startsWith(u"QMenu") && (i == 0 || !isIdentChar(src[i - 1]))
            && (i + 5 >= n || !isIdentChar(src[i + 5]))) {
            const int menuLine = line;
            qsizetype j = i + 5;
            int probeLine = line;
            while (j < n) {
                if (src[j] == u'\n') {
                    ++probeLine;
                    ++j;
                } else if (src[j].isSpace()) {
                    ++j;
                } else if (src[j] == u'/' && j + 1 < n
                           && (src[j + 1] == u'/' || src[j + 1] == u'*')) {
                    j = skipTriviaOrString(src, j, probeLine);
                } else {
                    break;
                }
            }
            if (j < n && src[j] == u'{') {
                ++result.menuCount;
                if (!blockHasTitle(src, j))
                    result.missing << QStringLiteral("%1:%2").arg(label).arg(menuLine);
                i = j + 1;
                line = probeLine;
                continue;
            }
        }
        ++i;
    }
    return result;
}

} // namespace

class TstMenuTitles : public QObject
{
    Q_OBJECT

private slots:
    void scannerCatchesMissingAndEmptyTitles()
    {
        const QString sample = QStringLiteral("Item {\n"
                                              "    // QMenu { } in a comment is ignored\n"
                                              "    QMenu {\n"
                                              "        id: good\n"
                                              "        title: qsTr(\"Actions\")\n"
                                              "    }\n"
                                              "    QMenu {\n"
                                              "        id: missing\n"
                                              "        QMenuItem {\n"
                                              "            title: \"nested does not count\"\n"
                                              "        }\n"
                                              "    }\n"
                                              "    QMenu {\n"
                                              "        id: empty\n"
                                              "        title: \"\"\n"
                                              "    }\n"
                                              "}\n");
        const ScanResult r = scanQmlMenus(sample, QStringLiteral("sample.qml"));
        QCOMPARE(r.menuCount, 3);
        QCOMPARE(r.missing,
                 QStringList({ QStringLiteral("sample.qml:7"), QStringLiteral("sample.qml:13") }));
    }

    void everyAppMenuHasATitle()
    {
        const QString qmlRoot = QStringLiteral(QUARRY_APP_QML_DIR);
        QVERIFY2(QDir(qmlRoot).exists(), qPrintable(qmlRoot));

        int totalMenus = 0;
        QStringList missing;
        QDirIterator it(qmlRoot, { QStringLiteral("*.qml") }, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            QFile file(path);
            QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
            const QString text = QString::fromUtf8(file.readAll());
            const QString rel = QDir(qmlRoot).relativeFilePath(path);
            const ScanResult r = scanQmlMenus(text, rel);
            totalMenus += r.menuCount;
            missing << r.missing;
        }

        // Guard against the scanner silently finding nothing if the directory layout changes.
        QVERIFY2(totalMenus >= 8,
                 qPrintable(
                     QStringLiteral("expected at least 8 QMenu blocks, found %1").arg(totalMenus)));
        QVERIFY2(missing.isEmpty(),
                 qPrintable(QStringLiteral("QMenu without a title: %1")
                                .arg(missing.join(QStringLiteral(", ")))));
    }

    // lupdate does not scan core or the providers, so it marks their strings "vanished" and
    // lrelease then leaves them out: restore them before committing the .ts file.
    void noTranslationIsMarkedVanished()
    {
        QFile file(QStringLiteral(QUARRY_APP_QML_DIR "/../i18n/quarry_es.ts"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("type=\"vanished\""));
    }
};

QTEST_APPLESS_MAIN(TstMenuTitles)
#include "tst_menu_titles.moc"
