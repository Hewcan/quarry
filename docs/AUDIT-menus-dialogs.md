# Auditoría de menús desplegables y diálogos (tarjeta QUA-32, 2026-11-28)

Auditoría **documental**: se ha leído el código QML y C++ citado; **no se ha ejecutado la app ni se ha probado con lectores de pantalla** (el entorno del agente no lo permite). Lo que solo se puede confirmar en ejecución va marcado como *por verificar*. No se ha tocado código: cada hallazgo es una propuesta para una tarjeta aparte (con Bash y tests).

Relacionadas: QUA-31, QUA-34, QUA-36, QUA-37, QUA-38. Referencias: UX.md §2 (teclado y foco), `a11y-checklist.md` (punto "Diálogos").

Severidad: **Alta** (bloquea o desinforma a un usuario de lector de pantalla/teclado, o riesgo funcional), **Media** (degrada la experiencia, hay rodeo), **Baja** (coherencia, mantenimiento). Esfuerzo: **S** (< 0,5 día), **M** (0,5–2 días), **L** (> 2 días), con tests incluidos.

## 1. Alcance real y correcciones al inventario de la tarjeta

- No existen `ConfirmDialog`, `MigrationsDialog` ni un diálogo de privacidad. La opción de privacidad es la casilla "Don't save query history for this connection" dentro de `ConnectionDialog` (`ConnectionDialog.qml:902-912`). UX.md:113 dice que no hay diálogo de lista de migraciones: el árbol es la lista.
- La barra de menús es `AppMenuBar` sobre `QMenuBar`; la paleta de comandos es `CommandPalette` (también `QDialog`).
- **Leídos completos** (segunda pasada, tras la revisión de QA): `QDialog`, `QMenu`, `QMenuItem`, `QMenuBar`, `QMenuBarItem`, `QComboBox`, `QTextField`, `ConnectionDialog`, `PasswordDialog`, `HostKeyDialog`, `SettingsDialog`, `ExportDialog`, `DumpDialog`, `MigrationSettingsDialog`, `MigrationSettingsForm`, `AboutDialog`, `ShowSqlDialog`, `ApplyConfirmDialog`, `ConfirmRunDialog`, `ConfirmAnalyzeDialog`, `ConfirmActionDialog`, `MigrationConfirmDialog`, `DeleteConnectionDialog`, `CloseTabDialog`, `DiscardChangesDialog`, `NameDialog`, `MoveToDialog`, `PreviewSqlDialog`, `ColorPicker`, `AiConnectionForm`, `CompletionPopup` y la parte de `CommandPalette` hasta la l.230. De los menús: los `QMenu` de `AppMenuBar`, `ConnectionList`, `DataTab`, `HistoryView`, `SavedView` y `TablePropertiesView` (solo el bloque del menú y su apertura, no el resto de cada vista).
- **Fuera de alcance, no leídos:** los selectores de archivo y de carpeta (`FilePicker`, `FolderPicker`, `ExportFilePicker`, `DumpFilePicker`, `PropertiesFilePicker`: envoltorios de diálogos nativos del sistema, cuya accesibilidad no depende del QML de Quarry), `ErrorPanel` y `SuggestionRow` (solo grep), y `CommandPalette` desde la l.230.

## 2. Controles base

| Control | Rol / nombre accesible | Foco y teclado | Notas |
|---|---|---|---|
| `QDialog` (`Quarry/Controls/QDialog.qml`) | **Ninguno**: no hay `Accessible.*` ni anuncio al abrir (H-01) | Modal; Esc (`closePolicy: CloseOnEscape`, l.18); guarda el foco previo y lo devuelve en `onClosed` (l.23-36) | `tst_controls.qml:380` prueba que Tab no sale con 6 pulsaciones en un diálogo de muestra |
| `QMenu` | Lista (`Accessible.role: List`, nombre = `title`, l.48-49); ítems `MenuItem` | `onOpened` da foco (l.37); ítems `StrongFocus` | Sin rol de menú emergente ni anuncio al abrir; un menú sin `title` queda sin nombre (H-09) |
| `QMenuItem` | `MenuItem`, nombre = texto, descripción = atajo (l.28-34); `checkable/checked` expuestos | Resaltado con borde, no solo relleno (l.104-106) | El atajo existe como propiedad (`shortcutText`) pero solo la barra de menús lo usa (H-08) |
| `QMenuBar` / `QMenuBarItem` | `MenuBar` "Menu bar"; títulos `MenuItem` | Los títulos no son parada de Tab (`focusPolicy: NoFocus`); se entra con F10 y flechas (`QMenuBarItem.qml:5-7`) | Sin menú global en macOS (H-07) |
| `QComboBox` | `ComboBox`, nombre = `accessibleName`, descripción = valor actual, `expanded` (l.27-32); ítems `ListItem` con `selected` | `StrongFocus`, anillo de foco, marca de actual con barra, no solo color | Desplegable sin rol propio; ver H-10 |
| `QTextField` | `EditableText`, nombre = `accessibleName` o placeholder, `passwordEdit` (l.27-32) | Anillo de foco | Qt no expone el nombre en campos de contraseña (H-03) |

## 3. Inventario de diálogos

Todos heredan de `QDialog` (H-01, H-02 aplican a todos). Todos se crean en `MainWindow.qml` (l.2020-2235) con `Loader`, salvo los que viven dentro de su vista (`NameDialog`, `MoveToDialog`, `ConfirmActionDialog` en History/Saved/Export). Foco inicial, Esc y anuncios, según el código:

