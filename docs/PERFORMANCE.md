# Rendimiento de Quarry

La ligereza es la primera prioridad. Los presupuestos se miden con los benchmarks de `tools/bench` (a mano, §3), salvo el tamaño del paquete, que comprueba la CI; algunos presupuestos (RAM en reposo, árbol con 10 000 hijos) aún no tienen medida automatizada. Una regresión que se salga del presupuesto bloquea el hito.

## 1. Máquinas de referencia

Los runners compartidos de GitHub tienen mucho ruido (en local, el mismo binario ha medido entre ~208 y ~450 ms según la carga de la máquina), así que **la CI no mide el rendimiento**: no hay job `perf`, ni línea base, ni comparación automática. Todo se mide a mano:
- **Absoluto**: en la máquina de referencia de desarrollo (Windows 11 x64, 16 GB de RAM, SSD; la máquina actual) al cerrar cada hito, y en un Mac con Apple Silicon y una VM con Ubuntu 24.04 cuando estén disponibles. Los valores se anotan en ROADMAP.md.
- **Regresión**: quien toque el arranque, el grid, el editor o el núcleo compara a mano un build Release antes y después (§3), con la máquina tranquila y varias pasadas.
- **Automático en la CI**: solo el tamaño del paquete (pasos de empaquetado de `ci.yml`) y los presupuestos de tiempo de los tests (`tst_controls`, con +25 % de margen; ver SETUP.md).

## 2. Presupuestos

| Indicador | Presupuesto | Condiciones |
|---|---|---|
| Arranque en caliente → primer frame interactivo | **≤ 400 ms** | Sin conexiones abiertas, caché de disco caliente. Medido en H1.2: 366 ms (mediana), con un suelo de ~320–335 ms para una ventana vacía de Qt Quick en la máquina de referencia. En Linux (VM, Xvfb, QUA-35): 215 ms |
| Arranque en frío | **≤ 1 s** | Primer arranque tras reiniciar |
| RAM en reposo (ventana principal, sin conexiones) | **≤ 80 MB** | *Private working set* (Windows) / RSS (macOS, Linux) |
| RAM con 1 conexión, árbol desplegado y 1 pestaña con 500 filas | **≤ 120 MB** | |
| Primer batch visible (500 filas) | **≤ 150 ms** | Desde que la consulta empieza a devolver filas, SQLite local |
| "Fetch all" de 1 M filas × 10 columnas (mixtas: int, double, text 20–50 B, timestamp, NULLs) | **≤ 3 s** | SQLite local; PostgreSQL en localhost ≤ 5 s |
| RAM con 1 M × 10 cargadas | **≤ 250 MB** sobre el reposo | Almacenamiento columnar |
| Tiempo de frame durante el streaming y el scroll | p95 **≤ 16 ms**, máximo **≤ 50 ms** | Ningún bloqueo de la UI perceptible |
| Cancelación | **≤ 200 ms** (SQLite), **≤ 500 ms** (PostgreSQL) | Desde que se pulsa hasta el estado "cancelled" |
| Expandir un nodo del árbol con 10 000 hijos | ≤ 300 ms hasta verlos, sin frames > 50 ms | |
| Teclear en el editor (10 000 líneas) | p95 ≤ 16 ms por tecla | Con resaltado |
| Carga de un plugin de provider | ≤ 50 ms | `QPluginLoader::load()` + `createProvider()` |
| Tamaño del paquete | Windows ≤ **45 MB** (instalador), macOS ≤ **60 MB** (dmg universal; **sin comprobar en la CI mientras macOS esté en pausa**, y con QUA-23 ya lo superaba), Linux ≤ **70 MB** (AppImage) | Qt mínima (§4) |

## 3. Cómo se mide

**`tools/bench/`** contiene ejecutables que escriben JSON (`{"metric": "...", "value": ..., "unit": "ms"}`). Se compilan con el preset de Release (p. ej. `build/windows-release/bench_core.exe`):

| Bench | Qué hace |
|---|---|
| `quarry --bench-startup` | Mide desde el inicio del proceso (marca del sistema) hasta el primer `QQuickWindow::frameSwapped` con la ventana interactiva, imprime el valor y sale. No hay script: se lanza a mano 10 o más veces y se toma la mediana (con la máquina cargada el valor se duplica, así que hay que comparar los dos builds en las mismas condiciones). El arranque en frío se mide una vez tras reiniciar. |
| `bench_core` | Streaming de 1 M filas desde una fixture SQLite generada por el propio bench. Mide el tiempo y el pico de RSS del núcleo, sin UI. |
| `bench_grid` | Carga 1 M filas en `ResultTableModel`, hace scroll programático por todo el rango y registra los tiempos de frame. Devuelve el p95 y el máximo, y también el primer batch, "Fetch all" y la RAM. |
| `bench_completion` / `bench_export` | `complete()` con 10 000 tablas × 20 columnas; exportación de 10 M de filas a CSV (tiempo y RAM). |
| `bench_editor` | Editor con 10 000 líneas y escritura simulada. Teclea 300 caracteres al principio, en medio y al final de 10 010 líneas con resaltado, y da p50, p95 y máximo por tecla. Debe ejecutarse en la plataforma nativa, no en `offscreen` (el renderizado por software multiplica por ~3 las cifras). `BENCH_VERBOSE=1` muestra el coste por posición y por tecla. |

