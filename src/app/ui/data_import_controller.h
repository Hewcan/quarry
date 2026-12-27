#pragma once

#include "connection_controller.h"
#include "data_import_tables_model.h"

#include <quarry/data_file_import.h>

#include <QList>
#include <QObject>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <QUuid>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace quarry::ui {

// "Open data file…": reads CSV, TSV and XLSX files off the UI thread and imports the chosen tables
// into a new SQLite database (which becomes a saved connection) or into a saved SQLite connection
// that accepts data files. A production connection needs its name typed.
class DataImportController : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(quarry::ui::ConnectionController *connections READ connections WRITE setConnections
                   NOTIFY connectionsChanged FINAL)
    Q_PROPERTY(quarry::ui::DataImportTablesModel *tables READ tables CONSTANT FINAL)
    // [{id, name, production}]: the saved connections data files can be imported into.
    Q_PROPERTY(QVariantList destinations READ destinations NOTIFY destinationsChanged FINAL)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)
    Q_PROPERTY(bool importing READ importing NOTIFY importingChanged FINAL)
    Q_PROPERTY(qint64 rowsImported READ rowsImported NOTIFY progressChanged FINAL)
    // [{file, message, detail}]: the files that could not be read.
    Q_PROPERTY(QVariantList loadErrors READ loadErrors NOTIFY loadErrorsChanged FINAL)
    // Why the last import did not happen ("" = no problem).
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorChanged FINAL)
    Q_PROPERTY(QString errorDetail READ errorDetail NOTIFY errorChanged FINAL)

public:
    explicit DataImportController(QObject *parent = nullptr);
    // No destructor: m_pool joins the reader, and the importer (a child) its thread.

    ConnectionController *connections() const { return m_connections; }
    void setConnections(ConnectionController *connections);
    DataImportTablesModel *tables() { return &m_tables; }
    QVariantList destinations() const { return m_destinations; }
    bool loading() const { return m_loading; }
    bool importing() const { return m_importing; }
    qint64 rowsImported() const { return m_rows; }
    QVariantList loadErrors() const { return m_loadErrors; }
    QString errorMessage() const { return m_errorMessage; }
    QString errorDetail() const { return m_errorDetail; }

    // Reads the files; loaded() follows. While a cancelled import winds down, the files wait.
    Q_INVOKABLE void load(const QList<QUrl> &files);
    // False if nothing started (the reason is in errorMessage when there is one to give).
    Q_INVOKABLE bool importToNewDatabase(const QString &path);
    // `typedName` is what the user typed to confirm a production connection.
    Q_INVOKABLE bool importToConnection(const QString &connectionId, const QString &typedName = {});
    Q_INVOKABLE void cancel();

signals:
    void connectionsChanged();
    void destinationsChanged();
    void loadingChanged();
    void importingChanged();
    void progressChanged();
    void loadErrorsChanged();
    void errorChanged();
    void loaded();
    void productionConfirmationRequired(const QString &connectionId, const QString &name);
    // `tables`: [{name, rows}] with the names really used. `created`: the connection is new.
    void imported(const QVariantList &tables, const QString &connectionId, bool created);
    void importFailed();
    void importCancelled();

private:
    void refreshDestinations();
    void startImport(DataImportOptions options);
    void onImportFinished(const DataImportResult &result);
    void finishImport();
    void setError(const QString &message, const QString &detail = {});

    ConnectionController *m_connections = nullptr;
    DataImportTablesModel m_tables;
    DataFileImporter *m_importer = nullptr; // one per import
    QVariantList m_destinations;
    QVariantList m_loadErrors;
    QString m_errorMessage;
    QString m_errorDetail;
    QList<QUrl> m_waitingFiles;
    qint64 m_rows = 0;
    int m_generation = 0; // load requests; a late answer of an older one is dropped
    bool m_loading = false;
    bool m_importing = false;
    bool m_cancelling = false;
    // The import in flight.
    QString m_databasePath;
    QString m_targetId; // "" = a new database
    // Waiting for the store to save the new database's connection.
    QUuid m_savingId;
    QVariantList m_result;
    QThreadPool m_pool; // last member: it joins before the rest goes
};

} // namespace quarry::ui
