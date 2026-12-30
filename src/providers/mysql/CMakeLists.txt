# MariaDB Connector/C comes from vcpkg on every platform (docs/ARCHITECTURE.md section 8).
find_package(unofficial-libmariadb CONFIG REQUIRED)

# Windows: the loader does not look in the plugin's own folder for its dependencies, and
# ProviderRegistry::scan() would reject every native DLL it finds there as "not a plugin". So
# libmariadb (and zlib) go next to the executables (the build root, where quarry.exe and the
# tests are), not next to the plugin. vcpkg's applocal step would copy them into the plugin
# folder.
set(VCPKG_APPLOCAL_DEPS OFF)

quarry_add_provider(mysql
    SOURCES
        mysql.json
        mysql_plugin.cpp
        mysql_provider.h
        mysql_provider.cpp
        mysql_connection.h
        mysql_connection.cpp
        mysql_introspection.cpp
        mysql_stream.h
        mysql_stream.cpp
        mysql_dialect.h
        mysql_dialect.cpp
        mysql_explain.h
        mysql_explain.cpp
        mysql_explain_util.h
        mariadb_explain.cpp
        mysql_errors.h
        mysql_errors.cpp
        mysql_state.h
        mysql_state.cpp
        mysql_support.h
        mysql_support.cpp
        mysql_text.h
    LIBS unofficial::libmariadb)

# Connector/C authentication plugins (caching_sha2_password for MySQL 8.4, sha256_password,
# mysql_clear_password, client_ed25519, dialog) are shared libraries that libmariadb loads at run
# time from MYSQL_PLUGIN_DIR. The provider sets that option to <exe dir>/mariadb-plugins
# (mysql_support.cpp, pluginDirectory()), so they are copied there and never into plugins/quarry.
set(_maria_plugin_names caching_sha2_password sha256_password mysql_clear_password
    client_ed25519 dialog)

if(WIN32)
    # The presets are single-config (Ninja), so the config is known here.
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        get_target_property(_maria_lib unofficial::libmariadb IMPORTED_LOCATION_DEBUG)
    else()
        get_target_property(_maria_lib unofficial::libmariadb IMPORTED_LOCATION_RELEASE)
    endif()
    if(NOT _maria_lib)
        message(FATAL_ERROR "libmariadb runtime DLL not found for ${CMAKE_BUILD_TYPE}")
    endif()
    get_filename_component(_maria_bin_dir "${_maria_lib}" DIRECTORY)
    file(GLOB _maria_runtime_dlls
        "${_maria_bin_dir}/libmariadb*.dll"
        "${_maria_bin_dir}/z.dll"
        "${_maria_bin_dir}/zd.dll")
    set(_maria_plugins)
    foreach(_name IN LISTS _maria_plugin_names)
        set(_file "${_maria_bin_dir}/../plugins/libmariadb/${_name}.dll")
        if(NOT EXISTS "${_file}")
            message(FATAL_ERROR "MariaDB authentication plugin not found: ${_file}")
        endif()
        list(APPEND _maria_plugins "${_file}")
    endforeach()
    add_custom_command(TARGET quarry_provider_mysql POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_maria_runtime_dlls}
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}"
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mariadb-plugins"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_maria_plugins}
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mariadb-plugins"
        VERBATIM)
else()
    # libmariadb is a shared library (vcpkg-overlays/triplets). The build tree finds it through the
    # RPATH CMake writes for it; the installed layout carries its own copy in <prefix>/lib (Linux,
    # and from there the AppImage and the Flatpak). The macOS bundle gets it from macdeployqt
    # (packaging/macos/make_app.sh). The authentication plugins go to <exe dir>/mariadb-plugins.
    if(NOT APPLE)
        # <prefix>/bin/plugins/quarry -> <prefix>/lib
        set_target_properties(quarry_provider_mysql PROPERTIES INSTALL_RPATH "$ORIGIN/../../../lib")
        install(IMPORTED_RUNTIME_ARTIFACTS unofficial::libmariadb LIBRARY DESTINATION lib)
    endif()

    get_target_property(_maria_lib unofficial::libmariadb IMPORTED_LOCATION_RELEASE)
    if(NOT _maria_lib)
        get_target_property(_maria_lib unofficial::libmariadb IMPORTED_LOCATION_DEBUG)
    endif()
    if(NOT _maria_lib)
        message(FATAL_ERROR "libmariadb shared library not found")
    endif()
    get_filename_component(_maria_lib_dir "${_maria_lib}" DIRECTORY)
    set(_maria_plugins)
    foreach(_name IN LISTS _maria_plugin_names)
        # Connector/C names its plugins .so on macOS too.
        set(_file "${_maria_lib_dir}/../plugins/libmariadb/${_name}.so")
        if(NOT EXISTS "${_file}")
            message(FATAL_ERROR "MariaDB authentication plugin not found: ${_file}")
        endif()
        list(APPEND _maria_plugins "${_file}")
    endforeach()
    add_custom_command(TARGET quarry_provider_mysql POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mariadb-plugins"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_maria_plugins}
                "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/mariadb-plugins"
        VERBATIM)
endif()
