quarry_add_test(tst_command_registry SOURCES tst_command_registry.cpp LIBS quarry_ui)
quarry_add_test(tst_connection_list_model SOURCES tst_connection_list_model.cpp LIBS quarry_ui)
quarry_add_test(tst_connection_controller SOURCES tst_connection_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_import_controller SOURCES tst_import_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_data_import_controller SOURCES tst_data_import_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_connection_form_model SOURCES tst_connection_form_model.cpp LIBS quarry_ui)
quarry_add_test(tst_connection_url SOURCES tst_connection_url.cpp LIBS quarry_ui)
quarry_add_test(tst_connection_preflight SOURCES tst_connection_preflight.cpp LIBS quarry_ui)
quarry_add_test(tst_editor_tabs_model SOURCES tst_editor_tabs_model.cpp LIBS quarry_ui)
quarry_add_test(tst_mod_controller SOURCES tst_mod_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_migration_name SOURCES tst_migration_name.cpp LIBS quarry_ui)
quarry_add_test(tst_value_viewer SOURCES tst_value_viewer.cpp LIBS quarry_ui)
quarry_add_test(tst_structure_controller SOURCES tst_structure_controller.cpp LIBS quarry_ui)
# It also runs the real TableEditorDialog.qml.
quarry_add_test(tst_table_editor_controller SOURCES tst_table_editor_controller.cpp
    LIBS quarry_ui quarry_uiplugin Qt6::Quick)
target_compile_definitions(tst_table_editor_controller PRIVATE
    QUARRY_APP_QML_DIR="${PROJECT_SOURCE_DIR}/src/app/qml")
quarry_add_test(tst_query_controller SOURCES tst_query_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_er_diagram SOURCES tst_er_diagram.cpp LIBS quarry_ui)
quarry_add_test(tst_er_diagram_controller SOURCES tst_er_diagram_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_properties_export SOURCES tst_properties_export.cpp LIBS quarry_ui)
quarry_add_test(tst_plan_model SOURCES tst_plan_model.cpp LIBS quarry_ui)
quarry_add_test(tst_migration_controller SOURCES tst_migration_controller.cpp
    LIBS quarry_ui Qt6::Test unofficial::sqlite3::sqlite3)
quarry_add_test(tst_explain_controller SOURCES tst_explain_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_sessions_controller SOURCES tst_sessions_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_export_controller SOURCES tst_export_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_dump_controller SOURCES tst_dump_controller.cpp
    LIBS quarry_ui unofficial::sqlite3::sqlite3)
quarry_add_test(tst_history_model SOURCES tst_history_model.cpp LIBS quarry_ui)
quarry_add_test(tst_saved_queries_model SOURCES tst_saved_queries_model.cpp LIBS quarry_ui)
quarry_add_test(tst_completion_controller SOURCES tst_completion_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_result_table_model SOURCES tst_result_table_model.cpp LIBS quarry_ui)
quarry_add_test(tst_table_edit_model SOURCES tst_table_edit_model.cpp LIBS quarry_ui)
quarry_add_test(tst_data_editing SOURCES tst_data_editing.cpp LIBS quarry_ui)
find_package(Qt6 REQUIRED COMPONENTS QuickPrivate) # the grid accessibility spike derives from QAccessibleQuickItem
quarry_add_test(tst_grid_accessible SOURCES tst_grid_accessible.cpp LIBS quarry_ui Qt6::Quick Qt6::QuickPrivate)
quarry_add_test(tst_sql_document SOURCES tst_sql_document.cpp LIBS quarry_ui)
quarry_add_test(tst_schema_tree_model SOURCES tst_schema_tree_model.cpp
    LIBS quarry_ui unofficial::sqlite3::sqlite3)
quarry_add_test(tst_ai_controller SOURCES tst_ai_controller.cpp LIBS quarry_ui)
quarry_add_test(tst_ai_schema_adapter SOURCES tst_ai_schema_adapter.cpp
    LIBS quarry_ui unofficial::sqlite3::sqlite3)
quarry_add_test(tst_ai_script_diff_model SOURCES tst_ai_script_diff_model.cpp LIBS quarry_ui)
quarry_add_test(tst_ai_chat_controller SOURCES tst_ai_chat_controller.cpp
    LIBS quarry_ui unofficial::sqlite3::sqlite3)
