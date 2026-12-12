quarry_add_test(tst_cli SOURCES tst_cli.cpp LIBS quarry_cli)
target_include_directories(tst_cli PRIVATE ${PROJECT_SOURCE_DIR}/src/cli/src)
target_compile_definitions(tst_cli PRIVATE QUARRY_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
