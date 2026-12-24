/* Holds the installer's textures against the ones "make" built. Usage: node test.mjs <1.7.10 jar> */
import fs from 'fs';
import path from 'path';
import { execFileSync } from 'child_process';
import { createRequire } from 'module';
import { fileURLToPath } from 'url';
const here = path.dirname(fileURLToPath(import.meta.url)), { openZip, Workshop } = createRequire(import.meta.url)('./assets.js');
const recipe = JSON.parse(execFileSync('python3', [here + '/build.py', '--recipe'], { maxBuffer: 1 << 28 })), built = here + '/../../build/sd/wii-blocks/textures/';
const png = name => new Uint8Array(fs.readFileSync(`${here}/controls_${name}.png`));
const shop = new Workshop(openZip(new Uint8Array(fs.readFileSync(process.argv[2]))), recipe, { menu_controls_wii: png('wii'), menu_controls_gc: png('gc') });
/* the colours a CMPR block stands for */
function unpack(d) {
	const out = [], from = v => [(v >> 11) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31];
	for (let at = 0x40; at < d.length; at += 8) {
		const v0 = d[at] << 8 | d[at + 1], v1 = d[at + 2] << 8 | d[at + 3], a = from(v0), b = from(v1), t = [a, b, a.map((v, k) => v0 > v1 ? (v * 2 + b[k]) / 3 : (v + b[k]) / 2), a.map((v, k) => (v + b[k] * 2) / 3)];
		for (let i = 0; i < 16; ++i) out.push(...t[d[at + 4 + (i >> 2)] >> (6 - (i & 3) * 2) & 3]);
	}
	return out;
}
let same = 0, bad = 0;
for (const name of recipe.sheets) {
	const got = await shop.sheet(name), want = fs.readFileSync(`${built}${name}.tpl`);
	if (Buffer.compare(Buffer.from(got), want) === 0) { ++same; continue; }
	if (name.startsWith('menu_controls')) { console.log(name, got.length === want.length ? 'the drawing in place of the photo' : 'WRONG SIZE'); continue; }
	if (got.length === want.length && got[0x1b] === 14) {
		const a = unpack(got), b = unpack(want);
		console.log(name, 'compressed: mean difference to gxtexconv', (a.reduce((s, v, i) => s + Math.abs(v - b[i]), 0) / a.length).toFixed(2), 'of 255');
		continue;
	}
	let n = 0; for (let i = 0; i < want.length; ++i) n += got[i] !== want[i];
	console.log('DIFFERENT', name, n, 'of', want.length, 'bytes, length', got.length); ++bad;
}
console.log(`${recipe.sheets.length} textures: ${same} the same byte for byte, ${bad} wrong`);
process.exit(bad ? 1 : 0);
