// ================= Jessper · LibraryBridge.kt =================
// Biblioteca de instrumentos: SF2 / NKI / NKM desde carpetas del usuario (Storage Access Framework).
//
//   JS (biblioteca.js)                Kotlin (este archivo)                      C++ (cpp/library)
//   AndroidLib.pickFolder(oct)  ──►  ACTION_OPEN_DOCUMENT_TREE + permiso persistente
//                                    escaneo recursivo (DocumentsContract)  ──►  nIndexFile(fd) → JSON (solo metadatos)
//                                    resuelve rutas de muestras → URIs
//   JessperLib.onEvent(...)     ◄──  eventos "archivo" / "progreso" / "fin"
//   AndroidLib.loadSamples(...) ──►  hilo de carga                          ──►  nLoadSample(fd) → decodifica → motor Oboe
//   JessperLib.onEvent(...)     ◄──  eventos "muestra" / "cargado"
package com.jessper.app

import android.Manifest
import android.content.ActivityNotFoundException
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import android.os.Environment
import android.provider.Settings
import android.database.Cursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.util.Base64
import android.util.Log
import android.webkit.JavascriptInterface
import android.webkit.WebView
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.security.MessageDigest
import java.util.concurrent.Executors

class LibraryBridge(private val act: ComponentActivity, private val webProvider: () -> WebView?) {

    companion object {
        private const val TAG = "JessperLib"
        private val INSTRUMENTOS = setOf("sf2", "nki", "nkm")
        private val AUDIO = setOf("wav", "ncw", "aif", "aiff")
        private val PROTECCION = setOf("nicnt", "nkx", "nkc", "nkr")
        private const val PROFUNDIDAD_MAX = 16
        private const val PREFIJO_RUTA = "path:"
        val disponible: Boolean = try { System.loadLibrary("stageloop_native"); true } catch (t: Throwable) { Log.e(TAG, "sin libreria nativa", t); false }
    }

    private val escaner = Executors.newSingleThreadExecutor()   // escaneos de carpetas (lentos)
    private val cargador = Executors.newSingleThreadExecutor()  // carga de muestras al activar un patch
    private val cache = File(act.filesDir, "libcache").apply { mkdirs() }
    private val prefs = act.getSharedPreferences("biblioteca", 0)
    @Volatile private var octava = 1
    // Inventario de cada carpeta autorizada (tree URI → archivos), para resolver NKI abiertos sueltos
    private val inventarios = java.util.concurrent.ConcurrentHashMap<String, Inventario>()
    // Importación por archivos ("+ SF2/NKI"): usa el selector clásico (ACTION_GET_CONTENT, el mismo de "+ WAV"),
    // que funciona en todos los Android y emuladores (BlueStacks muestra ahí las carpetas de Windows).
    // Esos permisos son temporales, así que los archivos se COPIAN a la memoria privada de la app.
    private class Importacion(val dir: File, val raiz: String)
    @Volatile private var esperandoMuestras: Importacion? = null
    // .nki elegidos mientras se pide el permiso de archivos (se reintentan al volver)
    @Volatile private var pendienteRuta: List<Uri>? = null
    private val inventariosRuta = java.util.concurrent.ConcurrentHashMap<String, Inventario>()

    private val permisoLegacy = act.registerForActivityResult(ActivityResultContracts.RequestPermission()) { ok -> reintentarRuta(ok) }
    private val permisoTotal = act.registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { reintentarRuta(tienePermisoArchivos()) }