| Diálogo | Foco inicial | Esc | Anuncios propios | Validación / deshabilitados | Observaciones |
|---|---|---|---|---|---|
| `ConnectionDialog` | Campo Name (l.391) | Cierra y **descarta lo escrito sin avisar** | Sí: `announce()` (l.116-119) para errores de campo, guardado y prueba | Errores por campo con icono+texto, `Accessible.description` "Required"+error (l.259, 356, 547); Save deshabilitado con el motivo escrito al lado y como descripción (l.1085, 1112) | Flickable sin barra (H-04); campos de contraseña sin etiqueta accesible (H-03); estructura (H-12) |
| `PasswordDialog` | Campo (l.49) | Cierra y emite `dismissed` | No; el texto explicativo (l.22) no se lee al abrir (H-01) | Reintento con icono+texto en negrita (l.68-87) | Sí tiene la solución al nombre oculto (l.104-105) |
| `HostKeyDialog` | Cancel (o Close en `mismatch`) (l.68) | Cierra = rechazar | La descripción de Cancel/Close lleva el mensaje (l.207, 232) | Huellas seleccionables, con nombre y descripción (l.96-120) | Buen ejemplo de la solución parcial a H-01 |
| `SettingsDialog` | Combo Theme (l.208) | Cierra | `announce` del resultado de Test (l.45, 258) | Cada cambio se aplica al instante; un solo botón "Close". "Suggest while typing" se deshabilita sin `completion` (l.404) y el botón Test de Claude Code mientras comprueba (l.473), ambos sin motivo accesible propio (el estado "checking" sí aparece en el texto de estado, l.481-516) | Flickable sin barra (H-04). Los tres `ToolRow` de "Database tools" nunca se deshabilitan: Test solo busca el programa (l.94) |
| `ExportDialog` | Lista de formatos (l.175) | Ocupado: Esc **cancela** la exportación (l.169, 247); si no, cierra | Sí (l.71-74, 189) | Aceptar deshabilitado con motivo en la descripción (l.654-655) | Flickable sin barra (H-04) |
| `DumpDialog` | Campo de ruta, o Cancel si no es compatible (l.232) | Ocupado: Esc **pregunta** (`askStop`, l.316) | Sí (l.80) | Botón deshabilitado con motivo en la descripción (l.977-978) | No pide contraseña (H-05); Esc distinto que en Export (H-13) |
| `MigrationSettingsDialog` (+ `MigrationSettingsForm`) | Combo "Type of project" (l.47) | Cierra | Solo al pulsar Save con un bloqueo (`trySave`, l.34-38); **no** anuncia el resultado de la comprobación de carpeta (H-20) | Save nunca se deshabilita; el motivo del bloqueo está en `migrationStatus` (Form l.355-366: solo texto, sin icono, con nombre "Error: …") | La carpeta no tiene `Accessible.description` con su error (sí la tienen los campos PHP y raíz, Form l.234, 305); título "Migrations of %1" |
| `AboutDialog` | Close (l.39); el visor de licencias recibe el foco al abrirlo (l.31) | Cierra | "Licenses copied" (l.244) | — | Visor con rol `EditableText` de solo lectura; `Heading` nivel 1 dentro de un diálogo cuyo título es nivel 2 (H-23); `description` (l.20) es una propiedad no usada como `Accessible.description` |
| `ShowSqlDialog` | Visor SQL (l.28) | Cierra | — | Copy deshabilitado sin SQL o sin `copyAction` (l.127); con SQL vacío el visor dice "No SQL statement available yet." (l.57), con `copyAction` nulo no hay explicación | `sqlFlick` sin barra (H-04); Copy sin `Accessible.description` (H-24) |
| `ConfirmRunDialog` | Cancel (l.38) | Cierra = rechazar | La descripción de Cancel lleva el resumen (l.141) | Lista con rol y nombre por sentencia (l.83-96) | Botón "Run anyway" en variante `danger`; texto + icono, no solo color |
| `ConfirmAnalyzeDialog` | Cancel (l.36) | Cierra = rechazar | Descripción en Cancel (l.91) | — | Falso positivo del clasificador (H-06) |
| `ConfirmActionDialog` | Cancel (l.23) | Cierra | — | — | Genérico (reemplazar archivo, parar un volcado, borrar consulta); el mensaje (l.31) no está en la descripción de Cancel, a diferencia de `DiscardChangesDialog` (H-01, H-21) |
| `ApplyConfirmDialog` | Campo de nombre (l.47) | Cierra | — | Save deshabilitado hasta que el nombre coincide exactamente (l.20, 104); sin aviso mientras se escribe | **Comprobado en código:** el botón no tiene `Accessible.description` (a diferencia de `DeleteConnectionDialog.qml:85` y `MigrationConfirmDialog.qml:214`); el motivo solo está en el texto del diálogo (l.73) y en el nombre del campo (l.83). Ver H-21 |
| `MigrationConfirmDialog` | Cancel (l.57) | Cierra = rechazar | — | Confirmar deshabilitado con motivo en descripción (l.214) | Cancel sin descripción; 8 líneas de contexto antes de los botones, el comando es un `QTextField` de solo lectura con descripción (l.156-165) |
| `DeleteConnectionDialog` | Campo de nombre si es producción, si no Cancel (l.30) | Cierra | — | Motivo en la descripción (l.85) | Sin producción: Cancel sin descripción del texto (l.38) |
| `CloseTabDialog` | Cancel (l.27) | Cierra = cancelar | — | — | Cancel sin descripción del texto (l.35) |
| `DiscardChangesDialog` | Cancel (l.38) | Cierra = cancelar | Descripción en Cancel (l.60) | — | Es el modelo a seguir |
| `NameDialog` | Campo, texto seleccionado (l.40-43) | Cierra | — | Confirmar deshabilitado y texto visible "Enter a name to continue." (l.64-71): el motivo está en pantalla y lo lee el recorrido del lector, pero no está ligado al campo ni al botón | H-11 |
| `MoveToDialog` | Lista de carpetas (l.47) | Cierra; Enter mueve (l.72) | — | Move deshabilitado si el destino es el actual (l.153), sin motivo aparte de "(current)" en la fila (l.114) | Lista con `Accessible.selected` y nombre "…, current location" (l.91) |
| `PreviewSqlDialog` | Lista de sentencias (l.38) | Cierra | — | — | Cada fila es un solo `ListItem` con todo el texto (l.75-76, los hijos van `ignored`); lista sin barra (H-04) |
| `CommandPalette` | Campo de búsqueda (l.144) | Cierra; también cierra al pulsar fuera (l.135) | "N commands" al filtrar (`announce`) | Comandos deshabilitados al 60 % de opacidad (l.67), sin motivo | Modelo "combobox + lista" (foco en el campo, fila actual solo con `Accessible.selected`, l.71): ver H-19 |

### 3.1 Orden de Tab, foco visible y agrupación por diálogo

