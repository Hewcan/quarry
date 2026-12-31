# Provider plugin API: contract between core and providers/* (ARCHITECTURE.md section 4).
# STATIC because providers need ColumnBuffer's implementation; PIC because it is linked into
# MODULE plugins on Linux.
add_library(quarry_provider_api STATIC
    api/include/quarry/cancellation.h
    api/include/quarry/core_api.h
    api/include/quarry/column_buffer.h
    api/include/quarry/explain_plan.h
    api/include/quarry/object_path.h
    api/include/quarry/provider_api.h
    api/include/quarry/result.h
    api/include/quarry/result_batch.h
    api/include/quarry/value_type.h
    api/src/column_buffer.cpp
    api/src/core_api.cpp
)
target_include_directories(quarry_provider_api PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/api/include)
target_link_libraries(quarry_provider_api PUBLIC Qt6::Core)
set_target_properties(quarry_provider_api PROPERTIES POSITION_INDEPENDENT_CODE ON)
quarry_set_warnings(quarry_provider_api)
quarry_assert_no_ui_deps(quarry_provider_api)

# GLOBAL: consumers of the static quarry_core need these targets resolvable in their own scope.
find_package(Qt6Keychain CONFIG REQUIRED GLOBAL)
find_package(unofficial-sqlite3 CONFIG REQUIRED GLOBAL)
find_package(libssh2 CONFIG REQUIRED GLOBAL)
# libcrypto only (the same one libpq ships with): decrypts DBeaver's credentials file on import.
find_package(OpenSSL REQUIRED GLOBAL)
# Deflated entries of XLSX workbooks.
find_package(ZLIB REQUIRED GLOBAL)

# Core: no UI dependencies, enforced below.
qt_add_library(quarry_core STATIC
    include/quarry/cell_formatter.h
    include/quarry/change_set.h
    include/quarry/ai_settings.h
    include/quarry/connection_folder.h
    include/quarry/connection_profile.h
    include/quarry/connection_store.h
    include/quarry/connection_tester.h
    include/quarry/core_service.h
    include/quarry/completion.h
    include/quarry/credential_store.h
    include/quarry/csv_importer.h
    include/quarry/csv_reader.h
    include/quarry/data_file_import.h
    include/quarry/dbeaver_import.h
    include/quarry/ddl_builder.h
    include/quarry/dump.h
    include/quarry/dump_runner.h
    include/quarry/editor_tab.h
    include/quarry/editor_tab_store.h
    include/quarry/export_format.h
    include/quarry/export_options.h
    include/quarry/exporter.h
    include/quarry/history_entry.h
    include/quarry/history_query.h
    include/quarry/metadata_cache.h
    include/quarry/migration_runner.h
    include/quarry/migration_service.h
    include/quarry/migration_source.h
    include/quarry/own_sessions.h
    include/quarry/provider_registry.h
    include/quarry/query_history_store.h
    include/quarry/saved_folder.h
    include/quarry/saved_query.h
    include/quarry/saved_query_store.h
    include/quarry/session.h
    include/quarry/sql_context.h
    include/quarry/sql_formatter.h
    include/quarry/sql_safety.h
    include/quarry/sql_variables.h
    include/quarry/table_query.h
    include/quarry/text_format.h
    include/quarry/text_search.h
    include/quarry/ssh_host_key.h
    include/quarry/ssh_tunnel_config.h
    src/ai_settings.cpp
    src/ai_settings_worker.h
    src/ai_settings_worker.cpp
    src/app_database.h
    src/app_database.cpp
    src/cell_formatter.cpp
    src/change_set.cpp
    src/connection_store.cpp
    src/connection_store_worker.h
    src/connection_store_worker.cpp
    src/connection_tester.cpp
    src/core_service.cpp
    src/completion.cpp
    src/credential_store.cpp
    src/csv_import_worker.h
    src/csv_import_worker.cpp
    src/csv_importer.cpp
    src/csv_reader.cpp
    src/data_file_import.cpp
    src/data_file_source.h
    src/data_file_source.cpp
    src/data_file_text.h
    src/data_import_worker.h
    src/data_import_worker.cpp
    src/xlsx_reader.h
    src/xlsx_reader.cpp
    src/dbeaver_import.cpp
    src/ddl_builder.cpp
    src/dump.cpp
    src/dump_runner.cpp
    src/sqlite_dump.h
    src/sqlite_dump.cpp
    src/editor_tab_store.cpp
    src/editor_tab_store_worker.h
    src/editor_tab_store_worker.cpp
    src/export_sink.h
    src/export_sink.cpp
    src/export_text.h
    src/export_text.cpp
    src/export_writer.h
    src/export_markup_writers.cpp
    src/export_writers.cpp
    src/exporter.cpp
    src/exporter_worker.h
    src/exporter_worker.cpp
    src/laravel_migration_source.h
    src/laravel_migration_source.cpp
    src/metadata_cache.cpp
    src/migration_runner.cpp
    src/migration_service.cpp
    src/migration_service_worker.h
    src/migration_service_worker.cpp
    src/own_sessions.cpp
    src/provider_registry.cpp
    src/query_history_store.cpp
    src/query_history_store_worker.h
    src/query_history_store_worker.cpp
    src/saved_query_store.cpp
    src/saved_query_store_worker.h
    src/saved_query_store_worker.cpp
    src/session.cpp
    src/session_worker.h
    src/session_worker.cpp
    src/sql_lexer.h
    src/sql_lexer.cpp
    src/sql_formatter.cpp
    src/text_format.cpp
    src/text_search.cpp
    src/sql_context.cpp
    src/sql_safety.cpp
    src/sql_variables.cpp
    src/table_query.cpp
    src/known_hosts_store.cpp
    src/ssh_host_key_checker.cpp
    src/ssh_tunnel_config.cpp
    src/ssh_tunnelled_connection.h
    src/ssh_tunnelled_connection.cpp
    src/ssh/ssh_client.h
    src/ssh/ssh_client.cpp
    src/ssh/ssh_net.h
    src/ssh/ssh_net.cpp
    src/ssh/ssh_sftp.h
    src/ssh/ssh_sftp.cpp
    src/ssh/ssh_tunnel.h
    src/ssh/ssh_tunnel.cpp
)
target_include_directories(quarry_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# Internal header-only helpers shared with quarry_ai (process_tree.h): not part of the public API.
target_include_directories(quarry_core PRIVATE ${PROJECT_SOURCE_DIR}/src/common/include)
target_link_libraries(quarry_core PUBLIC quarry_provider_api Qt6::Core
    PRIVATE Qt6Keychain::Qt6Keychain unofficial::sqlite3::sqlite3 libssh2::libssh2
        OpenSSL::Crypto ZLIB::ZLIB)
if(WIN32)
    # Raw sockets for the SSH tunnel (connect, accept, WSAPoll).
    target_link_libraries(quarry_core PRIVATE ws2_32)
    target_compile_definitions(quarry_core PRIVATE NOMINMAX)
endif()
quarry_set_warnings(quarry_core)
quarry_assert_no_ui_deps(quarry_core)

# Milestone 1 dependency: resolved now so the vcpkg wiring is proven from H0 on.
find_package(PostgreSQL REQUIRED)
