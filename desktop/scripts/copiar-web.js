// Copia la app web (la misma que va dentro del APK) a desktop/web antes de ejecutar o compilar.
const fs = require('fs');
const path = require('path');

const origen = path.join(__dirname, '..', '..', 'app', 'src', 'main', 'assets', 'Jessper');
const destino = path.join(__dirname, '..', 'web');

if (!fs.existsSync(path.join(origen, 'index.html'))) {
  console.error('No se encontró la app web en ' + origen);
  process.exit(1);
}
const faltan = ['panel.js', 'persist.js', 'sfz.js', 'panel.css', 'persist.css'].filter(f => !fs.existsSync(path.join(origen, f)));
if (faltan.length) console.warn('AVISO: faltan archivos de la app web: ' + faltan.join(', ') + ' (cópialos a app/src/main/assets/Jessper)');

fs.rmSync(destino, { recursive: true, force: true });
fs.cpSync(origen, destino, { recursive: true });
console.log('App web copiada a ' + destino);