# The AI tests run the fake `claude` of tests/ai (never the real one) and the real SQLite plugin.
target_compile_definitions(tst_ai_controller PRIVATE QUARRY_FAKE_CLAUDE="$<TARGET_FILE:fake_claude>")
add_dependencies(tst_ai_controller fake_claude)
target_compile_definitions(tst_ai_chat_controller PRIVATE QUARRY_FAKE_CLAUDE="$<TARGET_FILE:fake_claude>")
add_dependencies(tst_ai_chat_controller fake_claude)
# Starts a few dozen fake processes and waits for some kills.
set_tests_properties(tst_ai_chat_controller PROPERTIES TIMEOUT 240)
target_compile_definitions(tst_ai_schema_adapter PRIVATE
    QUARRY_APP_UI_DIR="${PROJECT_SOURCE_DIR}/src/app/ui")
foreach(t tst_ai_controller tst_ai_chat_controller tst_ai_schema_adapter tst_connection_list_model tst_connection_controller tst_import_controller tst_data_import_controller tst_migration_controller tst_schema_tree_model tst_editor_tabs_model tst_query_controller tst_explain_controller tst_export_controller tst_structure_controller tst_table_editor_controller tst_er_diagram_controller tst_dump_controller tst_data_editing tst_completion_controller tst_history_model tst_saved_queries_model tst_mod_controller)
    # The real SQLite plugin, like tests/core/tst_connection_tester.cpp.
    target_compile_definitions(${t} PRIVATE QUARRY_PLUGIN_DIR="${QUARRY_PLUGIN_OUTPUT_DIR}")
    add_dependencies(${t} quarry_provider_sqlite)
endforeach()
# The migration runner tests run the fake `php` of tests/core (never a real PHP or a real migration).
target_compile_definitions(tst_migration_controller PRIVATE QUARRY_FAKE_PHP="$<TARGET_FILE:fake_php>")
add_dependencies(tst_migration_controller fake_php)
# The dump controller tests run the fake pg_dump/psql/pg_restore of tests/core (never a real one).
target_compile_definitions(tst_dump_controller PRIVATE QUARRY_FAKE_PG_TOOL="$<TARGET_FILE:fake_pg_tool>")
add_dependencies(tst_dump_controller fake_pg_tool)
# FakeDB (an engine that can analyze, with sessions) plus the real SQLite for the end-to-end case.
add_subdirectory(fake_explain)
foreach(t tst_explain_controller tst_sessions_controller)
    target_compile_definitions(${t} PRIVATE
        QUARRY_FAKE_PLUGIN_DIR="${QUARRY_FAKE_EXPLAIN_PLUGIN_OUTPUT_DIR}")
    add_dependencies(${t} quarry_provider_fake_explain)
endforeach()
# FakeTree: several databases, a schema, users and indexes, for the object tree v2 (H12 phase A).
add_subdirectory(fake_tree)
target_compile_definitions(tst_schema_tree_model PRIVATE
    QUARRY_FAKE_TREE_DIR="${QUARRY_FAKE_TREE_PLUGIN_OUTPUT_DIR}")
add_dependencies(tst_schema_tree_model quarry_provider_fake_tree)
target_compile_definitions(tst_query_controller PRIVATE
    QUARRY_FAKE_TREE_DIR="${QUARRY_FAKE_TREE_PLUGIN_OUTPUT_DIR}")
