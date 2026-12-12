# Guía para crear mods de Quarry

Esta guía es autosuficiente: una persona o un agente puede crear un mod leyendo solo este texto. Se imprime con `quarry --docs` y se copia a `AGENTS.md` en la carpeta de configuración. Referencia estricta de la API: `docs/MODS.md`.

## 1. Primeros pasos

```
quarry mod new acme.notas          # crea la plantilla en <config>/mods/acme.notas
quarry mod validate <carpeta>      # manifiesto, permisos y sintaxis (no ejecuta el mod)
quarry mod test <carpeta>          # ejecuta el mod con datos de ejemplo y sus tests
quarry --docs                      # imprime esta guía
```

- `<config>` es `$QUARRY_CONFIG_DIR` o, si no existe, `~/.config/quarry`. Los mods viven en `<config>/mods/<id>/`; `--dir <carpeta>` crea la plantilla en otro sitio.
- `quarry mod new` crea `mod.json`, `main.js` y `tests/main.test.js`, y escribe `AGENTS.md` en `<config>` si no existe (nunca lo sobrescribe; `quarry --docs > AGENTS.md` lo actualiza).
- Códigos de salida: `0` bien, `1` el mod tiene errores o fallan tests, `2` uso incorrecto.
- En Windows, `quarry.com` (junto a `quarry.exe`) imprime en la terminal.

## 2. Estructura de un mod

```
<config>/mods/acme.notas/
  mod.json              manifiesto (obligatorio)
  main.js               código (nombre configurable con "main")
  ui/Notas.qml          solo si aporta paneles
  tests/main.test.js    tests (opcional; los ejecuta `quarry mod test`)
```

El código de un mod es JavaScript (ECMAScript de QJSEngine, sin módulos ni `require`, sin red ni disco). Todo lo que hace pasa por el objeto global `quarry`, y solo con los permisos que el usuario aceptó.

## 3. mod.json

```json
{
  "id": "acme.notas",
  "name": "Notas",
  "version": "1.0.0",
  "description": "Frase corta que verá el usuario al activar el mod.",
  "apiVersion": 2,
  "main": "main.js",
  "permissions": ["ui.command", "ui.notify"]
}
```

- `id`: `[a-z0-9][a-z0-9._-]{0,63}`, único. Usa el mismo nombre para la carpeta.
- `apiVersion`: entero ≥ 1; la versión actual es **2**. Si usas `quarry.log`, `console.*` o `quarry.copyText`, declara 2. Una versión mayor que la de Quarry se rechaza.
- `main`: ruta relativa dentro de la carpeta (máx. 1 MiB). Por defecto `main.js`.
- `permissions`: pide solo lo que usas. Un permiso desconocido invalida el mod.
- Quarry lee el manifiesto sin ejecutar el código. Al activar el mod, el usuario ve la lista de permisos y decide.

## 4. Permisos

| Permiso | Da acceso a |
|---|---|
| `ui.command` | `quarry.registerCommand` |
| `ui.notify` | `quarry.notify` |
| `query.propose` | `quarry.propose` (nunca ejecuta: el usuario revisa el SQL) |
| `schema.read` | `quarry.schema()` (nombres de tablas y columnas, nunca filas) |
| `results.read` | `quarry.results()` (solo mientras el usuario ejecuta un comando del mod) |
| `ui.panel` | `quarry.registerPanel` (QML con los mismos derechos que Quarry) |
| `ui.menu` | `quarry.registerContextAction` |
| `ui.theme` | `quarry.registerTheme` |
| `ui.shortcut` | `quarry.registerShortcut` |
| `clipboard.write` | `quarry.copyText` (solo mientras el usuario ejecuta un comando del mod) |

Llamar a algo sin permiso lanza un error JS que nombra el permiso; si el mod no lo captura, Quarry lo desactiva.

## 5. API (`quarry`)

Los identificadores tienen hasta 64 caracteres; registrar dos veces el mismo `id` reemplaza el anterior; cada mod puede registrar hasta 64 elementos de cada tipo. Cada llamada del mod (activación o un comando) tiene un límite de tiempo de 2 s: pasado ese tiempo el mod se desactiva solo.

```js
quarry.apiVersion                                    // 2

quarry.registerCommand(id, title, fn)                // ui.command; fn se ejecuta cuando el usuario lo elige
quarry.notify(text)                                  // ui.notify
quarry.propose(sql)                                  // query.propose; solo dentro de un comando
quarry.copyText(text)                                // clipboard.write; solo dentro de un comando (≤ 1 MiB)
quarry.schema()                                      // schema.read; ver §6
quarry.results()                                     // results.read; solo dentro de un comando; ver §6
quarry.registerContextAction(id, title, target, fn)  // ui.menu; target: 'schema' | 'editor' | 'results'
quarry.registerShortcut(commandId, 'Mod+Shift+H')    // ui.shortcut; el comando ya debe existir
quarry.registerPanel(id, title, 'ui/Panel.qml')      // ui.panel; ruta relativa a un .qml dentro del mod
quarry.registerTheme(id, name, { token: '#rrggbb' }) // ui.theme; ver §8

quarry.log('warn', 'texto')                          // sin permiso; niveles info | warn | error
console.log(...) console.info(...) console.warn(...) console.error(...) console.debug(...)
```