El orden de Tab sigue el orden de declaración en el `ColumnLayout` (no hay `KeyNavigation` ni `focusPolicy` ad hoc salvo donde se indica), que coincide con el visual. Foco visible: `QButton`, `QTextField`, `QComboBox` y `QCheckBox` dibujan su propio anillo (`FocusRing`); las listas y visores propios (`TextEdit`, `ListView`) lo declaran uno a uno con `FocusRing { inset: true }`: `AboutDialog.qml:212`, `ShowSqlDialog.qml:76`, `HostKeyDialog.qml:117`, `PreviewSqlDialog.qml:116`, `MoveToDialog.qml:131`, `ConfirmRunDialog.qml:127`, `ExportDialog.qml:385`, `DumpDialog.qml:617, 950`, `ColorPicker.qml:116`. No hay controles internos sin anillo en lo leído; el `TextEdit` de detalles de `SettingsDialog.qml:553` también lo tiene.

| Diálogo | Orden de Tab (de arriba abajo) | Acciones: agrupación y jerarquía |
|---|---|---|
| `ConnectionDialog` | Engine, Name, campos del motor, "Advanced options", campos avanzados, almacén de contraseña, Password, [SSH: casilla, host, puerto, usuario, autenticación, clave/Browse, almacén, secreto], colores (una parada), Production, No-history, [Migrations: tipo, carpeta…], [AI: casilla y opciones], Test connection, [Ask every time instead], Cancel, **Save** (primary) | Cancel/Save fuera del área desplazable; "Test connection" dentro, al final (H-12) |
| `PasswordDialog` | Campo, Cancel, **Connect** | Correcta |
| `HostKeyDialog` | Huellas (`TextEdit` de solo lectura), Cancel, Trust once, **Trust and remember** | Tres acciones del mismo peso visual: ninguna es `primary` ni `danger`; la más permisiva ("remember") va la última y es la que Enter no activa (el foco empieza en Cancel). Correcto |
| `SettingsDialog` | Theme, Density, − / + / Reset del zoom, Animations, Language, Suggest while typing, [Claude Code: ruta, Browse, Test, Details, texto, Copy details, log, Open log folder], [pg_dump, pg_restore, psql: ruta, Browse, Test], **Close** | Un solo botón primario; sin agrupación visual salvo los `Heading` nivel 3 de las dos secciones. Las preferencias de arriba no tienen encabezado (H-12) |
| `ExportDialog` | Formatos (una parada), [Separator, cabecera, BOM / tabla, filas por INSERT], Rows to export, File, Browse, Cancel, **Export** | Correcta; durante el trabajo solo "Cancel export" |
| `DumpDialog` | Contents, [Format, Schemas, Owners], Choose tables, [búsqueda, Select shown, Clear shown, lista, Include tables…], File, Browse / [restauración: frase, nombre], Cancel, **Dump** (primary) o **Restore** (danger) | "Restore" es `danger` y exige la frase: correcto. Los dos modos comparten el diálogo |
| `MigrationSettingsDialog` | Tipo, [SSH remoto, carpeta, tabla, PHP, Browse, raíz, Browse], Cancel, **Save** | Correcta |
| `AboutDialog` | (información) Third-party licenses, Close; (licencias) visor, Back, Copy text, Close | "Close" está en las dos vistas; "Back" y "Close" conviven (dos salidas) |
| Diálogos de confirmación (`ConfirmRun`, `ConfirmAnalyze`, `ConfirmAction`, `CloseTab`, `DiscardChanges`, `DeleteConnection`, `MigrationConfirm`, `ApplyConfirm`) | [lista o campo], Cancel, acción | Cancel primero y con el foco; la acción destructiva es `danger` y con texto específico ("Run anyway", "Close and delete text"). Excepción: "Run and analyze" es `primary` fuera de producción (`ConfirmAnalyzeDialog.qml:99`) |
| `NameDialog`, `MoveToDialog`, `PreviewSqlDialog`, `ShowSqlDialog` | [campo/lista], Cancel/Close, acción primaria | `ShowSqlDialog`: Copy SQL, **Close** (primary) |

### 3.2 Validación y mensajes de error por diálogo

| Diálogo | Cuándo se valida | Cómo se muestra y se anuncia | Brechas |
|---|---|---|---|
| `ConnectionDialog` | Al salir del campo (`touched`) o al pulsar Save/Test (`showFieldErrors`) | Icono + texto bajo el campo; `announce()` cortés al aparecer, assertive al fallar el guardado o la prueba | Los campos numéricos solo llevan `ImhDigitsOnly` (una pista, no restringe en escritorio): el error llega por el motor |
| `SettingsDialog` | Test de Claude Code / de cada herramienta, a petición | Icono + texto + `announce` (polite si OK, assertive si falla) | Ninguna: los campos de ruta no se validan hasta Test, y se explica en la descripción (l.75, 457) |
| `ExportDialog` | Al pulsar Export (`controller.start` devuelve el error) | Texto rojo en negrita con icono + `announce` assertive (l.122-125) | "Rows per INSERT" vacío se convierte en 1 sin avisar (l.119); el nombre de tabla y la ruta solo se comprueban al empezar (H-22) |
| `DumpDialog` | `canSubmit` en vivo; errores al empezar | Igual que Export; el botón explica por qué está deshabilitado (l.978) | La explicación es una frase fija que no distingue la causa real (H-22); la frase de confirmación del restore no da respuesta mientras se escribe |
| `MigrationSettingsDialog` / formulario | `migrationCheckTimer` 400 ms al escribir y al salir del campo | Texto de estado bajo la carpeta; PHP y raíz con aviso (icono + texto) | El estado cambia sin anunciarse (H-20) |
| `PasswordDialog` | No hay: el servidor responde | "The password was not accepted" con icono y negrita al reabrir; sin anuncio propio | Ver H-01 (el texto de reintento no se lee al abrir) |
| `NameDialog`, `MoveToDialog` | En vivo | Texto "Enter a name to continue."; Move deshabilitado | Sin anuncio de que el botón se habilita |
| `ApplyConfirmDialog`, `DeleteConnectionDialog` (producción), `MigrationConfirmDialog` (producción), AI en `ConnectionDialog` | Coincidencia exacta del nombre en vivo | `AiConnectionForm` dice "The name matches." (l.432, 437); los otros tres no dan respuesta mientras se escribe | H-21 |

## 4. Inventario de menús

