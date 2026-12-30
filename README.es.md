<div align="center">

<img src="src/app/assets/app/quarry.svg" alt="" width="96" height="96">

# Quarry

**Un gestor de bases de datos de escritorio ligero y pensado para el teclado.**

[![CI](https://github.com/Hewcan/quarry/actions/workflows/ci.yml/badge.svg)](https://github.com/Hewcan/quarry/actions/workflows/ci.yml)

[English](README.md) | **Español**

</div>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/query-dark.png">
  <img src="docs/images/query-light.png" alt="Quarry con una base de datos SQLite: árbol de objetos, editor SQL y rejilla de resultados">
</picture>

Quarry es un cliente de escritorio nativo para bases de datos SQL, escrito en C++20 con Qt Quick. Funciona con SQLite, PostgreSQL, MySQL/MariaDB, SQL Server y otras bases de datos mediante ODBC. Cada motor es un plugin que solo se carga cuando lo usas.

> La interfaz está en inglés y español. Quarry está en una fase temprana.

## Funciones

- **Conexiones.** Las contraseñas se guardan en el llavero del sistema. Túneles SSH, marca de producción con confirmaciones reforzadas e importación desde DBeaver.
- **Editor SQL.** Autocompletado, buscar y reemplazar, formateo, variables en scripts, consultas cancelables, transacciones manuales, historial y consultas guardadas.
- **Datos.** Edita filas, revisa el SQL antes de guardar, filtra y ordena, vista de registro y navegación por claves foráneas.
- **Esquema.** Árbol de objetos con buscador, estructura y DDL, editor de tablas (SQLite y PostgreSQL) y diagrama ER con la lista de sus tablas y relaciones, exportable a SVG o PNG.
- **Planes de consulta.** EXPLAIN visual en SQLite, PostgreSQL y MySQL/MariaDB.
- **Archivos.** Exporta a CSV, TSV, JSON, JSON Lines, SQL INSERT, Markdown, XML, HTML o XLSX. Abre archivos CSV, TSV y XLSX como tablas SQLite.
- **Administración.** Sesiones del servidor (PostgreSQL, MySQL, MariaDB, SQL Server), volcado y restauración (SQLite, PostgreSQL) y migraciones de Laravel.
- **Asistente de IA opcional.** Usa tu propia instalación de Claude Code y se activa por conexión.
- **Adaptable.** Paleta de comandos, paneles divididos, temas claro, oscuro y de alto contraste, disposición en archivos y mods en JavaScript con permisos.

## Capturas

### Datos de una tabla

![Rejilla de datos con la vista de registro de la fila seleccionada](docs/images/data.png)

### Estructura y plan de consulta

| Estructura | Plan de consulta |
| --- | --- |
| ![Columnas, índices, claves foráneas y DDL de una tabla](docs/images/structure.png) | ![Plan de una consulta con avisos](docs/images/plan.png) |

### Diagrama ER

![Diagrama ER de un esquema junto a la lista de sus tablas y relaciones](docs/images/er-diagram.png)

### Paleta de comandos

![Paleta de comandos en el tema oscuro](docs/images/palette.png)

## Descarga

Los paquetes están en la [página de releases](https://github.com/Hewcan/quarry/releases). Cada release incluye `SHA256SUMS.txt`.

| Sistema | Paquete | Mínimo |
| --- | --- | --- |
| Windows x64 | Instalador `.exe` | Windows 10 1809 |
| Linux x64 | AppImage | glibc 2.39 (Ubuntu 24.04) |

Los paquetes no van firmados, así que SmartScreen de Windows mostrará un aviso. Las compilaciones para macOS están en pausa.

Consulta la [política de firma de código](#code-signing-policy) y la [de privacidad](PRIVACY.md).

## Code signing policy

> Solicitud pendiente: las versiones actuales **todavía no van firmadas**.

Free code signing provided by [SignPath.io](https://about.signpath.io), certificate by [SignPath Foundation](https://signpath.org).

- **Autores, revisores y aprobadores:** [@Kilamper](https://github.com/Kilamper)
- **Política de privacidad (en inglés):** [PRIVACY.md](PRIVACY.md)

## Desarrollo

Requisitos: un compilador C++20 (MSVC 2022, o GCC 11+ / Clang 14+), CMake 3.24+, Ninja, Python 3, Git, vcpkg y la versión de Qt de `.qt-version`. `scripts/setup.sh` (Linux) o `scripts/setup.ps1` (Windows) instala lo que falte; define después `VCPKG_ROOT`.

```bash
git clone https://github.com/Hewcan/quarry.git && cd quarry
scripts/setup.sh
export VCPKG_ROOT=~/vcpkg
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
LD_LIBRARY_PATH=~/Qt/$(cat .qt-version)/gcc_64/lib ./build/linux-debug/quarry
```

En Windows usa el preset `windows-debug` desde Developer PowerShell for VS 2022. Detalles, servidores de pruebas y CI en [Entorno de desarrollo](docs/SETUP.md).

### Estructura

| Ruta | Contenido |
| --- | --- |
| `src/core` | Sesiones, almacenamiento, exportación, importación y SSH; sin código de interfaz |
| `src/providers` | Un plugin por motor de base de datos |
| `src/app` | La aplicación: interfaz QML y view models |
| `src/ai` | Integración con Claude Code |
| `src/mods`, `src/cli` | Host de mods en JavaScript y herramientas de línea de comandos |
| `tests` | Tests con Qt Test y Qt Quick Test |
| `examples` | Mods y disposición de ejemplo |
| `packaging` | Instaladores y paquetes |

## Documentación

- [Arquitectura](docs/ARCHITECTURE.md)
- [Entorno de desarrollo](docs/SETUP.md)
- [UX y accesibilidad](docs/UX.md)
- [Presupuestos de rendimiento](docs/PERFORMANCE.md)
- [Crear mods](docs/AUTHORING.md) · [API de mods](docs/MODS.md)
- [Disposición en archivos](docs/LAYOUTS.md)
- [Roadmap](docs/ROADMAP.md)

## Licencia

[Apache License 2.0](LICENSE). Qt se usa bajo la LGPLv3, enlazado dinámicamente.
