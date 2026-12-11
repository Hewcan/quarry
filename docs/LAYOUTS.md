# Layouts en archivos (H20)

La disposición de la aplicación se puede definir en un archivo TOML. Se aplica al arrancar y de nuevo cada vez que se guarda el archivo, sin reiniciar.

## Dónde está el archivo

`~/.config/quarry/layout.toml` (en Windows, `C:\Users\<usuario>\.config\quarry\layout.toml`). La variable de entorno `QUARRY_CONFIG_DIR` cambia la carpeta. Si el archivo no existe, la aplicación usa su disposición por defecto. Para tener un punto de partida se escribe el layout por defecto con `LayoutConfig.createDefaultFile()` (no sobrescribe un archivo existente); su texto es `defaultLayoutText()` en `src/app/ui/layout_document.cpp`.

## Formato

TOML con un subconjunto: comentarios, `[tablas]`, claves simples o entre comillas, textos, enteros, decimales, booleanos y listas. No hay fechas, tablas en línea (`{}`), `[[arrays de tablas]]` ni claves con puntos. Una clave desconocida es un error, para que una errata no se ignore en silencio.

```toml
version = 1                  # opcional; la única versión es 1

[sidebar]
visible = true
width = 320                  # píxeles, 120 a 2000

[results]
visible = false
height = 256                 # píxeles, 120 a 2000

[panels]
ai_chat_width = 380          # panel del chat de IA
record_width = 320           # panel de registro de una pestaña de datos

[tabs]
show_close_buttons = true    # false oculta la X de las pestañas (Ctrl+W sigue funcionando)

[theme]
mode = "dark"                # system | light | dark | high-contrast
density = "compact"          # compact | comfortable
animations = "system"        # system | on | off
zoom = 1.0                   # 0.8 a 2.0

[shortcuts]
"editor.runAll" = "Ctrl+Shift+R"   # reemplaza el atajo y el alternativo
"view.zoomIn" = ""                 # quita el atajo
```

Todas las claves son opcionales: una clave que falta deja el valor que ya tenía la aplicación (el guardado al arrastrar divisores, o el de las métricas del tema). Solo lo que el archivo dice se aplica.

- **Atajos.** La clave es el `commandId` de un comando (`MainCommands.qml`, o la paleta de comandos); el valor, un `QKeySequence` portable (`Ctrl` es `Cmd` en macOS). Un id que no existe no invalida el archivo: aparece en `LayoutConfig.warnings`. Si se quita una línea del archivo, ese comando recupera sus atajos originales.
- **Tamaños.** Se aplican a los paneles y se guardan también como los tamaños arrastrados, de modo que el siguiente arranque los conserva hasta que el archivo cambie. Los anchos de los paneles de chat y de registro se leen al abrirlos.
- **Tema.** `mode`, `density`, `animations` y `zoom` usan los mismos setters que Ajustes y, como ellos, quedan guardados en QSettings. Quitar la clave del archivo no deshace el cambio; hay que ponerle el valor deseado.

## Errores y último layout válido

El archivo se lee y valida en un hilo del pool, nunca en el hilo de UI. Si tiene un error (sintaxis, tipo, rango, clave desconocida, atajo inválido), se rechaza **entero**: la aplicación sigue con el último layout válido y muestra un aviso en la parte superior de la ventana con el archivo, la línea y el motivo (`layout.toml:3: ...`), que además se anuncia a los lectores de pantalla. El aviso desaparece al guardar un archivo correcto, o con "Dismiss". Borrar el archivo vuelve a la disposición por defecto.

## Puntos de extensión

| Qué | Dónde |
|---|---|
| Una clave nueva de layout | `LayoutDocument` (campo), `parseLayout()` (validación y lista de claves conocidas), `LayoutDocument::toMap()` y el `Connections` de `MainWindow.qml` (`onApplyRequested`) |
| Un comando con atajo configurable | Basta con que sea un `Command` registrado en `CommandRegistry`: su `commandId` ya vale en `[shortcuts]` |
| Un ajuste de tema | `LayoutConfig::applyTheme()` |
| Leer el layout desde QML | `LayoutConfig` (singleton): `showTabCloseButtons`, `error`, `hasError`, `warnings`, señal `applyRequested(values)` |
| Más sintaxis TOML | `src/app/ui/toml_parser.cpp` (subconjunto; sin dependencia externa) |

Si el formato cambia de forma incompatible, se sube `version` y `parseLayout()` rechaza las versiones que no conoce.

## Límites conocidos

- Tras guardar, la recarga espera 150 ms (varios editores escriben en pasos) y la lectura es asíncrona.
- Si `~/.config/quarry` no existe, la aplicación lo crea al arrancar (en el hilo del pool) para poder vigilarlo.
- El tema de colores sigue fijo por los tokens de `theme_tokens.cpp`; el layout elige entre ellos, no define colores nuevos.