| Menú | Origen | Contenido | Teclado | Observaciones |
|---|---|---|---|---|
| Barra de menús | `AppMenuBar.qml` (generada desde `CommandRegistry`; `QMenu` creados al abrirse, l.264-313) | Connection, Editor, Data, History, Navigate, View, Help, More | F10 + flechas; atajos visibles (`shortcutText`, l.256) | Ítems deshabilitados sin motivo (H-11); sin menú global en macOS (H-07) |
| Opciones de búsqueda del árbol | `ConnectionList.qml:1324-1368` | 7 opciones excluyentes (radio) | Botón con nombre "Search options" | **Buena práctica**: la opción "Migrations" deshabilitada tiene descripción y una línea explicativa en el menú (l.1355-1367) |
| Acciones de conexión | `ConnectionList.qml:1370-1480` | Edit, Duplicate, Disconnect, Migrations…, Dump…, Restore…, Delete, Show structure | Shift+F10 / Menú (l.10, 804) | H-08, H-11, H-14, H-15 |
| Opciones de columna | `DataTab.qml:1034-1153` | Orden, filtros por valor de celda y del portapapeles, Clear column | Tecla Menú en el grid (`QuarryGrid.qml:784`) | Cabeceras de sección como ítems deshabilitados (H-11) |
| Acciones de historial | `HistoryView.qml:445-487` | Copy to editor, Run, Copy SQL, Delete entry | Shift+F10 / Menú (l.223) | Sin atajos en el menú (H-08); "Delete entry" borra sin confirmar (l.76-81) (H-18) |
| Acciones de consulta y de carpeta | `SavedView.qml:548-625` | Open, Rename…, Move to…, Delete… / Expand or collapse, Rename folder…, Delete folder… | Shift+F10 / Menú (l.285) | Sin atajos en el menú (H-08) |
| Exportar propiedades | `TablePropertiesView.qml:440-462` | CSV, JSON, HTML, Markdown | Botón "Export" | **Sin `title`**: la lista no tiene nombre (H-09) |
| Combos | Ver la tabla de abajo (11 declaraciones de `QComboBox`; una es el componente `OptionCombo` de Ajustes, usado 4 veces) | — | `StrongFocus`, flechas | H-10 |

### Inventario de `QComboBox`

| Archivo:línea | Combo | Nombre accesible | Deshabilitado | Observaciones |
|---|---|---|---|---|
| `ConnectionDialog.qml:271` | Enum de un campo del motor (`FieldDelegate`) | `field.label` | Nunca | Sin descripción de "Required" aunque la etiqueta lleve `*` (a diferencia de los `QTextField`, l.259) |
| `ConnectionDialog.qml:495` | Engine | "Engine" | Se oculta al editar (l.497) | Ver H-12 (orden del formulario) |
| `ConnectionDialog.qml:622` | Password storage | "Password storage" | Nunca | `onModelChanged` reasigna `currentIndex` (l.627) |
| `ConnectionDialog.qml:747` | SSH authentication | "SSH authentication" | Nunca | — |
| `ConnectionDialog.qml:809` | SSH secret storage | "SSH secret storage" | Nunca | — |
| `SettingsDialog.qml:298, 317, 376, 393` (`OptionCombo`, l.11) | Theme, Density, Animations, Language | La etiqueta vecina (`themeLabel`…) | Nunca | Cambian la app al instante; el cambio de idioma/tema no se anuncia (H-10) |
| `ExportDialog.qml:407` | Separator (solo CSV) | `delimiterLabel` | Nunca | — |
| `ExportDialog.qml:494` | Rows to export | `scopeLabel` | `scopes.length > 1` falso (l.501) | El motivo está en `scopeNote` (l.505-523), texto visible, no en el combo (H-10) |
| `DumpDialog.qml:400` | Contents | `contentLabel` | Nunca | — |
| `DumpDialog.qml:417` | Format (PostgreSQL) | `formatLabel` | Se oculta si no es PostgreSQL | Cambiar el formato reescribe la ruta (l.424-427) sin avisar (H-22) |
| `MigrationSettingsForm.qml:138` | Type of project | "Type of project" | Nunca | Incluye la opción "None" (`migration_controller.cpp:197`): con `kind === ""` el resto del formulario se oculta, bien |
| `MainWindow.qml:1637` | Connection de la pestaña (barra de herramientas) | "Connection of %1" | Sí para pestañas de datos, estructura y migración (l.1650) | **Buena práctica parcial:** `Accessible.description` explica por qué (l.1651), pero un combo deshabilitado no recibe el foco (H-10) |

Todos los menús contextuales ejecutan la acción **después de cerrarse** (`onClosed` + `Qt.callLater`), de modo que el diálogo que abren recuerda el control de origen y no la ventana del menú. Es correcto y se debe conservar.

## 5. Lo que ya está bien

- Foco inicial en la opción segura (Cancel) en todos los diálogos destructivos; en producción se pide escribir el nombre.
- El estado no depende solo del color: errores con icono y texto, marca de actual en combos y paleta con barra, resaltado de menús con borde.
- Anuncios (`Accessible.announce`) con prioridad *assertive* para errores en ConnectionDialog, Export, Dump y Settings.
- Los botones deshabilitados de `ExportDialog` (l.655), `DumpDialog` (l.978), `DeleteConnectionDialog` (l.85), `MigrationConfirmDialog` (l.214) y `ConnectionDialog` (Save, l.1112) llevan el motivo en `Accessible.description`. Matiz: un control deshabilitado **no recibe el foco con Tab**, así que la descripción solo la alcanza el cursor de lectura del lector; por eso el patrón completo es además una línea de texto visible (como en `ConnectionDialog.qml:1085`, `NameDialog.qml:64-71` o `ConnectionList.qml:1361-1367`). Ver H-11.
- `ConfirmRunDialog` no es un ejemplo de lo anterior: allí la descripción (l.141) va en Cancel, que está habilitado, y resume el diálogo.
- `ColorPicker` (grupo de radio con una sola parada de Tab, flechas, Home/End, nombre escrito del color elegido, marca de comprobación), `AiConnectionForm` (`dirty`, motivo de bloqueo visible y como descripción, validación de "Maximum tables sent" con icono+texto, l.359-389) y `CompletionPopup` (no toma el foco; `SqlEditor` anuncia "No suggestions", l.127) no tienen hallazgos de accesibilidad propios, solo medidas literales (H-16).
- `Theme.animationDuration` vale **0 con movimiento reducido**: `theme_manager.h:96` devuelve 0 cuando `m_reducedMotion`, que se calcula en `theme_manager.cpp:121-136` (`Animations::Off`, o `System` con `Qt::MotionPreference::ReducedMotion`). Las transiciones de `QDialog` y `QMenu` usan ese valor; los giros del spinner solo corren con `animationDuration > 0` (`ConnectionDialog.qml:1000`, `SettingsDialog.qml:499`). *Por verificar en ejecución*: que el cambio de la preferencia del sistema con la app abierta actualice `motionChanged`.

