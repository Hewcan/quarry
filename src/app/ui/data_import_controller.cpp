#include "data_import_controller.h"

#include "connection_list_model.h"
#include "schema_tree_model.h"

#include <quarry/connection_store.h>

#include <QDir>
#include <QFileInfo>

#include <utility>

namespace quarry::ui {

namespace {

QVariantMap loadError(const QString &file, const QString &message, const QString &detail = {})
{
    return { { QStringLiteral("file"), file },
             { QStringLiteral("message"), message },
             { QStringLiteral("detail"), detail } };
}

} // namespace

DataImportController::DataImportController(QObject *parent)
    : QObject(parent)
    , m_tables(this)
{
    m_pool.setMaxThreadCount(1);
}

void DataImportController::setConnections(ConnectionController *connections)
{
    if (connections == m_connections)
        return;
    m_connections = connections;
    if (m_connections != nullptr) {
        ConnectionListModel *model = m_connections->model();
        const auto refresh = [this] { refreshDestinations(); };
        connect(model, &QAbstractItemModel::rowsInserted, this, refresh);
        connect(model, &QAbstractItemModel::rowsRemoved, this, refresh);
        connect(model, &QAbstractItemModel::dataChanged, this, refresh);
        connect(model, &QAbstractItemModel::modelReset, this, refresh);
    }
    emit connectionsChanged();
    refreshDestinations();
}

void DataImportController::refreshDestinations()
{
    QVariantList destinations;
    if (m_connections != nullptr) {
        const ConnectionListModel *model = m_connections->model();
        for (int row = 0; row < model->rowCount(); ++row) {
            const auto profile = model->profile(QUuid::fromString(
                model->data(model->index(row), ConnectionListModel::IdRole).toString()));
            if (!profile || profile->providerId != QLatin1String("sqlite")
                || !profile->acceptsDataFiles)
                continue;
            destinations.append(QVariantMap {
                { QStringLiteral("id"), profile->id.toString(QUuid::WithoutBraces) },
                { QStringLiteral("name"), profile->name },
                { QStringLiteral("production"), profile->production },
            });
        }
    }
    if (destinations == m_destinations)
        return;
    m_destinations = destinations;
    emit destinationsChanged();
}

void DataImportController::load(const QList<QUrl> &files)
{
    if (m_importing) {
        if (m_cancelling)
            m_waitingFiles = files;
        return;
    }
    setError({});
    m_tables.setEntries({});
    m_loadErrors.clear();
    emit loadErrorsChanged();
    const int generation = ++m_generation;
    if (!m_loading) {
        m_loading = true;
        emit loadingChanged();
    }
    m_pool.start([this, files, generation] {
        std::vector<DataImportTablesModel::Entry> entries;
        QVariantList errors;
        QStringList seen;
        for (const QUrl &url : files) {
            if (!url.isLocalFile()) {
                errors.append(loadError(url.toString(),
                                        tr("Only files on this computer can be "
                                           "opened.")));
                continue;
            }
            const QString path = url.toLocalFile();
            if (seen.contains(path))
                continue;
            seen.append(path);
            auto tables = inspectDataFile(path, 5);
            if (!tables) {
                errors.append(loadError(QFileInfo(path).fileName(), tables.error().message,
                                        tables.error().detail));
                continue;
            }
            for (DataFileTable &table : tables.value()) {
                const QString name = table.tableName;
                entries.push_back({ path, std::move(table), name, true });
            }
        }
        QMetaObject::invokeMethod(
            this,
            [this, generation, entries = std::move(entries), errors = std::move(errors)]() mutable {
                if (generation != m_generation)
                    return;
                m_tables.setEntries(std::move(entries));
                m_loadErrors = errors;
                emit loadErrorsChanged();
                m_loading = false;
                emit loadingChanged();
                emit loaded();
            },
            Qt::QueuedConnection);
    });
}

bool DataImportController::importToNewDatabase(const QString &path)
{
    if (m_importing || m_loading || m_connections == nullptr || !m_tables.ready())
        return false;
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty() || QDir::isRelativePath(trimmed)) {
        setError(tr("Choose where to save the new database."));
        return false;
    }
    m_targetId.clear();
    startImport({ QDir::toNativeSeparators(trimmed), true, m_tables.selection() });
    return true;
}

