# Jessper · Soporte NKI / NKM / NCW / SF2 por carpetas

## 1. Cómo estaba tu app (análisis)

| Capa | Archivo | Qué hace hoy |
|---|---|---|
| UI + lógica | `assets/Jessper/app.js` | `patches[]` con `zonas[] = {sampleId, root, lo, hi, vlo, vhi, loop, ls, le}`. `noteOn()` busca la zona por nota/velocity y llama a `AudioBridge.playSample()`. |
| RAM | `app.js` → `buffers` (Map sampleId → AudioBuffer) | `asegurarPatch()` carga desde IndexedDB; `liberarNoUsados()` descarta lo que no usa la canción. |
| Puente | `audioBridge.js` | Al hacer `buffers.set()` convierte a Int16 → base64 → `AndroidAudio.load()`. |
| Motor | `cpp/engine/AudioEngine.*` (Oboe) | `bank_[id]` de `Sample{float data, channels, frames, srcRate}`; `play(voice, sample, rate, gain, ch, ls, le)`. |
| SF2 | `app.js parseSF2()` | Lee TODO el archivo y copia todo el PCM a IndexedDB al importar. |
| NKI | `app.js importarSF2()` | Mostraba "formato cerrado". |

El parser nuevo **produce exactamente esas zonas** (`root, lo, hi, vlo, vhi, loop, ls, le` + `tune`, `gain`, `env`). El audio se decodifica en C++ y entra al motor con `Engine::loadSampleInt16()`, **sin pasar por JS ni por base64**.

## 2. Arquitectura

```
JS  biblioteca.js ──AndroidLib.pickFolder()──► Kotlin LibraryBridge ── SAF OpenDocumentTree + permiso persistente
                                               │ escaneo recursivo (DocumentsContract): .sf2 .nki .nkm = instrumentos
                                               │                                    .wav .ncw .aif  = pool de muestras (no se listan)
                                               │                                    .nicnt .nkx…    = marca "librería protegida"
                                               └─► C++ jl::indexFile(fd) → JSON (SOLO metadatos)  ──► evento "archivo" → patches lazy
JS  asegurarPatch(p) ──AndroidLib.loadSamples()──► Kotlin ──► C++ decodeSample(fd) ──► Engine::loadSampleInt16(num)
                                                   (sin motor nativo: PCM base64 → AudioBuffer de Web Audio)
```

## 3. Soporte real por versión