## 6. Hallazgos

### H-01 · `QDialog` sin rol, nombre ni anuncio al abrir — **Alta** · M
- `src/app/qml/Quarry/Controls/QDialog.qml:6-78`: ningún `Accessible.*`; el título (`Heading`, l.69-77) es solo un hijo del `header`.
- Efecto: el lector no anuncia "diálogo" ni el título al abrirse; el foco cae en un campo o botón sin contexto. Varios diálogos lo remedian con una descripción en el botón inicial (`HostKeyDialog.qml:207`, `ConfirmRunDialog.qml:141`, `ConfirmAnalyzeDialog.qml:91`, `DiscardChangesDialog.qml:60`), pero los que empiezan en un campo (`PasswordDialog`, `NameDialog`, `ApplyConfirmDialog`, `ConnectionDialog`, `SettingsDialog`) no: p. ej. la explicación de `PasswordDialog.qml:22` nunca se lee.
- Corrección: en `QDialog` poner `Accessible.role: Accessible.Dialog`, `Accessible.name: title`, `Accessible.description` (propiedad `accessibleDescription` que cada diálogo rellena con su texto principal) y anunciar (`Accessible.announce`, cortés) título y descripción en `onOpened`. Retirar los rodeos de los cuatro diálogos de arriba. Añadir a `tst_controls.qml` una comprobación del rol y el nombre y a `walker.problems`.

### H-02 · Atrapado de foco por comprobar más allá del diálogo de muestra — **Media** · M
- `QDialog.qml:16,17` (`modal: true`, `focus: true`) y `tst_controls.qml:380-397`: el test solo cubre un diálogo de 6 paradas. La tarjeta indica posible fuga con Tab.
- Casos sin cobertura: diálogos con `Flickable` (los que hacen `reveal` por `activeFocusItemChanged`: `ConnectionDialog.qml:454-460`, `SettingsDialog.qml:241-247`, `ExportDialog.qml:207-213`), diálogos anidados (`ExportDialog` → `ConfirmActionDialog` "Replace file?", l.234) y la vuelta al selector de archivos nativo. *Por verificar en ejecución.*
- Corrección propuesta: un test de recorrido por cada diálogo real (Tab y Shift+Tab, N+2 pulsaciones, que el foco no salga) en `tst_mainwindow.qml`, y, si falla, hacer que `QDialog` sea un `FocusScope` con un `KeyNavigation` circular o un manejador de Tab en el `contentItem`.

### H-03 · Nombre oculto en los campos de contraseña de `ConnectionDialog` — **Alta** · S
- `ConnectionDialog.qml:641-653` (Password) y `828-842` (SSH secret/passphrase): `accessibleName` está puesto, pero Qt no lo devuelve en un `TextInput` con `echoMode: Password`. `PasswordDialog.qml:104-105` ya aplica la solución (`Accessible.description: root.fieldLabel`); estos dos campos no.
- Efecto: el lector dice "contraseña, editable" sin decir cuál (la del motor o la del túnel). Además la descripción que se anuncia en los otros campos ("Required", errores) no existe aquí.
- Corrección: hacerlo una sola vez en `QTextField.qml` (`Accessible.description` = nombre cuando `echoMode` es Password, concatenado con la descripción del uso) y quitar el rodeo de `PasswordDialog`. Test en `tst_controls`.

### H-04 · `Flickable` sin barra de desplazamiento visible (QUA-36) — **Media** · S
- `ConnectionDialog.qml:465-474` (la que motivó QUA-36), `SettingsDialog.qml:266-275`, `ExportDialog.qml:259-269`, `DumpDialog.qml:327-337`; además las listas con `clip` de `ConfirmRunDialog.qml:72-81`, `PreviewSqlDialog.qml:52-61`, `DumpDialog.qml:540` (tablas) y `:907` (registro), y el visor de `ShowSqlDialog.qml:43`. Precedente correcto: `AboutDialog.qml:151` ya usa `T.ScrollBar.vertical: QScrollBar {}`.
- Efecto: con el zoom al 200 % o con una ventana baja no se ve que hay más contenido; solo el foco lo revela (`reveal`). Existe `QScrollBar.qml` en los controles.
- Corrección: `ScrollBar.vertical: QScrollBar {}` en cada uno (política `AsNeeded`, con espacio reservado para que no cambie el ancho del diálogo). Revisar `Layout.preferredWidth: form.implicitWidth` de `SettingsDialog` por el mismo motivo.

### H-05 · `DumpDialog` no pide la contraseña — **Alta** (funcional) · M
- `src/app/ui/dump_controller.cpp:563-572`: con una conexión "Ask every time" y sin contraseña en memoria `begin()` devuelve "Connect first: open the connection in the tree…" (el `shortcut:` está documentado en l.565).
- Efecto: el usuario rellena todo el diálogo, pulsa Dump y solo entonces se entera. Esta tarjeta lo ve como un fallo de estructura: el diálogo debería avisar **antes** (texto bajo la ruta y botón deshabilitado con motivo) o pedirla.
- Corrección: reutilizar `PasswordDialog` (señal `submitted`) desde `DumpController` igual que lo hace la expansión del árbol; mientras tanto, mostrar el aviso al abrir el diálogo. Ver ROADMAP.md H14 (decisión previa del agente: "se da un error en vez de pedirla"); requiere nueva decisión del usuario.