No existen todavía: una medida de RAM en reposo (`bench_memory` / `--bench-idle`; hoy se lee a mano el *private working set* con el Administrador de tareas o `Get-Process`), `bench_tree`, `bench_package` y `scripts/perf_compare.py` con líneas base en `perf/`.

**CI:**
- No hay job `perf`. Uno que detectase regresiones de arranque tendría que medir la rama base y el PR en el mismo runner, con muchas pasadas (mediana) y un margen amplio por el ruido; no se ha implementado.
- El tamaño del paquete se comprueba en la CI y falla si supera el tope de §2: Windows (`packaging/windows/build_installers.ps1`, 45 MB) y Linux (paso del AppImage en `ci.yml`, 70 MB) en el nivel completo; macOS (60 MB) solo cuando se activa con `[macos-ci]` o la entrada `macos`, hoy en pausa.
- Los presupuestos absolutos (§2) se comprueban en la máquina de referencia al cerrar cada hito, y se anotan en ROADMAP.md.

## 4. Reglas que mantienen los presupuestos

- **Módulos de Qt al mínimo**: Core, Gui, Qml, Quick, QuickControls2 (estilo Basic), ShaderTools, y DBus en Linux. Nada de WebEngine, Multimedia, 3D, Widgets (salvo que lo exija un diálogo nativo concreto, y entonces habría que justificarlo) ni Network en `app`.
- El despliegue (`windeployqt` …) se hace con `--no-translations` de los módulos que no se usan, sin el plugin de `qtvirtualkeyboard` y sin plugins de imagen que no se usen.
- Nada se carga en el arranque que no sea necesario para el primer frame: ni providers, ni KSyntaxHighlighting, ni la base de datos de la app de forma síncrona.
- La vista de datos de H11 (fases 2 a 4) no añade nada al arranque: `StructureController` y `ValueViewer` no hacen nada al crearse; `Session::describe` solo se pide cuando se abre una pestaña de datos (una vez por pestaña, en el hilo de la sesión) o de estructura; el panel de registro no existe hasta que se abre por primera vez y formatea (JSON, XML, hex) solo al abrir un visor, en C++ y con topes (200 000 caracteres, 64 KiB de BLOB); la lista del panel lee como mucho 64 K caracteres por campo de la fila actual.
- La IA (H13) no añade nada al arranque: `AiController` no hace nada al crearse; el `ClaudeRunner`, la lectura de `ai_settings` y cualquier proceso nacen solo al usar Ajustes o el diálogo de conexión (los ajustes de IA no se leen para conexiones nuevas) y, con la IA desactivada, nunca. Medido en la fase B (debug, Windows, 5 arranques cada vez con `--bench-startup` y APPDATA aislado): 1,40 s con y sin ella. **Fase C:** el panel del chat, su `Loader` (inactivo), el `AiChatController` de cada pestaña, la revisión del diff, el adaptador y el ejecutor tampoco existen al arrancar: nacen la primera vez que se abre el panel de una pestaña de consulta (y el proceso de Claude con la primera petición); el panel empieza cerrado y `AiController` solo guarda punteros a los modelos que ya existen. El registro local de peticiones está desactivado por defecto y, activado, escribe en un hilo del pool.
- Las celdas de relleno del grid (filas y columna vacías que completan el hueco) son una capa de fondo acotada al viewport: coste constante por viewport (unas decenas de rectángulos como mucho, recalculados al cambiar tamaño, scroll, zoom, anchos o número de filas/columnas), nada proporcional al número de filas del modelo; con una pantalla llena de filas no existe ninguna. Recargar una tabla conserva las filas viejas y las cambia por las nuevas con un solo reset del modelo (sin pasar por el vacío), así que no añade trabajo al hilo de UI.
- QML compilado de antemano (qmlcachegen); sin `Loader` dentro de los delegates del grid; delegates reutilizados (`reuseItems`).
- Resultados en columnas; `QString` solo para las celdas visibles; sin `QVariant` por celda en almacenamiento.
- Ninguna operación en el hilo de UI tarda más de 8 ms. Si algo puede tardar más, va a un hilo de trabajo.
