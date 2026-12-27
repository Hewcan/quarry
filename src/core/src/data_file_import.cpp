#include "data_file_source.h"
#include "data_import_worker.h"

#include <quarry/data_file_import.h>

#include <QFileInfo>
#include <QThread>

#include <new>

namespace quarry {

namespace {

void registerMetaTypes()
{
    static const bool done = [] {
        qRegisterMetaType<quarry::Error>();
        qRegisterMetaType<quarry::DataImportResult>();
        return true;
    }();
    Q_UNUSED(done)
}

Result<std::vector<DataFileTable>> inspect(const QString &filePath, int previewRows)
{
    auto opened = DataFileSource::open(filePath);
    if (!opened)
        return Unexpected { opened.error() };
    DataFileSource &source = *opened.value();
    std::vector<DataFileTable> tables;
    for (const QString &sheet : source.sheets()) {
        Result<TableScan> scanned = scanTable(source, sheet, qMax(0, previewRows), true);
        if (!scanned)
            return Unexpected { scanned.error() };
        TableScan scan = std::move(scanned).value();
        if (!scan.hasHeader)
            continue;
        DataFileTable table;
        table.sheet = sheet;
        table.tableName = sheet.isEmpty() ? QFileInfo(filePath).completeBaseName() : sheet;
        if (table.tableName.isEmpty())
            table.tableName = QFileInfo(filePath).fileName();
        const QStringList names = columnNames(scan.header, scan.width);
        for (int c = 0; c < scan.width; ++c)
            table.columns.push_back({ names.at(c), columnType(scan, c) });
        table.previewRows = std::move(scan.preview);
        tables.push_back(std::move(table));
    }
    if (tables.empty())
        return Unexpected { dataFileError(ErrorKind::NotFound,
                                          DataFileText::tr("The file has no data."), filePath) };
    return tables;
}

} // namespace

bool isDataFile(const QString &filePath)
{
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    return suffix == u"csv" || suffix == u"tsv" || suffix == u"xlsx";
}

Result<std::vector<DataFileTable>> inspectDataFile(const QString &filePath, int previewRows)
{
    try {
        return inspect(filePath, previewRows);
    } catch (const std::bad_alloc &) {
        return Unexpected { dataFileError(
            ErrorKind::Internal, DataFileText::tr("There is not enough memory for this file.")) };
    }
}

DataFileImporter::DataFileImporter(QObject *parent)
    : QObject(parent)
{
    registerMetaTypes();
}

DataFileImporter::~DataFileImporter()
{
    if (!m_thread)
        return;
    m_cancel->store(true);
    m_thread->wait();
    delete m_thread;
}

void DataFileImporter::start(DataImportOptions options)
{
    if (m_thread)
        return;
    m_cancel = std::make_shared<std::atomic_bool>(false);
    // A child of this object but used from the thread only; the destructor joins before it dies.
    auto *worker = new DataFileImportWorker(std::move(options), m_cancel);
    worker->setParent(this);
    // Queued: the signals are emitted on the import thread.
    const auto q = Qt::QueuedConnection;
    connect(worker, &DataFileImportWorker::progress, this, &DataFileImporter::progress, q);
    connect(worker, &DataFileImportWorker::finished, this, &DataFileImporter::finished, q);
    connect(worker, &DataFileImportWorker::failed, this, &DataFileImporter::failed, q);
    connect(worker, &DataFileImportWorker::cancelled, this, &DataFileImporter::cancelled, q);
    m_thread = QThread::create([worker] { worker->run(); });
    m_thread->start();
}

void DataFileImporter::cancel()
{
    if (m_cancel)
        m_cancel->store(true);
}

} // namespace quarry