### H-06 · Falso positivo de `EXPLAIN` con `ANALYZE false` (QUA-37) — **Baja** · S
- `src/core/src/sql_safety.cpp:55-85` (`skipExplainToCommand`): cualquier palabra `analyze`/`analyse` dentro de la lista de opciones activa `analyze = true`, aunque sea `EXPLAIN (ANALYZE false) DELETE …`. El comentario (l.55-58) lo reconoce (`shortcut:`).
- Efecto: un diálogo de confirmación de más (`ConfirmRunDialog`/`ConfirmAnalyzeDialog`), nunca uno de menos.
- Corrección: leer el valor tras `ANALYZE` (`false`, `off`, `0` → no cuenta) y añadir casos a `tests/core` (sql_safety). El otro sentido (sentencia que sí se ejecuta y no se avisa) no se ha encontrado; conviene un test negativo.

### H-07 · `QMenuBar` sin menú global en macOS — **Media** (solo macOS) · L
- `Quarry/Controls/QMenuBar.qml:7-8` (`shortcut:` documentado).
- Efecto: en macOS la barra vive dentro de la ventana; VoiceOver y la convención del sistema esperan la barra superior. macOS está en pausa en la CI (ROADMAP "Pausas"), de ahí que esté sin hacer.
- Corrección: `Qt.labs.platform.MenuBar` generado desde `CommandRegistry` solo en macOS (la barra interna oculta). Es una API de Qt ya incluida, pero **requiere aprobación** según CLAUDE.md. Retomar cuando se reactive macOS.

### H-08 · Los menús contextuales no muestran atajos — **Baja** · S
- `ConnectionList.qml:1418-1479`, `HistoryView.qml:468-486`, `SavedView.qml:570-624`: ningún `QMenuItem` usa `shortcutText`, aunque existen F2 (renombrar), Supr (borrar), Mod+C (copiar SQL) (cabeceras de `HistoryView.qml:9`, `SavedView.qml:9`). La barra de menús sí los muestra (`AppMenuBar.qml:256`).
- Corrección: pasar `shortcutText` con el texto formateado de la plataforma (el mismo helper que `CommandRegistry`). Cuidado con los textos traducidos y con macOS (⌘).

### H-09 · Menú de exportar sin título y nombre de lista vacío — **Baja** · S
- `TablePropertiesView.qml:440-462`: `exportMenu` no define `title`, y `QMenu.qml:49` lo usa como `Accessible.name` de la lista. Los demás menús sí tienen (`ConnectionList.qml:1327,1389`, `HistoryView.qml:451`, `SavedView.qml:553,596`, `DataTab.qml:1045`).
- Corrección: `title: qsTr("Export as")`. Añadir al test de menús que todo `QMenu` tiene `title`.
- Sub-hallazgo: `QMenu.qml:48` da a la lista el rol `List`, no un rol de menú emergente. *Por verificar con NVDA/Narrator* si anuncian "menú". Si no, añadir `Accessible.role: Accessible.PopupMenu` en el `QMenu` y anunciar el título al abrir.

### H-10 · `QComboBox`: nombre, valor y desplegable — **Baja** · S
- `QComboBox.qml:27-32`: el valor actual se expone como descripción, no como valor; `l.116-118` repite el nombre del combo en la lista del desplegable; `l.25,92,105,108` usan medidas literales (H-16).
- Combos deshabilitados (inventario de la sección 4): solo hay dos. `ExportDialog.qml:494-502` ("Rows to export", cuando hay una sola opción o ninguna) explica el motivo en un texto vecino (`scopeNote`, l.505-523) que no está ligado al combo; `MainWindow.qml:1637-1651` (conexión de la pestaña) lo explica en `Accessible.description`, que un combo deshabilitado no deja alcanzar con Tab. `QComboBox.qml:25` solo baja la opacidad al 60 %.
- Corrección: (a) `QComboBox` gana una propiedad `disabledReason` que, si el combo está deshabilitado, rellena `Accessible.description` y el `QToolTip`; (b) en los dos casos de arriba, además, texto visible: ligar el `scopeNote` ya existente al combo con `Accessible.description`, y en la barra de herramientas añadir el motivo al `QToolTip` del combo (el recurso que UX.md ya usa para los botones de migraciones); (c) *por verificar* con lectores si `Accessible.description` = valor actual produce lecturas duplicadas; si es así, usar el valor propio de la plataforma. Los ajustes de `SettingsDialog` (tema, idioma, animaciones) cambian la app al instante sin anuncio: añadir un anuncio cortés del nuevo valor es parte del mismo trabajo.

### H-11 · Deshabilitados sin motivo y cabeceras falsas en menús y botones — **Media** · M
- `DataTab.qml:1069-1072` ("Cell value") y `1106-1110` ("Clipboard"): son cabeceras de sección hechas con ítems `enabled: false`; un lector los anuncia como "no disponible" y se ven atenuados como si fueran acciones. Los ítems de filtro (`DataTab.qml:1050-1147`) se deshabilitan por `saving`, `hasCell` o `hasClip` sin motivo; el texto "= (no cell)" ayuda pero no es general.
- `ConnectionList.qml:1428-1432` ("Disconnect" deshabilitado sin motivo; basta con "Not connected" en la descripción) y los comandos de `AppMenuBar` (`command.enabled`, l.257) y de la paleta (`CommandPalette.qml:67`) no explican por qué no están disponibles.
- `NameDialog.qml:103`: el motivo ya es una línea visible (l.64-71, la misma regla que usa UX.md para los botones de migraciones), así que **no es una brecha de contenido**; solo falta ligarlo al botón con `Accessible.description`. `ShowSqlDialog.qml:127` (Copy) sí es una brecha cuando `copyAction` es nulo (H-24).
- **Matiz clave:** un control deshabilitado no recibe el foco con Tab, por lo que `Accessible.description` por sí sola no basta para quien navega solo con teclado (la alcanza el cursor de lectura, no el foco). La regla de la app debe ser **texto visible + descripción**, y la descripción sola solo es aceptable donde el texto ya está en el diálogo.
- Corrección: (a) cabeceras de menú como un tipo `QMenuHeading` (texto, `Accessible.role: StaticText`, no enfocable) y no como ítems deshabilitados; (b) en los menús contextuales, un ítem deshabilitado lleva `Accessible.description` con el motivo **y** el motivo se ve (la línea del menú de búsqueda, `ConnectionList.qml:1361-1367`, es el patrón; *por verificar*: `T.Menu` suele saltar los ítems deshabilitados con las flechas, en cuyo caso tampoco ahí es alcanzable la descripción y la línea visible es la única vía segura); (c) para botones deshabilitados de diálogo, el motivo en una línea visible junto a los botones, y la descripción como refuerzo; (d) para los comandos de la barra y la paleta, un `disabledReason` opcional en `CommandRegistry` (requiere cambiar el registro: M).