    private val selectorCarpeta = act.registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri ->
        if (uri == null) { evento(JSONObject().put("tipo", "cancelado")); return@registerForActivityResult }
        tomarPermiso(uri)
        escaner.execute { escanear(uri) }
    }
    // Respaldo (.jessper): el usuario elige dónde guardarlo y JS lo envía por partes
    @Volatile private var salidaRespaldo: java.io.OutputStream? = null
    private val selectorGuardar = act.registerForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        var ok = false
        if (uri != null) try { salidaRespaldo = act.contentResolver.openOutputStream(uri, "w"); ok = salidaRespaldo != null }
        catch (e: Exception) { Log.e(TAG, "respaldo", e) }
        js("window.JessperRespaldo&&JessperRespaldo.onGuardar($ok)")
    }
    private val selectorArchivos = act.registerForActivityResult(ActivityResultContracts.GetMultipleContents()) { uris ->
        if (uris.isEmpty()) { evento(JSONObject().put("tipo", "cancelado")); return@registerForActivityResult }
        escaner.execute { importarArchivos(uris) }
    }
    private val selectorMuestras = act.registerForActivityResult(ActivityResultContracts.GetMultipleContents()) { uris ->
        val imp = esperandoMuestras ?: return@registerForActivityResult
        esperandoMuestras = null
        escaner.execute { completarImportacion(imp, uris) }
    }

    // ------------------------------------------------------------------------------------------
    // API para JS (window.AndroidLib.*)
    // ------------------------------------------------------------------------------------------
    @JavascriptInterface fun pickFolder(oct: Int) {
        octava = oct
        act.runOnUiThread {
            try { selectorCarpeta.launch(null) }
            catch (e: android.content.ActivityNotFoundException) {       // sin selector de carpetas (algunos emuladores)
                evento(JSONObject().put("tipo", "aviso").put("ms", 8000)
                    .put("msg", "Este Android no permite elegir carpetas: selecciona el .nki/.sf2 y sus muestras"))
                selectorArchivos.launch("*/*")
            }
        }
    }
    @JavascriptInterface fun saveBegin(nombre: String) { act.runOnUiThread { selectorGuardar.launch(nombre) } }
    @JavascriptInterface fun saveChunk(b64: String): Boolean = try {
        val s = salidaRespaldo
        s?.write(Base64.decode(b64, Base64.DEFAULT))
        s != null
    } catch (e: Exception) { Log.e(TAG, "saveChunk", e); false }
    @JavascriptInterface fun saveEnd(): Boolean = try {
        salidaRespaldo?.flush(); salidaRespaldo?.close(); salidaRespaldo = null; true
    } catch (e: Exception) { salidaRespaldo = null; false }

    @JavascriptInterface fun pickFile(oct: Int) { octava = oct; act.runOnUiThread { selectorArchivos.launch("*/*") } }

    // Respaldo: un <input type=file> de la página ya entregó el archivo (File de JS) → llega en base64.
    @JavascriptInterface fun importBytes(nombre: String, b64: String, oct: Int) {
        octava = oct
        escaner.execute {
            try {
                val bytes = Base64.decode(b64, Base64.DEFAULT)
                val raiz = nombre.substringBeforeLast('.')
                val imp = Importacion(File(act.filesDir, "importados/" + limpio(raiz)).apply { mkdirs() }, raiz)
                File(imp.dir, limpio(nombre)).writeBytes(bytes)
                evento(JSONObject().put("tipo", "inicio").put("raiz", raiz).put("treeUri", ""))
                procesarImportacion(imp)
            } catch (e: Exception) {
                Log.e(TAG, "importBytes", e)
                evento(JSONObject().put("tipo", "error").put("msg", "No se pudo leer $nombre: ${e.message}"))
            }
        }
    }
    @JavascriptInterface fun rescan(treeUri: String, oct: Int) {
        octava = oct
        escaner.execute { if (treeUri.startsWith(PREFIJO_RUTA)) escanearRuta(File(treeUri.removePrefix(PREFIJO_RUTA))) else escanear(Uri.parse(treeUri)) }
    }

    // ---- Explorador propio (funciona en emuladores como BlueStacks, donde el selector de Android no ve Windows)
    @JavascriptInterface fun hasFileAccess(): Boolean = tienePermisoArchivos()
    @JavascriptInterface fun requestFileAccess() { pedirPermisoArchivos() }

    // path vacío = accesos directos (almacenamiento interno, tarjetas SD, carpeta compartida de BlueStacks)
    @JavascriptInterface fun listDir(path: String): String {
        val o = JSONObject()
        try {
            if (path.isEmpty()) {
                val raices = JSONArray()
                val vistos = HashSet<String>()
                fun add(f: File, etiqueta: String) {
                    if (f.isDirectory && f.canRead() && vistos.add(f.canonicalPath)) raices.put(JSONObject().put("nombre", etiqueta).put("ruta", f.absolutePath))
                }
                val interno = Environment.getExternalStorageDirectory()
                for (c in listOf("windows/BstSharedFolder", "Windows/BstSharedFolder", "bstfolder/BstSharedFolder", "windows"))
                    add(File(interno, c), "💻 Carpeta compartida de Windows (BlueStacks)")
                add(File("/mnt/windows/BstSharedFolder"), "💻 Carpeta compartida de Windows (BlueStacks)")
                add(interno, "📱 Almacenamiento interno")
                File("/storage").listFiles()?.filter { it.isDirectory && it.name != "emulated" && it.name != "self" }?.forEach { add(it, "💾 Tarjeta " + it.name) }
                for (c in listOf("Download", "Music", "Documents")) add(File(interno, c), "📁 $c")
                return o.put("ok", true).put("ruta", "").put("raices", raices).toString()
            }
            val dir = File(path)
            val hijos = dir.listFiles() ?: return o.put("ok", false).put("err", "No se puede abrir (¿falta el permiso de archivos?)").toString()
            val dirs = JSONArray()
            var nInstr = 0
            for (f in hijos.sortedBy { it.name.lowercase() }) {
                if (f.name.startsWith(".")) continue
                if (f.isDirectory) dirs.put(f.name)
                else if (f.name.substringAfterLast('.', "").lowercase() in INSTRUMENTOS) nInstr++
            }
            o.put("ok", true).put("ruta", dir.absolutePath).put("nombre", dir.name).put("padre", dir.parent ?: "")
                .put("dirs", dirs).put("instrumentos", nInstr)
        } catch (e: Exception) { o.put("ok", false).put("err", e.message ?: "error") }
        return o.toString()
    }

    @JavascriptInterface fun scanPath(path: String, oct: Int) {
        octava = oct
        val rutas = prefs.getStringSet("rutas", emptySet())!!.toMutableSet().apply { add(path) }
        prefs.edit().putStringSet("rutas", rutas).apply()
        escaner.execute { escanearRuta(File(path)) }
    }

    @JavascriptInterface fun folders(): String {
        val a = JSONArray()
        for (p in act.contentResolver.persistedUriPermissions) {
            if (!p.isReadPermission || !DocumentsContract.isTreeUri(p.uri)) continue
            a.put(JSONObject().put("uri", p.uri.toString()).put("nombre", nombreRaiz(p.uri)))
        }
        for (r in prefs.getStringSet("rutas", emptySet())!!) a.put(JSONObject().put("uri", PREFIJO_RUTA + r).put("nombre", File(r).name))
        return a.toString()
    }

    @JavascriptInterface fun forget(uri: String) {
        if (uri.startsWith(PREFIJO_RUTA)) {
            val rutas = prefs.getStringSet("rutas", emptySet())!!.toMutableSet().apply { remove(uri.removePrefix(PREFIJO_RUTA)) }
            prefs.edit().putStringSet("rutas", rutas).apply()
            return
        }
        try { act.contentResolver.releasePersistableUriPermission(Uri.parse(uri), Intent.FLAG_GRANT_READ_URI_PERMISSION) }
        catch (e: Exception) { Log.w(TAG, "forget: ${e.message}") }
    }

    // json = [{id, num, uri, codec, off, offR, frames, rate, len}] · wantPcm = true si no hay motor nativo
    @JavascriptInterface fun loadSamples(json: String, req: Int, wantPcm: Boolean) {
        cargador.execute { cargar(JSONArray(json), req, wantPcm) }
    }

    @JavascriptInterface fun dumpXml(uri: String) {
        escaner.execute {
            val xml = conFd(Uri.parse(uri)) { fd -> nExtractXml(fd) } ?: "ERROR: no se pudo abrir"
            evento(JSONObject().put("tipo", "xml").put("uri", uri).put("xml", xml))
        }
    }

    // ------------------------------------------------------------------------------------------
    // Escaneo recursivo
    // ------------------------------------------------------------------------------------------
    private data class Doc(val uri: Uri, val rel: String, val nombre: String, val ext: String, val tam: Long, val mod: Long) {
        val dir: String get() = rel.substringBeforeLast('/', "")
    }

    private class Inventario {
        val instrumentos = ArrayList<Doc>()
        val audio = ArrayList<Doc>()
        val porNombre = HashMap<String, MutableList<Doc>>()   // "piano_c3.wav" → docs
        val porRaiz = HashMap<String, MutableList<Doc>>()     // "piano_c3" → docs (.wav ⇄ .ncw)
        val raicesProtegidas = HashSet<String>()              // primer componente de ruta con .nicnt/.nkx…
    }

    // Igual que escanear(), pero con rutas del almacenamiento (explorador propio / BlueStacks)
    private fun escanearRuta(raizDir: File) {
        val raiz = raizDir.name.ifEmpty { "Almacenamiento" }
        val id = PREFIJO_RUTA + raizDir.absolutePath
        try {
            evento(JSONObject().put("tipo", "inicio").put("raiz", raiz).put("treeUri", id))
            inventariosRuta.remove(raizDir.absolutePath)
            val inv = inventariarRuta(raizDir)
            val total = inv.instrumentos.size
            var ok = 0; var aprox = 0; var enc = 0; var malos = 0
            inv.instrumentos.forEachIndexed { i, d ->
                evento(JSONObject().put("tipo", "progreso").put("hechos", i).put("total", total).put("archivo", d.rel))
                val rep = indexar(d, inv)
                when (rep.optString("status")) { "ok", "parcial" -> ok++; "aproximado" -> aprox++; "encriptado" -> enc++; else -> malos++ }
                evento(JSONObject().put("tipo", "archivo").put("raiz", raiz).put("treeUri", id)
                    .put("rel", d.rel).put("uri", d.uri.toString()).put("nombre", d.nombre).put("rep", rep))
            }
            if (total == 0) evento(JSONObject().put("tipo", "aviso").put("ms", 8000).put("msg", "No hay .nki, .nkm ni .sf2 en $raiz ni en sus subcarpetas"))
            evento(JSONObject().put("tipo", "fin").put("raiz", raiz).put("treeUri", id).put("total", total)
                .put("ok", ok).put("aprox", aprox).put("enc", enc).put("err", malos).put("audioSuelto", inv.audio.size))
        } catch (e: Exception) {
            Log.e(TAG, "escanearRuta", e)
            evento(JSONObject().put("tipo", "error").put("msg", "No se pudo leer la carpeta: ${e.message}"))
        }
    }

    private fun escanear(tree: Uri) {
        val raiz = nombreRaiz(tree)
        try {
            evento(JSONObject().put("tipo", "inicio").put("raiz", raiz).put("treeUri", tree.toString()))
            val inv = inventariar(tree)
            inventarios[tree.toString()] = inv
            val total = inv.instrumentos.size
            var ok = 0; var aprox = 0; var enc = 0; var malos = 0
            inv.instrumentos.forEachIndexed { i, d ->
                evento(JSONObject().put("tipo", "progreso").put("hechos", i).put("total", total).put("archivo", d.rel))
                val rep = indexar(d, inv)
                when (rep.optString("status")) {
                    "ok", "parcial" -> ok++
                    "aproximado" -> aprox++
                    "encriptado" -> enc++
                    else -> malos++
                }
                evento(JSONObject().put("tipo", "archivo").put("raiz", raiz).put("treeUri", tree.toString())
                    .put("rel", d.rel).put("uri", d.uri.toString()).put("nombre", d.nombre).put("rep", rep))
            }
            evento(JSONObject().put("tipo", "fin").put("raiz", raiz).put("treeUri", tree.toString()).put("total", total)
                .put("ok", ok).put("aprox", aprox).put("enc", enc).put("err", malos).put("audioSuelto", inv.audio.size))
        } catch (e: Exception) {
            Log.e(TAG, "escaneo", e)
            evento(JSONObject().put("tipo", "error").put("msg", "No se pudo leer la carpeta: ${e.message}"))
        }
    }

    private fun inventariar(tree: Uri): Inventario {
        val inv = Inventario()
        val cr = act.contentResolver
        val pila = ArrayDeque<Triple<String, String, Int>>()            // docId, rutaRelativa, profundidad
        pila.add(Triple(DocumentsContract.getTreeDocumentId(tree), "", 0))
        val cols = arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
            Document.COLUMN_SIZE, Document.COLUMN_LAST_MODIFIED)
        while (pila.isNotEmpty()) {
            val (id, rel, prof) = pila.removeLast()
            val hijos = DocumentsContract.buildChildDocumentsUriUsingTree(tree, id)
            cr.query(hijos, cols, null, null, null)?.use { c: Cursor ->
                while (c.moveToNext()) {
                    val docId = c.getString(0) ?: continue
                    val nombre = c.getString(1) ?: continue
                    val mime = c.getString(2) ?: ""
                    val r = if (rel.isEmpty()) nombre else "$rel/$nombre"
                    if (mime == Document.MIME_TYPE_DIR) {
                        if (prof < PROFUNDIDAD_MAX && !nombre.startsWith(".") && nombre != "__MACOSX") pila.add(Triple(docId, r, prof + 1))
                        continue
                    }
                    if (nombre.startsWith("._")) continue                  // basura de macOS
                    val ext = nombre.substringAfterLast('.', "").lowercase()
                    val d = Doc(DocumentsContract.buildDocumentUriUsingTree(tree, docId), r, nombre, ext,
                        if (c.isNull(3)) 0 else c.getLong(3), if (c.isNull(4)) 0 else c.getLong(4))
                    when (ext) {
                        in INSTRUMENTOS -> inv.instrumentos.add(d)
                        in AUDIO -> {
                            inv.audio.add(d)
                            inv.porNombre.getOrPut(nombre.lowercase()) { ArrayList() }.add(d)
                            inv.porRaiz.getOrPut(nombre.substringBeforeLast('.').lowercase()) { ArrayList() }.add(d)
                        }
                        in PROTECCION -> inv.raicesProtegidas.add(r.substringBefore('/', ""))
                    }
                }
            }
        }
        inv.instrumentos.sortBy { it.rel.lowercase() }
        return inv
    }

    // "+ SF2/NKI": si se eligió solo el instrumento y Android da su ruta real, se leen sus muestras
    // directamente de la carpeta (automático). Si no, se copian a la app y se piden las muestras.
    private fun importarArchivos(uris: List<Uri>) {
        val nombres = uris.map { nombreDoc(it) }
        val instr = uris.indices.filter { nombres[it].substringAfterLast('.', "").lowercase() in INSTRUMENTOS }
        val conAudio = nombres.any { it.substringAfterLast('.', "").lowercase() in AUDIO }
        if (instr.isNotEmpty() && !conAudio) {
            val rutas = instr.map { rutaReal(uris[it]) }
            if (rutas.all { it != null }) {
                if (!tienePermisoArchivos()) {
                    pendienteRuta = uris
                    evento(JSONObject().put("tipo", "aviso").put("ms", 0)
                        .put("msg", "Para cargar las muestras solas, activa \"Acceso a todos los archivos\" para Jessper (solo esta vez)"))
                    pedirPermisoArchivos()
                    return
                }
                if (rutas.all { it!!.canRead() }) { importarDesdeRutas(rutas.filterNotNull()); return }
            }
        }
        importarCopiando(uris, nombres)
    }

    // Copia los archivos elegidos a filesDir/importados/<nombre>/ y los indexa como una carpeta más.
    private fun importarCopiando(uris: List<Uri>, nombres: List<String>) {
        val primero = nombres.firstOrNull { it.substringAfterLast('.', "").lowercase() in INSTRUMENTOS }
        if (primero == null) {
            evento(JSONObject().put("tipo", "error").put("msg", "Selecciona al menos un .nki, .nkm o .sf2 (y si quieres, sus WAV/NCW a la vez)"))
            return
        }
        val raiz = primero.substringBeforeLast('.')
        val imp = Importacion(File(act.filesDir, "importados/" + limpio(raiz)).apply { mkdirs() }, raiz)
        evento(JSONObject().put("tipo", "inicio").put("raiz", raiz).put("treeUri", ""))
        copiar(uris, nombres, imp)
        procesarImportacion(imp)
    }

    private fun limpio(n: String) = n.replace(Regex("[\\\\/:*?\"<>|]"), "_")

    private fun procesarImportacion(imp: Importacion) {
        val (resultados, faltan) = indexarImportacion(imp)
        // Kontakt 5–8 con preset comprimido: no expone los nombres de sus muestras → se le piden todas
        val sinMapa = resultados.filter { (d, r) -> d.ext != "sf2" && r.optString("status") == "no_soportado" }
        val hayAudio = imp.dir.listFiles()?.any { it.name.substringAfterLast('.', "").lowercase() in AUDIO } == true
        if (faltan > 0 || (sinMapa.isNotEmpty() && !hayAudio)) {     // le faltan muestras: se las pide al usuario
            esperandoMuestras = imp
            val msg = if (faltan > 0) "Faltan $faltan muestra(s). Entra a la carpeta Samples y selecciona TODOS sus archivos (mantén pulsado para elegir varios)"
                      else "${sinMapa.first().first.nombre} guarda sus muestras aparte. Entra a su carpeta Samples y selecciona TODAS sus muestras (mantén pulsado para elegir varios)"
            evento(JSONObject().put("tipo", "aviso").put("ms", 0).put("msg", msg))
            act.runOnUiThread { selectorMuestras.launch("*/*") }
            return
        }
        emitir(imp.raiz, resultados)
    }

    private fun completarImportacion(imp: Importacion, uris: List<Uri>) {
        if (uris.isNotEmpty()) {
            evento(JSONObject().put("tipo", "aviso").put("msg", "Copiando ${uris.size} muestra(s)…").put("ms", 0))
            copiar(uris, uris.map { nombreDoc(it) }, imp)
        }
        val (resultados, faltan) = indexarImportacion(imp)
        if (faltan > 0) evento(JSONObject().put("tipo", "aviso").put("ms", 9000)
            .put("msg", "Aún faltan $faltan muestra(s): vuelve a abrir el .nki y selecciona las que faltan"))
        emitir(imp.raiz, resultados)
    }

    private fun copiar(uris: List<Uri>, nombres: List<String>, imp: Importacion) {
        uris.forEachIndexed { i, u ->
            val destino = File(imp.dir, limpio(nombres[i]))
            evento(JSONObject().put("tipo", "progreso").put("hechos", i).put("total", uris.size).put("archivo", "Copiando " + nombres[i]))
            try {
                act.contentResolver.openInputStream(u)?.use { ent -> destino.outputStream().use { sal -> ent.copyTo(sal, 1 shl 16) } }
            } catch (e: Exception) { Log.w(TAG, "copiar ${nombres[i]}: ${e.message}") }
        }
    }

    // Indexa todos los instrumentos copiados; las muestras se buscan entre lo copiado y en las carpetas autorizadas.
    private fun indexarImportacion(imp: Importacion): Pair<List<Pair<Doc, JSONObject>>, Int> {
        val inv = Inventario()
        imp.dir.listFiles()?.sortedBy { it.name.lowercase() }?.forEach { f ->
            val ext = f.name.substringAfterLast('.', "").lowercase()
            val d = Doc(Uri.fromFile(f), f.name, f.name, ext, f.length(), f.lastModified())
            when (ext) {
                in INSTRUMENTOS -> inv.instrumentos.add(d)
                in AUDIO -> {
                    inv.audio.add(d)
                    inv.porNombre.getOrPut(f.name.lowercase()) { ArrayList() }.add(d)
                    inv.porRaiz.getOrPut(f.name.substringBeforeLast('.').lowercase()) { ArrayList() }.add(d)
                }
                in PROTECCION -> inv.raicesProtegidas.add("")       // .nkx/.nkc/.nicnt: librería de Native Access
            }
        }
        var extras: List<Inventario>? = null
        var faltan = 0
        val res = inv.instrumentos.map { d ->
            val rep = indexarNativo(d, inv)
            var f = resolverMuestras(rep, d, listOf(inv))
            if (f > 0) f = resolverMuestras(rep, d, extras ?: inventariosAutorizados().also { extras = it })
            faltan += f
            d to rep
        }
        return res to faltan
    }

    private fun emitir(raiz: String, lista: List<Pair<Doc, JSONObject>>) {
        var aprox = 0; var enc = 0; var err = 0
        for ((d, rep) in lista) {
            when (rep.optString("status")) { "aproximado" -> aprox++; "encriptado" -> enc++; "error", "no_soportado" -> err++ }
            evento(JSONObject().put("tipo", "archivo").put("raiz", raiz).put("treeUri", "")
                .put("rel", d.nombre).put("uri", d.uri.toString()).put("nombre", d.nombre).put("rep", rep))
        }
        evento(JSONObject().put("tipo", "fin").put("raiz", raiz).put("treeUri", "").put("total", lista.size)
            .put("ok", lista.size - aprox - enc - err).put("aprox", aprox).put("enc", enc).put("err", err).put("audioSuelto", 0))
    }

    // ------------------------------------------------------------------------------------------
    // Modo automático: ruta real del .nki + lectura directa de su carpeta (permiso de archivos)
    // ------------------------------------------------------------------------------------------
    private fun tienePermisoArchivos(): Boolean =
        if (Build.VERSION.SDK_INT >= 30) Environment.isExternalStorageManager()
        else act.checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE) == PackageManager.PERMISSION_GRANTED

    private fun pedirPermisoArchivos() {
        act.runOnUiThread {
            if (Build.VERSION.SDK_INT >= 30) {
                try { permisoTotal.launch(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.parse("package:" + act.packageName))) }
                catch (e: ActivityNotFoundException) {
                    try { permisoTotal.launch(Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION)) }
                    catch (e2: ActivityNotFoundException) { reintentarRuta(false) }
                }
            } else permisoLegacy.launch(Manifest.permission.READ_EXTERNAL_STORAGE)
        }
    }

    private fun reintentarRuta(concedido: Boolean) {
        evento(JSONObject().put("tipo", "permiso").put("ok", concedido))
        val uris = pendienteRuta ?: return
        pendienteRuta = null
        escaner.execute {
            if (concedido) importarArchivos(uris)
            else {
                evento(JSONObject().put("tipo", "aviso").put("ms", 8000).put("msg", "Sin permiso de archivos: se te pedirán las muestras a mano"))
                importarCopiando(uris, uris.map { nombreDoc(it) })
            }
        }
    }

    // content:// → /storage/... cuando el proveedor lo permite (almacenamiento interno, SD, "raw:", columna _data)
    private fun rutaReal(uri: Uri): File? {
        if (uri.scheme == "file") return uri.path?.let { File(it) }
        try {
            if (DocumentsContract.isDocumentUri(act, uri)) {
                val id = DocumentsContract.getDocumentId(uri)
                if (id.startsWith("raw:")) return File(id.removePrefix("raw:"))
                if (uri.authority == "com.android.externalstorage.documents") {
                    val vol = id.substringBefore(':')
                    val rel = id.substringAfter(':', "")
                    val base = if (vol.equals("primary", ignoreCase = true)) Environment.getExternalStorageDirectory() else File("/storage/$vol")
                    return File(base, rel)
                }
            }
        } catch (e: Exception) { Log.w(TAG, "rutaReal: ${e.message}") }
        try {
            act.contentResolver.query(uri, arrayOf("_data"), null, null, null)?.use { c ->
                val i = c.getColumnIndex("_data")
                if (i >= 0 && c.moveToFirst()) c.getString(i)?.let { if (it.startsWith("/")) return File(it) }
            }
        } catch (e: Exception) { Log.w(TAG, "_data: ${e.message}") }
        return null
    }

    // Recorre una carpeta del almacenamiento con java.io.File (rápido) y arma el inventario.
    private fun inventariarRuta(raiz: File): Inventario = inventariosRuta.getOrPut(raiz.absolutePath) {
        val inv = Inventario()
        val pila = ArrayDeque<Pair<File, Int>>()
        pila.add(raiz to 0)
        var vistos = 0
        while (pila.isNotEmpty() && vistos < 40000) {
            val (dir, prof) = pila.removeLast()
            val hijos = dir.listFiles() ?: continue
            for (f in hijos) {
                vistos++
                if (f.name.startsWith(".") || f.name == "__MACOSX") continue
                if (f.isDirectory) { if (prof < PROFUNDIDAD_MAX) pila.add(f to prof + 1); continue }
                val rel = f.absolutePath.removePrefix(raiz.absolutePath).trimStart('/')
                val ext = f.name.substringAfterLast('.', "").lowercase()
                val d = Doc(Uri.fromFile(f), rel, f.name, ext, f.length(), f.lastModified())
                when (ext) {
                    in INSTRUMENTOS -> inv.instrumentos.add(d)
                    in AUDIO -> {
                        inv.audio.add(d)
                        inv.porNombre.getOrPut(f.name.lowercase()) { ArrayList() }.add(d)
                        inv.porRaiz.getOrPut(f.name.substringBeforeLast('.').lowercase()) { ArrayList() }.add(d)
                    }
                    in PROTECCION -> inv.raicesProtegidas.add(rel.substringBefore('/', ""))
                }
            }
        }
        inv
    }

    private fun docEn(raiz: File, f: File) = Doc(Uri.fromFile(f), f.absolutePath.removePrefix(raiz.absolutePath).trimStart('/'),
        f.name, f.name.substringAfterLast('.', "").lowercase(), f.length(), f.lastModified())

    // Raíz de la librería: la carpeta del .nki, o su padre si el .nki está en "Instruments"/"Instrumentos"
    private fun importarDesdeRutas(archivos: List<File>) {
        val res = ArrayList<Pair<Doc, JSONObject>>()
        var nombreRaiz = ""
        for (f in archivos) {
            val dir = f.parentFile ?: continue
            var raiz = if (dir.name.lowercase().startsWith("instrument") && dir.parentFile?.canRead() == true) dir.parentFile!! else dir
            evento(JSONObject().put("tipo", "inicio").put("raiz", raiz.name).put("treeUri", ""))
            evento(JSONObject().put("tipo", "aviso").put("ms", 0).put("msg", "Buscando las muestras de ${f.name}…"))
            inventariosRuta.clear()                          // siempre fresco: el usuario pudo añadir muestras
            var d = docEn(raiz, f)
            var rep = indexar(d, inventariarRuta(raiz))
            val arriba = raiz.parentFile
            // ¿Muestras en una carpeta hermana? Se sube un nivel (nunca hasta la raíz del almacenamiento)
            if (rep.optInt("faltan") > 0 && arriba != null && arriba.canRead() && arriba.absolutePath.count { it == '/' } >= 4) {
                raiz = arriba
                d = docEn(raiz, f)
                rep = indexar(d, inventariarRuta(raiz))
            }
            nombreRaiz = raiz.name
            res.add(d to rep)
        }
        if (res.isEmpty()) { evento(JSONObject().put("tipo", "error").put("msg", "No se pudo leer el archivo")); return }
        emitir(nombreRaiz, res)
    }

    // Inventarios de todas las carpetas con permiso persistente (se construyen una vez por sesión)
    private fun inventariosAutorizados(): List<Inventario> =
        act.contentResolver.persistedUriPermissions
            .filter { it.isReadPermission && DocumentsContract.isTreeUri(it.uri) }
            .mapNotNull { p ->
                try { inventarios.getOrPut(p.uri.toString()) { inventariar(p.uri) } }
                catch (e: Exception) { Log.w(TAG, "carpeta inaccesible ${p.uri}: ${e.message}"); null }
            }

    private fun indexar(d: Doc, inv: Inventario): JSONObject {
        val rep = indexarNativo(d, inv)
        resolverMuestras(rep, d, listOf(inv))
        return rep
    }

    // Llama al parser C++ (con caché por URI+tamaño+fecha). Devuelve el JSON sin URIs de muestras.
    private fun indexarNativo(d: Doc, inv: Inventario): JSONObject {
        val protegida = inv.raicesProtegidas.contains("") || inv.raicesProtegidas.contains(d.rel.substringBefore('/', ""))
        val hermanos = inv.audio.filter { it.dir == d.dir || it.dir.startsWith(if (d.dir.isEmpty()) "Samples" else d.dir + "/Samples") }
            .joinToString("\n") { if (d.dir.isEmpty()) it.rel else it.rel.removePrefix(d.dir + "/") }
        val nInst = inv.instrumentos.count { it.dir == d.dir }.coerceAtLeast(1)
        val clave = sha1("${d.uri}|${d.tam}|${d.mod}|$protegida|$nInst|$octava|${hermanos.hashCode()}")
        val archivoCache = File(cache, "$clave.json")
        val texto = if (d.tam > 0 && archivoCache.exists()) archivoCache.readText()
        else (conFd(d.uri) { fd -> nIndexFile(fd, d.ext, d.nombre, protegida, nInst, hermanos, octava) }
            ?: """{"format":"${d.ext}","version":"","status":"error","message":"No se pudo abrir el archivo","samples":[],"instruments":[]}""")
            .also { if (d.tam > 0) archivoCache.writeText(it) }
        return JSONObject(texto).also { it.put("message0", it.optString("message")).put("status0", it.optString("status")) }
    }

    // Pone "uri" a cada muestra que encuentre en los inventarios dados. Devuelve cuántas siguen faltando
    // y actualiza status/message. Se puede llamar varias veces con más carpetas.
    private fun resolverMuestras(rep: JSONObject, d: Doc, invs: List<Inventario>): Int {
        val muestras = rep.optJSONArray("samples") ?: JSONArray()
        var faltan = 0
        for (i in 0 until muestras.length()) {
            val s = muestras.getJSONObject(i)
            if (s.has("uri")) continue
            val interna = s.optInt("codec") == 3 || s.optLong("len") > 0        // SF2 o monolito: dentro del mismo archivo
            val u = if (interna) d.uri else invs.firstNotNullOfOrNull { resolver(s.optString("path"), d.dir, it) }
            if (u == null) faltan++ else s.put("uri", u.toString())
        }
        val st0 = rep.optString("status0"); val msg0 = rep.optString("message0")
        if (faltan > 0) {
            rep.put("faltan", faltan)
            rep.put("status", if (st0 == "ok") "parcial" else st0)
            rep.put("message", "$msg0 · faltan $faltan muestra(s): importa la carpeta completa de la librería")
        } else {
            rep.remove("faltan"); rep.put("status", st0); rep.put("message", msg0)
        }
        return faltan
    }

    // "..\\Samples\\Piano C3.wav" → URI del documento. Prioriza el archivo más cercano a la carpeta del NKI.
    private fun resolver(ruta: String, dirInstr: String, inv: Inventario): Uri? {
        if (ruta.isEmpty()) return null
        val base = ruta.substringAfterLast('/').substringAfterLast('\\').substringAfterLast(':').lowercase()
        var cands: List<Doc> = inv.porNombre[base] ?: inv.porRaiz[base.substringBeforeLast('.')] ?: emptyList()
        if (cands.isEmpty()) {
            val l = ruta.lowercase()                                    // rutas con prefijos codificados de Kontakt
            cands = inv.audio.filter { l.endsWith(it.nombre.lowercase()) }
        }
        if (cands.isEmpty()) return null
        return cands.maxByOrNull { prefijoComun(it.dir, dirInstr) }?.uri
    }

    private fun prefijoComun(a: String, b: String): Int {
        val x = a.split('/'); val y = b.split('/')
        var n = 0
        while (n < x.size && n < y.size && x[n] == y[n]) n++
        return n
    }

    // ------------------------------------------------------------------------------------------
    // Carga perezosa (solo cuando el usuario activa el patch)
    // ------------------------------------------------------------------------------------------
    private fun cargar(lista: JSONArray, req: Int, wantPcm: Boolean) {
        for (i in 0 until lista.length()) {
            val m = lista.getJSONObject(i)
            val id = m.getString("id")
            val ev = JSONObject().put("tipo", "muestra").put("req", req).put("id", id)
            val uri = m.optString("uri", "")
            if (uri.isEmpty()) { evento(ev.put("ok", false).put("err", "muestra no encontrada en la carpeta")); continue }
            val codec = m.optInt("codec", 1); val off = m.optLong("off", 0); val offR = m.optLong("offR", -1)
            val frames = m.optLong("frames", 0); val rate = m.optInt("rate", 0); val len = m.optLong("len", 0)
            try {
                if (!wantPcm) {
                    val r = conFd(Uri.parse(uri)) { fd -> nLoadSample(m.getInt("num"), fd, codec, off, offR, frames, rate, len) }
                        ?: """{"ok":false,"err":"no se pudo abrir el archivo"}"""
                    val j = JSONObject(r)
                    j.keys().forEach { k -> ev.put(k, j.get(k)) }
                } else {
                    val bytes = conFd(Uri.parse(uri)) { fd -> nDecodePcm(fd, codec, off, offR, frames, rate, len) }
                    if (bytes == null || bytes.size < 24) ev.put("ok", false).put("err", "no se pudo decodificar")
                    else {
                        val bb = java.nio.ByteBuffer.wrap(bytes, 0, 24).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                        ev.put("ok", true).put("sr", bb.int).put("ch", bb.int).put("frames", bb.int)
                            .put("root", bb.int).put("ls", bb.int).put("le", bb.int)
                            .put("b64", Base64.encodeToString(bytes, 24, bytes.size - 24, Base64.NO_WRAP))
                    }
                }
            } catch (e: Exception) {
                ev.put("ok", false).put("err", e.message ?: "error de lectura")
            }
            evento(ev)
        }
        evento(JSONObject().put("tipo", "cargado").put("req", req))
    }

    // ------------------------------------------------------------------------------------------
    // Utilidades
    // ------------------------------------------------------------------------------------------
    private fun tomarPermiso(uri: Uri) {
        try { act.contentResolver.takePersistableUriPermission(uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
        catch (e: SecurityException) { Log.w(TAG, "permiso no persistente para $uri: ${e.message}") }
    }

    private fun <T> conFd(uri: Uri, f: (Int) -> T): T? = try {
        act.contentResolver.openFileDescriptor(uri, "r")?.use { pfd: ParcelFileDescriptor -> f(pfd.fd) }
    } catch (e: Exception) { Log.w(TAG, "abrir $uri: ${e.message}"); null }

    private fun nombreRaiz(tree: Uri): String = try {
        val doc = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree))
        nombreDoc(doc)
    } catch (e: Exception) { tree.lastPathSegment?.substringAfterLast(':')?.substringAfterLast('/') ?: "Carpeta" }

    private fun nombreDoc(uri: Uri): String = try {
        act.contentResolver.query(uri, arrayOf(Document.COLUMN_DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0) else null
        } ?: uri.lastPathSegment ?: "archivo"
    } catch (e: Exception) { uri.lastPathSegment ?: "archivo" }

    private fun sha1(s: String): String = MessageDigest.getInstance("SHA-1").digest(s.toByteArray()).joinToString("") { "%02x".format(it) }

    private fun evento(o: JSONObject) = js("window.JessperLib&&JessperLib.onEvent(" + JSONObject.quote(o.toString()) + ")")

    private fun js(codigo: String) { act.runOnUiThread { webProvider()?.evaluateJavascript(codigo, null) } }

    fun shutdown() { escaner.shutdownNow(); cargador.shutdownNow() }

    private external fun nIndexFile(fd: Int, ext: String, name: String, protegida: Boolean, nInst: Int, siblings: String, oct: Int): String
    private external fun nLoadSample(engineId: Int, fd: Int, codec: Int, off: Long, offR: Long, frames: Long, rate: Int, len: Long): String
    private external fun nDecodePcm(fd: Int, codec: Int, off: Long, offR: Long, frames: Long, rate: Int, len: Long): ByteArray?
    private external fun nExtractXml(fd: Int): String
}