add_dependencies(tst_query_controller quarry_provider_fake_tree)
# It takes about a minute (10 000 tables, the search, the migrations folder): a loaded runner went over 60 s.
set_tests_properties(tst_schema_tree_model PROPERTIES TIMEOUT 180)
# About 10 s alone, but it went over the default 60 s when the whole suite runs in parallel.
set_tests_properties(tst_data_editing PROPERTIES TIMEOUT 180)
# tst_data_editing failed reproducibly (~85 s, never recovered by a longer wait) when it ran next to
# the heavy core tests (tst_cell_formatter, tst_schema_children, ~22 s each) and passes alone in ~10 s.
# The cause is unconfirmed (not reproduced on a 79-test parallel run), so it runs by itself instead
# of next to a hand-picked list of tests: other heavy tests could trigger it too. If it still fails
# alone, --output-on-failure (already in scripts/prepush.* and runner/dbm.ps1) shows the assertion.
# shortcut: serial run costs ~10 s of lost parallelism; drop it once the cause is found.
set_tests_properties(tst_data_editing PROPERTIES RUN_SERIAL TRUE)
# The PostgreSQL variants of tst_data_editing load the real plugin (they skip without the URL).
add_dependencies(tst_data_editing quarry_provider_postgres)
add_dependencies(tst_completion_controller quarry_provider_postgres)
quarry_add_test(tst_language_manager SOURCES tst_language_manager.cpp LIBS quarry_ui)
quarry_add_test(tst_single_instance SOURCES tst_single_instance.cpp LIBS quarry_ui)
quarry_add_test(tst_theme_contrast SOURCES tst_theme_contrast.cpp LIBS quarry_ui)
quarry_add_test(tst_theme_manager SOURCES tst_theme_manager.cpp LIBS quarry_ui)
quarry_add_test(tst_layout_config SOURCES tst_layout_config.cpp LIBS quarry_ui)
quarry_add_test(tst_example_assets SOURCES tst_example_assets.cpp LIBS quarry_ui)
target_compile_definitions(tst_example_assets PRIVATE QUARRY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
quarry_add_test(tst_qml_literals SOURCES tst_qml_literals.cpp LIBS Qt6::Core)
target_compile_definitions(tst_qml_literals PRIVATE QUARRY_QML_DIR="${PROJECT_SOURCE_DIR}/src/app/qml")
quarry_add_test(tst_shift_wheel_scroll SOURCES tst_shift_wheel_scroll.cpp
    LIBS quarry_ui quarry_uiplugin Qt6::Quick)
target_compile_definitions(tst_shift_wheel_scroll PRIVATE
    QUARRY_APP_QML_DIR="${PROJECT_SOURCE_DIR}/src/app/qml")
quarry_add_test(tst_about_info SOURCES tst_about_info.cpp LIBS quarry_ui)
quarry_add_test(tst_update_checker SOURCES tst_update_checker.cpp LIBS quarry_ui)
quarry_add_test(tst_menu_titles SOURCES tst_menu_titles.cpp LIBS Qt6::Core)
target_compile_definitions(tst_menu_titles PRIVATE
    QUARRY_APP_QML_DIR="${PROJECT_SOURCE_DIR}/src/app/qml")

# Qt Quick Test: loads tst_controls.qml (and src/app/qml/Main.qml) against the static modules.
# The result also goes to a file: on Windows CI this test has failed now and then without leaving any
# output in the log, and the CI uploads the file when the job fails.
quarry_add_test(tst_controls SOURCES tst_controls_main.cpp
    LIBS quarry_ui quarry_uiplugin Qt6::QuickTest unofficial::sqlite3::sqlite3
    ARGS -o "${CMAKE_BINARY_DIR}/tst_controls.log,txt" -o "-,txt")
target_compile_definitions(tst_controls PRIVATE
    QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    QUARRY_PLUGIN_DIR="${QUARRY_PLUGIN_OUTPUT_DIR}"
    QUARRY_FAKE_PHP="$<TARGET_FILE:fake_php>"
    QUARRY_FAKE_CLAUDE="$<TARGET_FILE:fake_claude>"
    QUARRY_FAKE_PG_TOOL="$<TARGET_FILE:fake_pg_tool>")
add_dependencies(tst_controls quarry_provider_sqlite fake_php fake_claude fake_pg_tool)
# Every tst_*.qml of this folder runs here; tst_connections saves and tests connections for real and
# tst_ai_chat (H13 phase C) runs the fake `claude` a few dozen times.
set_tests_properties(tst_controls PROPERTIES TIMEOUT 720)
if(WIN32)
    # Qt's offscreen platform finds no fonts on Windows, which collapses all text metrics to zero.
    set_property(TEST tst_controls tst_shift_wheel_scroll tst_table_editor_controller APPEND PROPERTY ENVIRONMENT_MODIFICATION "QT_QPA_FONTDIR=set:$ENV{WINDIR}/Fonts")
endif()