Reglas que conviene conocer:

- **Nada se ejecuta solo.** Los comandos y las acciones corren cuando una persona los elige. `propose` solo deja SQL en el editor; ningún mod puede ejecutar consultas.
- **Atajos:** hasta tres modificadores (`Mod`, `Alt`, `Shift`) y una tecla (`A–Z`, `0–9`, `F1–F12`). Sin `Mod` ni `Alt` solo se admiten las teclas de función. Los conflictos los resuelve la app.
- **Paneles:** el QML se carga bajo demanda y se ejecuta en el motor de la app (sin el aislamiento del JS del mod); por eso el aviso de `ui.panel` es más fuerte.
- **Log:** cada mod tiene el suyo (500 líneas, 4096 caracteres cada una). Varios argumentos de `console.*` se unen con un espacio y los objetos salen como JSON. Los fallos y las desactivaciones también quedan en el log; la consola de mods de la app lo muestra.
- El objeto `quarry` está congelado: no puedes añadirle propiedades ni alcanzar el resto de la app.

## 6. Datos que recibe un mod

`quarry.schema()` devuelve la estructura, sin filas:

```js
{ tables: [
    { schema: 'main', name: 'users', kind: 'table',          // kind: 'table' | 'view'
      columns: [
        { name: 'id',    type: 'INTEGER', primaryKey: true,  nullable: false },
        { name: 'email', type: 'TEXT',    primaryKey: false, nullable: true }
      ] }
] }
```

`quarry.results()` devuelve el resultado visible, solo mientras el usuario ejecuta un comando del mod:

```js
{ columns: ['id', 'name'], rows: [[1, 'Ada'], [2, 'Grace']], truncated: false }
```

`quarry mod test` usa estos mismos datos de ejemplo (tablas `users`, `orders` y la vista `active_users`; dos filas), y se pueden sustituir con `mod.setSchema(obj)` y `mod.setResults(obj)`.

## 7. Escribir y ejecutar tests

`quarry mod test <carpeta>` hace, en este orden:

1. Activa el mod con **todos** los permisos de su manifiesto y datos de ejemplo.
2. Ejecuta cada comando y cada acción contextual una vez (cada uno sobre un mod recién activado) y comprueba que no lanzan error.
3. Ejecuta cada `tests/*.test.js`. Cada `test()` empieza con el mod recién activado.

En los tests existen estos globales y nada más:

```js
test('nombre', function () { ... });       // un caso
assert(cond, 'mensaje');                   // lanza si cond es falsa
assert.equal(actual, esperado);            // === o igual en JSON
assert.throws(function () { ... });

mod.commands()                             // ids de los comandos registrados
mod.contextActions()                       // ids de las acciones contextuales
mod.invoke('id')                           // como si el usuario lo eligiera; lanza si el mod falla
mod.invokeContextAction('id')
mod.setSchema(obj)  mod.setResults(obj)    // sustituyen los datos de ejemplo
mod.notifications   mod.proposed           // lo que el mod notificó / propuso (arrays de texto)
mod.copied          mod.logs               // lo que copió / escribió en su log ("nivel: texto")
```

Ejemplo (el de la plantilla):

```js
test('hello is a command and notifies', function () {
    mod.invoke('hello');
    assert.equal(mod.notifications, ['Hello from acme.notas']);
});
```

La salida es una línea por comprobación (`ok - ...` / `not ok - ...: motivo`) y un resumen. Cuando algo falla, `quarry mod validate` suele decir por qué: avisa si el código usa una llamada sin pedir su permiso, si pide un permiso que no usa o si necesita `apiVersion` 2.

## 8. Dónde se carga y cómo se prueba a mano

1. Deja la carpeta del mod en `<config>/mods/`.
2. Abre Quarry: al activarlo, el usuario ve los permisos y decide.
3. La **consola de mods** muestra el log y los errores de cada mod; un mod que falla o se cuelga se desactiva solo y deja el motivo en el log.

## 9. Recomendaciones

- Pide los permisos mínimos; los que exponen datos (`results.read`, `ui.panel`) se destacan al usuario.
- Mantén los comandos rápidos (límite de 2 s) y sin bucles infinitos.
- Un mod nuevo debe pasar `quarry mod validate` sin errores y `quarry mod test` en verde antes de compartirse.
