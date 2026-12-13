# quarry_cli: the command line (`quarry --docs`, `quarry mod new|validate|test`). Links only the
# mod host (and through it Qt Core/Qml), never quarry_core: it runs without a database, a display or
# any provider, and is the same code in the GUI binary and in the Windows console twin.
qt_add_library(quarry_cli STATIC
    include/quarry/cli/cli.h
    src/cli.cpp
    src/mod_tools.h
    src/mod_scaffold.cpp
    src/mod_validator.cpp
    src/mod_tester.cpp
)
target_include_directories(quarry_cli
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${PROJECT_SOURCE_DIR}/src/common/include)
target_link_libraries(quarry_cli PUBLIC quarry_mods Qt6::Core Qt6::Qml)
quarry_set_warnings(quarry_cli)

# The guide is docs/AUTHORING.md, embedded so that `quarry --docs` works from an installed copy.
# An object library, like the licenses in src/app, so the resource is never dropped by the linker.
add_library(quarry_cli_guide OBJECT)
qt_add_resources(quarry_cli_guide cli_guide
    PREFIX /quarry/cli
    BASE "${PROJECT_SOURCE_DIR}/docs"
    FILES "${PROJECT_SOURCE_DIR}/docs/AUTHORING.md")
target_sources(quarry_cli PUBLIC $<TARGET_OBJECTS:quarry_cli_guide>)

if(WIN32)
    # quarry.exe is built with WIN32_EXECUTABLE (no console). This console program is installed
    # beside it as quarry.com so `quarry --docs` prints in the terminal.
    qt_add_executable(quarry_console src/console_main.cpp)
    target_link_libraries(quarry_console PRIVATE quarry_cli)
    set_target_properties(quarry_console PROPERTIES
        OUTPUT_NAME quarry
        SUFFIX .com
        PDB_NAME quarry_console)
    quarry_set_warnings(quarry_console)
endif()
