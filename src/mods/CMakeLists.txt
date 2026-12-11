# quarry_mods: the JavaScript mod host (H21). Isolated on purpose: it links only Qt6::Core and
# Qt6::Qml (QJSEngine) and never quarry_core or quarry_provider_api, so a mod cannot reach sessions,
# result types or query execution. Data reaches a mod only through the providers the app lends to
# ModHost, and only with a permission the user accepted (ARCHITECTURE §6.15).
qt_add_library(quarry_mods STATIC
    include/quarry/mods/mod_permission.h
    include/quarry/mods/mod_manifest.h
    include/quarry/mods/mod_host.h
    src/mod_permission.cpp
    src/mod_manifest.cpp
    src/mod_api.h
    src/mod_api.cpp
    src/watchdog.h
    src/mod_host.cpp
)
target_include_directories(quarry_mods PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(quarry_mods PUBLIC Qt6::Core Qt6::Qml)
quarry_set_warnings(quarry_mods)
quarry_assert_mods_isolated(quarry_mods)
