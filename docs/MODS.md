# API de mods (versión 2)

Referencia para quien escribe un mod. Diseño interno del host: ARCHITECTURE §6.15. La versión actual de la API es `quarry::mods::kModApiVersion` (hoy **2**) y un mod puede leerla en `quarry.apiVersion`.

**Novedades de la v2** (solo adiciones: un mod de la v1 sigue funcionando sin cambios): `quarry.log` y `console.*` (sin permiso), `quarry.copyText` y el permiso `clipboard.write`. Un mod que las usa debe declarar `"apiVersion": 2`.

## Estructura de un mod

```
<carpeta de mods>/mi-mod/
  mod.json
  main.js
  ui/Notas.qml      (solo si aporta paneles)
```

```json
{
  "id": "acme.notas",
  "name": "Notas",
  "version": "1.0.0",
  "apiVersion": 1,
  "main": "main.js",
  "permissions": ["ui.command", "ui.panel"]
}
```

## Versionado

- `apiVersion` es un entero ≥ 1. Si falta, se entiende que es la versión actual.
- Un mod con una `apiVersion` **mayor** que la de Quarry se rechaza al descubrirlo, con el mensaje "This mod needs mod API version N, but this Quarry offers version M. Update Quarry or use an older version of the mod." y aparece en `ModHost::problems()`.
- Un mod con una `apiVersion` menor que `kMinModApiVersion` (versiones que Quarry ya no admite) se rechaza con otro mensaje que sugiere buscar una versión nueva del mod.
- Regla de cambio: toda adición o cambio visible para un mod sube `kModApiVersion` (así un mod que usa algo nuevo puede exigirlo con `apiVersion`); si se deja de admitir una versión anterior, sube además `kMinModApiVersion`.

## Permisos

Cada punto de extensión exige un permiso que el usuario acepta antes de activar el mod. Llamarlo sin permiso lanza un error JS que nombra el permiso (y desactiva el mod si no se captura).

| Permiso | Da acceso a |
|---|---|
| `ui.command` | `registerCommand` |
| `ui.panel` | `registerPanel` (QML: el aviso lo dice con claridad) |
| `ui.menu` | `registerContextAction` |
| `ui.theme` | `registerTheme` |
| `ui.shortcut` | `registerShortcut` |
| `clipboard.write` | `copyText` (v2) |
| `ui.notify`, `query.propose`, `schema.read`, `results.read` | ver ARCHITECTURE §6.15 |

## Puntos de extensión

Todos los identificadores tienen hasta 64 caracteres, y registrar dos veces el mismo `id` reemplaza el anterior. Cada mod puede registrar hasta 64 elementos de cada tipo.

### Comando de la paleta (`ui.command`)

```js
quarry.registerCommand('hola', 'Say hello', function () {
    quarry.notify('Hello!');   // necesita ui.notify
});
```

Solo se ejecuta cuando el usuario lo elige (`ModHost::invokeCommand`).

### Log (sin permiso, v2)

```js
quarry.log('warn', 'Table has no primary key');   // 'info' | 'warn' | 'error'; otro valor cuenta como 'info'
console.log('rows', 3, { a: 1 });                  // también info, warn, error y debug
```

- Cada mod tiene su propio log: máximo 500 líneas (se descartan las más antiguas) y 4096 caracteres por línea (el resto se corta). Varios argumentos se unen con un espacio; los objetos salen como JSON.
- El log sobrevive a la desactivación y a los fallos: cuando el host desactiva un mod (excepción, tiempo agotado, archivo ilegible) escribe el motivo como línea `error`. La app lo muestra en la consola de mods (`ModHost::logs`, señal `logged`).
- No exige permiso: un mod siempre puede escribir en su propio log, y el log no sale de la app.

### Copiar al portapapeles (`clipboard.write`, v2)

```js
quarry.registerCommand('copiar', 'Copy structure', function () {
    quarry.copyText('# Tables\n- users');
});
```

- Igual que `propose`: solo funciona mientras el usuario ejecuta un comando o acción del mod; al cargar el mod lanza un error JS. El texto se corta a 1 MiB.
- El host solo emite `clipboardRequested(modId, text)`; la app decide cómo y cuándo copiar.

### Panel (`ui.panel`)

```js
quarry.registerPanel('notas', 'Notes', 'ui/Notas.qml');
```

```qml
// ui/Notas.qml
import QtQuick
Item { }
```

- La ruta es relativa a la carpeta del mod y termina en `.qml`; `..`, rutas absolutas y unidades se rechazan, y `ModHost::panelSource(modId, panelId)` comprueba además que el archivo real (tras resolver enlaces) siga dentro de la carpeta.
- **Bajo demanda:** registrar un panel no lee ni compila el QML. La app pide la URL con `panelSource` solo cuando el usuario abre el panel; un mod inactivo no tiene URL.
- **Confianza:** el QML de un panel se ejecuta en el motor de la app, sin el aislamiento del JavaScript del mod. Por eso `ui.panel` se describe al usuario como código con el mismo acceso que Quarry.

### Acción de menú contextual (`ui.menu`)

```js
quarry.registerContextAction('copiar', 'Copy name', 'schema', function () {
    quarry.notify('Copied');
});
```

Destinos: `schema` (árbol), `editor` y `results`. Se ejecuta solo cuando el usuario la elige (`ModHost::invokeContextAction`), con el mismo límite de tiempo que un comando.

### Tema (`ui.theme`)

```js
quarry.registerTheme('dusk', 'Dusk', { background: '#101820', text: '#f0f0f0' });
```

Hasta 64 tokens; el nombre empieza por letra (letras y dígitos, máx. 32) y el valor es `#rrggbb`. La app asigna los tokens a su `Theme` y decide qué hacer con los que no conoce; un tema de mod no sustituye la comprobación de contraste de la app.

### Atajo (`ui.shortcut`)

```js
quarry.registerCommand('hola', 'Say hello', function () {});
quarry.registerShortcut('hola', 'Mod+Shift+H');
```

- Enlaza una tecla a un comando **que el mismo mod ya registró** (regístralo antes).
- Formato: hasta tres modificadores (`Mod`, `Alt`, `Shift`) y una tecla (`A–Z`, `0–9`, `F1–F12`). Sin `Mod` ni `Alt` solo se admiten las teclas de función, para que un mod no robe la escritura.
- Los conflictos con atajos de la app o de otros mods los resuelve la app, que decide cuál gana y se lo muestra al usuario.

## Qué ve la app

`ModHost` expone `panels()`, `panelSource()`, `contextActions(target)`, `themes()` y `shortcuts()`, y emite `extensionsChanged()` cuando algo cambia (activar, desactivar, desactivar por fallo). Solo los mods activos contribuyen.