### H-12 · `ConnectionDialog` sin agrupación ni jerarquía uniforme — **Media** · M
- `ConnectionDialog.qml:462-1051`: un solo formulario de unas 15 secciones. Los subtítulos son `Heading` de nivel 3 para Password, SSH tunnel, Color y AI assistant (l.607, 675, 860, 956), pero "Project migrations" es un `Text` normal (l.931-936) y "Production connection" y la casilla del historial no tienen título (l.880-921); la casilla de privacidad queda enterrada entre producción y migraciones.
- "Test connection" está al final del área desplazable (l.977), lejos de Save/Cancel, que están fuera (l.1079-1114). El campo Password va tras "Advanced options" (l.580-599 → 601), lo cual no es el orden esperado (los campos habituales del motor, contraseña, avanzadas).
- Corrección: secciones con `Heading` (Connection, Security, Appearance, Privacy, Integrations) en el mismo nivel; "Project migrations" con `Heading`; mover Password antes de Advanced; considerar sacar "Test connection" junto a los botones. Cambios solo de estructura QML; mantener los `alias` que usan los tests.

### H-13 · Esc durante un trabajo no es uniforme — **Baja** · S
- `ExportDialog.qml:247-255` cancela directamente; `DumpDialog.qml:316-323` pregunta antes (`askStop`); UX.md dice "la misma tecla en todas partes".
- Corrección: decidir una única conducta (recomendado: preguntar en las dos si ya se ha escrito algo; cancelar directo si no) y documentarla en UX.md.

### H-14 · `ConnectionList`: orden y separación de acciones destructivas — **Baja** · S
- `ConnectionList.qml:1418-1479`: el separador antes de "Delete" solo es visible con `dumpAvailable` (l.1462-1465); en SQLite "Delete" queda pegado a "Disconnect" y "Migrations…". "Show structure" va después de "Delete" (l.1472-1479, a propósito para que no se muevan los lugares).
- Corrección: separador siempre visible entre las acciones seguras y "Delete"; "Delete" último; sin otro cambio de orden.

### H-15 · Documentación y código discrepan sobre "Migrations…" — **Baja** · S
- UX.md:113 dice que "Migrations…" ya no está en el menú contextual de la conexión, pero `ConnectionList.qml:1434-1440` todavía lo ofrece (visible si `migrationScope.valid`).
- Corrección: decidir cuál manda (ver ROADMAP H12) y actualizar el documento o quitar el ítem.

### H-16 · Medidas y valores literales (QUA-38) — **Baja** · S
- `QMenu.qml:31-33` (`padding: 2`, `overlap: 1`) y `l.57`; `QComboBox.qml:25` (`opacity` 0,6), `l.92` (`2 : 1`), `l.105` (`+ 2`), `l.108` (`padding: 1`), `l.123`; `QDialog.qml:65`; `QTextField.qml:25,38`; `QMenuItem.qml:26,105`; `QMenuBarItem.qml:18,36`; `ConnectionDialog.qml:1003` (`duration: 1000`); `CommandPalette.qml:131` (`/ 10`); `AboutDialog.qml:137,145` (`border.width: 1`, `margins: 1`); `ShowSqlDialog.qml:38`; `CompletionPopup.qml:23,53,59` (`+ 2`, `1`); `DumpDialog.qml:844,945`; `ColorPicker.qml:82,96` (`+ 1`, `0.6`).
- Corrección: añadir a `Theme` `borderWidth`, `focusBorderWidth` (ya hay `focusRingWidth`), `disabledOpacity`, `popupGap` y `spinnerDuration`; sustituir. Un test que busque literales en `Quarry/Controls` evitaría la reincidencia.

### H-17 · `ConnectionDialog` descarta lo escrito al pulsar Esc — **Baja** · M
- `ConnectionDialog.qml:391-396`: Esc cierra y borra (`password = ""`) sin confirmar, aunque el usuario haya rellenado el formulario. `DiscardChangesDialog` existe para las pestañas de datos.
- Corrección propuesta (decisión de diseño, preguntar): pedir confirmación solo si hay cambios respecto al estado inicial. No se ha implementado nada.

### H-18 · "Delete entry" del historial borra sin confirmar ni deshacer — **Baja** · S
- `HistoryView.qml:76-81` (`deleteEntry` llama a `history.remove(row)`), disponible con Supr y desde el menú (l.483-486). "Clear history" sí confirma (l.83-88, `ConfirmActionDialog`). El anuncio del borrado, si existe, lo daría el modelo (l.106): *por verificar*.
- Corrección: decisión de diseño. Opción recomendada: no confirmar (es una sola entrada y el historial es prescindible) pero **anunciar** "Entry deleted" y mantener el foco en la fila siguiente. Alternativa descartada: confirmar cada borrado (fricción alta para un dato de bajo valor).

### H-19 · Paleta de comandos: patrón "combobox + lista" sin vínculo programático — **Baja** · M
- `CommandPalette.qml:173-193, 195-212`: el foco queda en el campo y la fila actual se marca con `Accessible.selected` (l.71), pero Qt no ofrece `aria-activedescendant`; el lector no sabe que la lista pertenece al campo. Compensa el anuncio de "N commands" (l.261-264); al mover con ↓/↑ el lector no recibe la fila actual salvo que implemente el evento de selección. Es lo que pide a11y-checklist ("la opción activa al moverse"). *Por verificar en ejecución* con NVDA y Narrator.
- Corrección: si la verificación falla, anunciar la fila actual con `Accessible.announce` (cortés, con *debounce*) en `onCurrentIndexChanged`. Los comandos deshabilitados (opacidad 0,6, l.67) pasan a decir "unavailable" en el nombre y, cuando exista, su `disabledReason` (H-11).

