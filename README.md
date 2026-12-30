<div align="center">

<img src="src/app/assets/app/quarry.svg" alt="" width="96" height="96">

# Quarry

**A lightweight, keyboard-friendly desktop database manager.**

[![CI](https://github.com/Hewcan/quarry/actions/workflows/ci.yml/badge.svg)](https://github.com/Hewcan/quarry/actions/workflows/ci.yml)

**English** | [Español](README.es.md)

</div>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/query-dark.png">
  <img src="docs/images/query-light.png" alt="Quarry with a SQLite database: object tree, SQL editor and result grid">
</picture>

Quarry is a native desktop client for SQL databases, written in C++20 with Qt Quick. It works with SQLite, PostgreSQL, MySQL/MariaDB, SQL Server and other databases through ODBC. Each engine is a plugin that is loaded only when you use it.

> The interface is in English and Spanish. The detailed guides are in Spanish. Quarry is at an early stage.

## Features

- **Connections.** Passwords go to the system keychain. SSH tunnels, a production flag with stronger confirmations, and import from DBeaver.
- **SQL editor.** Autocomplete, find and replace, formatting, script variables, cancellable queries, manual transactions, history and saved queries.
- **Data.** Edit rows, preview the SQL before saving, filter and sort, record view and foreign key navigation.
- **Schema.** Object tree with search, structure and DDL, table editor (SQLite and PostgreSQL), and an ER diagram with the list of its tables and relations, exportable to SVG or PNG.
- **Query plans.** Visual EXPLAIN for SQLite, PostgreSQL and MySQL/MariaDB.
- **Files.** Export to CSV, TSV, JSON, JSON Lines, SQL INSERT, Markdown, XML, HTML or XLSX. Open CSV, TSV and XLSX files as SQLite tables.
- **Administration.** Server sessions (PostgreSQL, MySQL, MariaDB, SQL Server), dump and restore (SQLite, PostgreSQL) and Laravel migrations.
- **Optional AI assistant.** Uses your own Claude Code installation and is enabled per connection.
- **Yours to adapt.** Command palette, split panes, light, dark and high contrast themes, layout files and JavaScript mods with permissions.

## Screenshots

### Table data

![Data grid with the record view of the selected row](docs/images/data.png)

### Structure and query plan

| Structure | Query plan |
| --- | --- |
| ![Columns, indexes, foreign keys and DDL of a table](docs/images/structure.png) | ![Plan of a query with warnings](docs/images/plan.png) |

### ER diagram

![ER diagram of a schema next to the list of its tables and relations](docs/images/er-diagram.png)

### Command palette

![Command palette in the dark theme](docs/images/palette.png)

## Download

Packages are on the [releases page](https://github.com/Hewcan/quarry/releases). Each release includes `SHA256SUMS.txt`.

| System | Package | Minimum |
| --- | --- | --- |
| Windows x64 | Installer `.exe` | Windows 10 1809 |
| Linux x64 | AppImage | glibc 2.39 (Ubuntu 24.04) |

The packages are not signed, so Windows SmartScreen will warn you. macOS builds are paused.

See the [code signing policy](#code-signing-policy) and the [privacy policy](PRIVACY.md).

## Code signing policy

> Application pending: current releases are **not signed yet**.

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).

- **Authors, reviewers and approvers:** [@Kilamper](https://github.com/Kilamper)
- **Privacy policy:** [PRIVACY.md](PRIVACY.md)

## Development

Requirements: a C++20 compiler (MSVC 2022, or GCC 11+ / Clang 14+), CMake 3.24+, Ninja, Python 3, Git, vcpkg and the Qt version in `.qt-version`. `scripts/setup.sh` (Linux) or `scripts/setup.ps1` (Windows) installs what is missing; set `VCPKG_ROOT` afterwards.

```bash
git clone https://github.com/Hewcan/quarry.git && cd quarry
scripts/setup.sh
export VCPKG_ROOT=~/vcpkg
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
LD_LIBRARY_PATH=~/Qt/$(cat .qt-version)/gcc_64/lib ./build/linux-debug/quarry
```

On Windows use the `windows-debug` preset from a Developer PowerShell for VS 2022. See [Development environment](docs/SETUP.md) for details, test servers and CI.

### Structure

| Path | Contents |
| --- | --- |
| `src/core` | Sessions, storage, export, import and SSH; no UI code |
| `src/providers` | One plugin per database engine |
| `src/app` | The application: QML interface and view models |
| `src/ai` | Claude Code integration |
| `src/mods`, `src/cli` | JavaScript mod host and command line tools |
| `tests` | Qt Test and Qt Quick Test suites |
| `examples` | Example mods and layout |
| `packaging` | Installers and packages |

## Documentation

In Spanish:

- [Architecture](docs/ARCHITECTURE.md)
- [Development environment](docs/SETUP.md)
- [UX and accessibility](docs/UX.md)
- [Performance budgets](docs/PERFORMANCE.md)
- [Writing mods](docs/AUTHORING.md) · [Mod API](docs/MODS.md)
- [Layout files](docs/LAYOUTS.md)
- [Roadmap](docs/ROADMAP.md)

## License

[Apache License 2.0](LICENSE). Qt is used under the LGPLv3, dynamically linked.