bool DataImportController::importToConnection(const QString &connectionId, const QString &typedName)
{
    if (m_importing || m_loading || m_connections == nullptr || !m_tables.ready())
        return false;
    const auto profile = m_connections->model()->profile(QUuid::fromString(connectionId));
    if (!profile || profile->providerId != QLatin1String("sqlite") || !profile->acceptsDataFiles) {
        setError(tr("That connection does not accept data files."));
        return false;
    }
    if (profile->production && typedName != profile->name) {
        emit productionConfirmationRequired(connectionId, profile->name);
        return false;
    }
    m_targetId = connectionId;
    startImport(
        { profile->values.value(QStringLiteral("file")).toString(), false, m_tables.selection() });
    return true;
}

void DataImportController::startImport(DataImportOptions options)
{
    setError({});
    m_databasePath = options.databasePath;
    m_rows = 0;
    emit progressChanged();
    m_importing = true;
    m_cancelling = false;
    emit importingChanged();

    m_importer = new DataFileImporter(this);
    connect(m_importer, &DataFileImporter::progress, this, [this](qint64 rows) {
        m_rows = rows;
        emit progressChanged();
    });
    connect(m_importer, &DataFileImporter::finished, this, &DataImportController::onImportFinished);
    connect(m_importer, &DataFileImporter::failed, this, [this](const Error &error) {
        const bool taken = m_targetId.isEmpty() && error.kind == ErrorKind::Constraint;
        setError(taken ? tr("That file already exists. Choose another name.") : error.message,
                 error.detail);
        finishImport();
        emit importFailed();
    });
    connect(m_importer, &DataFileImporter::cancelled, this, [this] {
        finishImport();
        emit importCancelled();
        if (!m_waitingFiles.isEmpty())
            load(std::exchange(m_waitingFiles, {}));
    });
    m_importer->start(std::move(options));
}

void DataImportController::onImportFinished(const DataImportResult &result)
{
    m_result.clear();
    for (const DataImportedTable &table : result.tables)
        m_result.append(QVariantMap { { QStringLiteral("name"), table.tableName },
                                      { QStringLiteral("rows"), table.rows } });
    m_waitingFiles.clear();

    if (!m_targetId.isEmpty()) {
        finishImport();
        m_connections->tree()->reconnect(m_targetId);
        emit imported(m_result, m_targetId, false);
        return;
    }

    // The new database becomes a connection; the import is over once the store has it.
    ConnectionStore *store = m_connections->model()->store(); // after the model's own connections
    connect(store, &ConnectionStore::saved, this, [this, store](const ConnectionProfile &profile) {
        if (profile.id != m_savingId)
            return;
        disconnect(store, nullptr, this, nullptr);
        m_savingId = QUuid();
        const QString id = profile.id.toString(QUuid::WithoutBraces);
        finishImport();
        m_connections->tree()->reconnect(id);
        emit imported(m_result, id, true);
    });
    connect(store, &ConnectionStore::failed, this, [this, store](const Error &error) {
        disconnect(store, nullptr, this, nullptr);
        m_savingId = QUuid();
        setError(tr("The tables were imported into %1, but the connection could not be saved.")
                     .arg(m_databasePath),
                 error.message + u'\n' + error.detail);
        finishImport();
        emit importFailed();
    });
    ConnectionProfile profile;
    profile.id = QUuid::createUuid();
    profile.name = QFileInfo(m_databasePath).completeBaseName();
    profile.providerId = QStringLiteral("sqlite");
    profile.values = { { QStringLiteral("file"), m_databasePath } };
    profile.acceptsDataFiles = true;
    m_savingId = profile.id;
    store->save(profile, {});
}

void DataImportController::finishImport()
{
    if (m_importer != nullptr) {
        m_importer->deleteLater();
        m_importer = nullptr;
    }
    m_importing = false;
    m_cancelling = false;
    emit importingChanged();
}

void DataImportController::cancel()
{
    m_waitingFiles.clear();
    if (m_importer == nullptr)
        return;
    m_cancelling = true;
    m_importer->cancel();
}

void DataImportController::setError(const QString &message, const QString &detail)
{
    if (message == m_errorMessage && detail == m_errorDetail)
        return;
    m_errorMessage = message;
    m_errorDetail = detail;
    emit errorChanged();
}

} // namespace quarry::ui