### H-20 · `MigrationSettingsDialog`: el estado de la carpeta cambia sin anunciarse — **Media** · S
- `MigrationSettingsForm.qml:355-366` (`migrationStatus`) y `:377-382` (comprobación a los 400 ms): el texto de la comprobación ("Checking…", error, "N migrations found") cambia sin `Accessible.announce`; solo `trySave` anuncia (`MigrationSettingsDialog.qml:34-38`). El campo de carpeta (l.177-191) no lleva el error en `Accessible.description`, a diferencia de los de PHP y raíz (l.234, 305). El nombre accesible del estado depende de comparar colores (`color === Theme.danger`, l.365): frágil ante un cambio de tema.
- Además Save no se deshabilita aunque `blocked`: pulsar Save sin carpeta válida anuncia el motivo (assertive), lo cual es aceptable, pero mientras `folderState === "checking"` bloquea sin una línea visible distinta del estado.
- Corrección: anunciar (cortés) al terminar la comprobación; `Accessible.description` del campo = `migrationStatus.text`; sustituir la comparación de colores por una propiedad `isError`. Test en `tst_migration*`.

### H-21 · Diálogos de confirmación sin explicación en el foco inicial ni respuesta al escribir — **Baja** · S
- Cancel sin `Accessible.description` del mensaje en `CloseTabDialog.qml:45-50`, `DeleteConnectionDialog.qml:72-77` (no producción), `ConfirmActionDialog.qml:41-46`, `MigrationConfirmDialog.qml:201-206`. `DiscardChangesDialog.qml:60` y `ConfirmRunDialog.qml:141` sí lo tienen. Todo esto se resuelve de golpe con H-01.
- `ApplyConfirmDialog.qml:104`: Save deshabilitado **sin** descripción (comprobado; la tarjeta lo dejaba como duda). Tampoco `ApplyConfirm`, `DeleteConnection` ni `MigrationConfirm` dicen "coincide" al escribir el nombre completo (sí lo hace `AiConnectionForm.qml:432, 437`); la comparación es exacta y distingue mayúsculas y espacios finales, sin explicarlo.
- Corrección: descripción del motivo en el botón de `ApplyConfirmDialog` ("Type the connection name to enable Save to production"); una línea "The name matches." compartida (componente `TypeToConfirm` reutilizable, también para `DumpDialog.qml:736-762`). Esfuerzo S–M por los tests.

### H-22 · `ExportDialog` y `DumpDialog`: validación tardía y mensajes imprecisos — **Baja** · S
- `ExportDialog.qml:119`: "Rows per INSERT" vacío se sustituye por 1 en silencio (`parseInt(...) || 1`); el nombre de tabla y la ruta solo se validan al pulsar Export (`startError`, l.121-125).
- `DumpDialog.qml:978`: la descripción del botón deshabilitado es una frase fija: "Choose a file and at least one table" (menciona tablas aunque no se haya activado "Choose the tables") y, con `info.supported !== true`, no remite al motivo (l.359-381). `DumpDialog.qml:424-427`: cambiar el formato reescribe la ruta sin avisar. La lista de tablas filtra con el buscador (l.515-521) sin anunciar cuántas quedan (la paleta sí lo hace); `tableList` (l.540) y `logList` (l.907) sin barra de desplazamiento (H-04).
- Corrección: descripciones calculadas según la causa real (`root.disabledReason`); anunciar "N tables shown" con *debounce*; anunciar el cambio de ruta al cambiar de formato.

### H-23 · `AboutDialog`: jerarquía de encabezados invertida — **Baja** · S
- `AboutDialog.qml:66-70` pone un `Heading` de nivel 1 ("Quarry") dentro de un diálogo cuyo título (`QDialog.qml:69-77`) es de nivel 2 ("About Quarry"): el lector ve h2 y luego h1. Además, el diálogo no usa `description` (l.20) como `Accessible.description` (H-01).
- Corrección: bajar el `Heading` a nivel 3 o quitarlo y dejar el nombre en el título. Precedente bueno: el visor de licencias ya usa `T.ScrollBar.vertical: QScrollBar {}` (l.151), que es lo que H-04 pide para el resto.

### H-24 · `ShowSqlDialog`: Copy deshabilitado sin motivo y visor sin barra — **Baja** · S
- `ShowSqlDialog.qml:127`: `enabled: root.sqlText !== "" && root.copyAction !== null`. Con SQL vacío el visor ya dice "No SQL statement available yet." (l.57); con `copyAction` nulo (un fallo de integración, no del usuario) no hay motivo. El `sqlFlick` (l.43-51) no tiene barra de desplazamiento (H-04).
- Corrección: `Accessible.description` de Copy con el motivo; barra con `QScrollBar`. Sin otros cambios.

## 7. Resumen priorizado

| Id | Severidad | Esfuerzo | Tarjeta propuesta |
|---|---|---|---|
| H-01 | Alta | M | `QDialog`: rol, nombre, descripción y anuncio al abrir |
| H-03 | Alta | S | `QTextField`: nombre accesible en contraseñas |
| H-05 | Alta | M | `DumpDialog`: pedir la contraseña o avisar antes |
| H-02 | Media | M | Test de Tab/Shift+Tab por cada diálogo real |
| H-04 | Media | S | Barra de desplazamiento en diálogos con `Flickable` (QUA-36) |
| H-11 | Media | M | Cabeceras de menú y motivos de deshabilitado |
| H-12 | Media | M | Reestructurar `ConnectionDialog` |
| H-07 | Media | L | Menú global de macOS |
| H-20 | Media | S | Anunciar el estado de la carpeta de migraciones |
| H-06 | Baja | S | `EXPLAIN (ANALYZE false)` (QUA-37) |
| H-18, H-19, H-21, H-22, H-23, H-24 | Baja | S–M | Una tarjeta de diálogos de confirmación (H-21), otra de Export/Dump (H-22) y el resto agrupado |
| H-08, H-09, H-10, H-13, H-14, H-15, H-16 (QUA-38), H-17 | Baja | S–M | Agrupables en una tarjeta de coherencia |

## 8. Pasada manual pendiente (no hecha aquí)

Con NVDA/Narrator (Windows), Orca (Linux) y VoiceOver (macOS), según `a11y-checklist.md`: abrir cada diálogo del inventario y comprobar el anuncio del título y del texto (H-01), recorrer con Tab/Shift+Tab (H-02), leer los campos de contraseña (H-03), abrir cada menú y combo (H-09, H-10), probar con zoom 200 % (H-04) y con movimiento reducido del sistema (sección 5).