| Archivo | Lector | Resultado |
|---|---|---|
| Kontakt 1 / 1.5 (`5E E5 6E B3`, `7F A8 90 12`) | XML (zlib) | zonas, grupos, raíz, rangos, velocity, loops, rutas `@b…F…` decodificadas, envolvente |
| Kontakt 2 – 4.1 (`12 90 A8 7F`) | XML (zlib) | ídem. NKM = un patch por programa |
| **Kontakt 4.2.x** (cabecera 0x110) | **binario exacto** (FastLZ) | zonas, rangos, velocity, raíz, loops, volumen y afinación |
| **Kontakt 5 – 8** (contenedor `hsin`) | **binario exacto** | ídem; NKM con hasta 64 programas |
| **Monolito 5 – 8** (`/\ NI FC MTD /\`) | **binario exacto** | ídem + audio leído de dentro del NKI |
| Encriptado (Native Access) | chunk Authorization / sub-árbol ilegible | estado 🔒 y mensaje; se sigue con el resto |
| Si el lector exacto falla | respaldo | mapeo aproximado (≈) por nombres de muestra |
| NCW | firma `01 A8 9E D6` | DPCM / truncado / mid-side / float → PCM int16 |
| WAV / AIFF / AIFF-C | RIFF / FORM | 8/16/24/32 bits, float, `sowt`, loops `smpl` / `INST+MARK` |
| SF2 | RIFF sfbk | índice perezoso, estéreo enlazado, ADSR, afinación, atenuación |

El lector binario de Kontakt 4.2–8 está **portado a C++ desde ConvertWithMoss** (Jürgen Moßgraber, LGPL-3.0):
contenedor NI, FastLZ, preset chunks, Program/Group/Zone/Loop, lista de archivos, monolitos y Kontakt 4.2.
Probado con los `.nki` (Kontakt 6.7) y `.nkm` (Kontakt 6.8) reales del repositorio de ConvertWithMoss y con un monolito
construido a partir de ellos: zonas, raíces y loops idénticos.

Para tocar en vivo, al importar:
- se **omiten** los grupos *release trigger*, que suenan al soltar la tecla;
- de los grupos *round-robin* se usa solo la **1ª pasada**, para que no se apilen;
- se respetan los grupos **muteados y en solo**.

**Pendiente:**
- No se leen las envolventes ni los filtros de Kontakt 5–8 (ConvertWithMoss trata esa parte aparte). Se usa el release de la capa o el de Ajustes.
- Los scripts KSP no se ejecutan.

**Licencia:** `KontaktNi.cpp/.h` son obra derivada LGPL-3.0 y se compilan como `libjessper_kontakt.so`, aparte y enlazada dinámicamente. Si distribuyes el APK, incluye el aviso y el código de esos dos archivos (`cpp/library/LICENSE-LGPL-3.0.txt`). El resto de Jessper no queda afectado.

## 4. Archivos NUEVOS

| Archivo | Contenido |
|---|---|
| `app/src/main/cpp/library/ByteSource.h` | Lectura aleatoria por fd (pread), ruta o memoria; `SubSource` para monolitos |
| `app/src/main/cpp/library/Instrument.h` + `Json.cpp` | Modelo unificado (SampleRef, Zone, Envelope, Instrument, FileReport) y JSON |
| `app/src/main/cpp/library/AudioDecode.h/.cpp` | WAV, AIFF, NCW, PCM de SF2 → int16 |
| `app/src/main/cpp/library/Sf2Index.h/.cpp` | Indexador SF2 sin leer audio |
| `app/src/main/cpp/library/MiniXml.h/.cpp` | Parser XML tolerante |
| `app/src/main/cpp/library/KontaktReader.h/.cpp` | Detector K1–K8, XML zlib, binario, monolito, encriptado |
| `app/src/main/cpp/library/KontaktNi.h/.cpp` | **Lector exacto Kontakt 4.2–8 + monolitos** (portado de ConvertWithMoss, LGPL-3.0) |
| `app/src/main/cpp/library/LICENSE-LGPL-3.0.txt` | Licencia del módulo anterior |
| `app/src/main/cpp/library/Library.h/.cpp` | `indexFile()`: punto de entrada |
| `app/src/main/cpp/android/library_jni.cpp` | JNI: `nIndexFile`, `nLoadSample`, `nDecodePcm`, `nExtractXml` |
| `app/src/main/java/com/jessper/app/LibraryBridge.kt` | SAF, permisos persistentes, escaneo, caché, resolución de rutas, carga |
| `app/src/main/assets/Jessper/nki.js` | Lector de NKI en JavaScript para PC/navegador (LGPL-3.0) |
| `app/src/main/assets/Jessper/biblioteca.js` | Botones, eventos, patches lazy, panel Biblioteca |
| `tools/jlprobe.cpp` | Prueba en PC con tus NKI: `index`, `xml`, `decode`, `ncw` |
| `tools/make_fixtures.py` | Genera archivos de prueba sintéticos |

## 5. Líneas MODIFICADAS en tus archivos

**`cpp/android/CMakeLists.txt`**: se añaden `library_jni.cpp` y `../library/*.cpp`, el include `../library`, la biblioteca aparte `jessper_kontakt` (KontaktNi.cpp) y se enlazan `z` (zlib del NDK) y `jessper_kontakt`.

**`cpp/android/native_audio.cpp`** (línea 32, tras el `namespace {}`):
```cpp
sl::Engine* jessper_engine() { return g_engine.get(); }
```

**`cpp/engine/AudioEngine.h`**: línea 35 `kMaxSamples = 32768` (antes 8192) · línea 48 nueva `bool loadSampleInt16(...)`.
**`cpp/engine/AudioEngine.cpp`** (línea 58): implementación de `loadSampleInt16` (int16 → float, misma lógica que `loadSample`).

**`MainActivity.kt`**: línea 33 `private lateinit var lib: LibraryBridge` · línea 49 `lib = LibraryBridge(this) { … }` · línea 126 `web.addJavascriptInterface(lib, "AndroidLib")` (antes de `loadUrl`) · línea 141 `lib.shutdown()`.

**`audioBridge.js`**: línea 98 no reenvía buffers `nativo` · líneas 138–143 `buffers.set` marca como cargados los samples que C++ ya cargó · línea 164 Web Audio ignora esos stubs · líneas 173–177 decay→sustain de la zona · línea 301 exporta `numeroDe`.

**`app.js`**: línea 159 suma `z.tune` (cents) · línea 160 aplica `z.gain` (dB) · línea 161 pasa `env`/attack de la zona · línea 167 release de la zona si la capa no tiene uno · línea 418 nuevo mensaje NKI · línea 606 la lista muestra subcarpeta, formato y ≈.

**`index.html`** (línea 217): `<script src="biblioteca.js?v=1" defer></script>` · **`sw.js`**: añade `biblioteca.js`, caché `v14`.

## 6. Uso

1. **+ Carpeta**: abre el **explorador propio de Jessper**. La primera vez pide "Acceso a todos los archivos". Muestra el almacenamiento interno, las tarjetas SD y, en BlueStacks, la **Carpeta compartida de Windows**. Entra a la carpeta de la librería y toca **✓ Usar**: se indexan todos los `.sf2/.nki/.nkm` de sus subcarpetas, y los `.wav` de `Samples/` no aparecen como instrumentos. El botón **"Usar el selector de Android"** abre el selector clásico (SAF).
2. **+ SF2/NKI (automático)**: eliges solo el `.nki`. La primera vez la app pide **"Acceso a todos los archivos"**; desde ahí busca sola las muestras en la carpeta del instrumento: la misma carpeta, `Samples/` o carpetas hermanas si el NKI está en `Instruments/`. No copia nada.
   - Si Android no da la ruta real del archivo (algunos proveedores de nube o emuladores) o niegas el permiso, se usa el modo manual:
2. **+ SF2/NKI**: usa el selector clásico de Android, el mismo de **+ WAV**, que funciona en cualquier Android y en BlueStacks (ahí muestra las carpetas de Windows).
   - Puedes seleccionar el `.nki` y sus WAV/NCW a la vez (mantén pulsado para elegir varios).
   - Si eliges solo el `.nki` y le faltan muestras, primero se buscan en las carpetas que ya autorizaste con **+ Carpeta**. Si no aparecen, la app abre el selector otra vez: entra a `Samples/` y selecciona todos sus archivos.
   - Los archivos se **copian** a la memoria interna de la app (`importados/<nombre>/`), porque ese selector no da permisos permanentes. Para librerías grandes en el celular conviene **+ Carpeta**, que no copia nada.
   - Si el dispositivo no tiene selector de carpetas, **+ Carpeta** cambia sola a este modo.
3. **📚 Biblioteca**: árbol Carpeta → subcarpeta → archivo → presets, con su estado. Desde ahí puedes re-escanear o quitar una carpeta. Tocar un preset lo asigna a la celda seleccionada.
4. Al asignar un patch se decodifica su audio. Al cambiar de canción, `liberarNoUsados()` lo descarga del motor.

## 7. Versión de PC / navegador (Windows, Chrome, Edge, Electron)

`assets/Jessper/nki.js` es el **mismo lector, en JavaScript** (Kontakt 1–8, monolitos, NCW, FastLZ; portado de ConvertWithMoss, LGPL-3.0). Solo se activa si no existe `window.AndroidLib`:
- **+ Carpeta**: si la carpeta trae `.nki`/`.nkm`, se importan con su mapa real y sus muestras (`.wav`, `.ncw` y monolitos). Los WAV de `Samples/` no se importan como instrumentos sueltos. Si no hay NKI, funciona como antes.
- **+ SF2/NKI** con un `.nki`: si sus muestras están fuera, aparece **"Elegir carpeta"**; eliges la carpeta de la librería y listo.
- Las muestras se guardan en IndexedDB como WAV (los NCW se convierten a WAV en estéreo), igual que el resto de tus samples en PC.
- Probado con los mismos archivos que la versión C++: resultados idénticos, más 240 archivos dañados sin colgarse.

## 8. Probar con tus archivos en PC (antes del APK)

```
g++ -std=c++17 -O2 -I app/src/main/cpp/library tools/jlprobe.cpp app/src/main/cpp/library/*.cpp -lz -o jlprobe
./jlprobe index "Mi Piano.nki"            # JSON igual al que recibe la app
./jlprobe xml   "Mi Piano.nki" > p.xml    # XML interno (K1–4.2.1)
./jlprobe decode "Mi Piano.nki" 0 s0.wav  # decodifica la muestra 0
```

## 9. Jessper para Windows (.exe)

Carpeta `desktop/` (Electron): abre la misma app web en una ventana propia. Incluye Web MIDI, audio sin bloqueo y almacenamiento en `%APPDATA%\Jessper`. Los NKI los lee `nki.js`.

- **Compilar en GitHub:** pestaña **Actions → "Compilar Jessper para Windows (.exe)" → Run workflow**. Al terminar, en **Artifacts → Jessper-Windows** vienen dos archivos:
  - `Jessper-Instalador-1.0.0.exe`: instala con acceso directo en el escritorio y en el menú Inicio.
  - `Jessper-Portable-1.0.0.exe`: se abre sin instalar.
- **Probar en tu PC sin GitHub** (requiere Node.js): `cd desktop`, luego `npm install` y `npm start`.
- **Ícono:** `desktop/build/icon.png` (512×512). Cámbialo por el tuyo si quieres.
- **Atajos:** F11 pantalla completa · Ctrl+Shift+I consola, para ver los avisos `[NKI]`.
- **SmartScreen:** el `.exe` no está firmado, así que Windows mostrará "Windows protegió su PC". Toca **Más información → Ejecutar de todas formas**.

## 10. Respaldo: llevar tu programación a otro dispositivo

`assets/Jessper/respaldo.js` agrega en **⚙️ Ajustes** la sección **💾 RESPALDO**:
- **⬇ Guardar programación:** canciones, COMBIs, capas, patches, pads, setlist, ajustes y biblioteca en un archivo `.jessper` de pocos KB.
- **⬇ Guardar todo con sonidos:** lo anterior más todas las muestras guardadas en la app (WAV, SF2, y en PC los NKI importados).
- **⬆ Cargar respaldo:** abre un `.jessper` en cualquier dispositivo (celular, tablet o PC), reemplaza la programación y recarga la app.

No se copian la calibración de latencia ni la licencia, porque son de cada equipo.

Los instrumentos que en Android se escanean desde una **carpeta** (Kontakt/SF2 perezosos) no llevan su audio. En el otro dispositivo, usa **+ Carpeta** con la misma librería: se reconocen por librería, ruta e índice, conservan su id y las COMBIs siguen funcionando.

En Android el respaldo se guarda con el selector del sistema (eliges carpeta y nombre). En PC se descarga como cualquier archivo.
