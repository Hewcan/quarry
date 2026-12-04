# quarry_ai: the Claude Code integration (H13). Isolated on purpose: it links only Qt6::Core and
# never quarry_core or quarry_provider_api, so it cannot reach result types, sessions or query
# execution. It only sees the metadata-only SchemaContext (ARCHITECTURE §6.13).
qt_add_library(quarry_ai STATIC
    include/quarry/ai/schema_context.h
    include/quarry/ai/context_builder.h
    include/quarry/ai/ai_sanitizer.h
    include/quarry/ai/claude_cli.h
    include/quarry/ai/claude_runner.h
    include/quarry/ai/ai_prompt.h
    include/quarry/ai/script_diff.h
    include/quarry/ai/project_context.h
    src/context_builder.cpp
    src/ai_sanitizer.cpp
    src/claude_cli.cpp
    src/claude_runner.cpp
    src/ai_prompt.cpp
    src/script_diff.cpp
    src/project_context.cpp
)
target_include_directories(quarry_ai PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# Internal header-only helper shared with quarry_core (process_tree.h): Qt6::Core and system
# headers only, so the isolation of this module is intact.
target_include_directories(quarry_ai PRIVATE ${PROJECT_SOURCE_DIR}/src/common/include)
target_link_libraries(quarry_ai PUBLIC Qt6::Core)
quarry_set_warnings(quarry_ai)
quarry_assert_ai_isolated(quarry_ai)
