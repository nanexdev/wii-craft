/*
 * Makes the game's textures out of a Minecraft 1.7.10 jar: what the Makefile does with gxtexconv and the prepare_*.py tools, in plain JavaScript, so that a player needs nothing
 * but a browser. test.mjs holds every file against the ones "make" builds. RECIPE (the tiles of the two big sheets) comes from those tools too: see build.py.
 */
'use strict';

async function inflate(bytes, format) {
	const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream(format));
	return new Uint8Array(await new Response(stream).arrayBuffer());
}

/* The files of a zip, by name: each reads itself when asked. */
function openZip(bytes) {
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	const files = new Map();
	let end = bytes.length - 22;
	while (end >= 0 && view.getUint32(end, true) !== 0x06054b50) --end;
	if (end < 0) throw new Error('not a jar');
	let at = view.getUint32(end + 16, true);
	for (let n = view.getUint16(end + 10, true); n > 0; --n) {
		if (view.getUint32(at, true) !== 0x02014b50) throw new Error('the jar is damaged');
		const method = view.getUint16(at + 10, true), size = view.getUint32(at + 20, true), nameLength = view.getUint16(at + 28, true), local = view.getUint32(at + 42, true);
		const name = new TextDecoder().decode(bytes.subarray(at + 46, at + 46 + nameLength));
		files.set(name, () => {
			const start = local + 30 + view.getUint16(local + 26, true) + view.getUint16(local + 28, true);
			const data = bytes.subarray(start, start + size);
			return method === 0 ? Promise.resolve(data) : inflate(data, 'deflate-raw');
		});
		at += 46 + nameLength + view.getUint16(at + 30, true) + view.getUint16(at + 32, true);
	}
	return files;
}

/* A picture: RGBA, eight bits each. The operations round as Pillow's do. */
class Picture {
	constructor(width, height, data) {
		this.width = width;
		this.height = height;
		this.data = data || new Uint8Array(width * height * 4);
	}
	copy() { return new Picture(this.width, this.height, this.data.slice()); }
	map(change) { /* change(pixel) alters the four values in place */
		const out = this.copy();
		for (let i = 0; i < out.data.length; i += 4) change(out.data.subarray(i, i + 4));
		return out;
	}
	at(width, height, from) { /* a picture whose pixel x, y is this one's from(x, y) */
		const out = new Picture(width, height);
		for (let y = 0; y < height; ++y)
			for (let x = 0; x < width; ++x) {
				const [sx, sy] = from(x, y);
				if (sx < 0 || sy < 0 || sx >= this.width || sy >= this.height) continue;
				const s = (sy * this.width + sx) * 4;
				out.data.set(this.data.subarray(s, s + 4), (y * width + x) * 4);
			}
		return out;
	}
	crop(x0, y0, x1, y1) { return this.at(x1 - x0, y1 - y0, (x, y) => [x0 + x, y0 + y]); }
	mirror() { return this.at(this.width, this.height, (x, y) => [this.width - 1 - x, y]); }
	flip() { return this.at(this.width, this.height, (x, y) => [x, this.height - 1 - y]); }
	turn(quarters) { /* clockwise, square pictures */
		let out = this;
		for (let i = 0; i < (quarters & 3); ++i) { const was = out, n = was.width; out = was.at(n, n, (x, y) => [y, n - 1 - x]); }
		return out;
	}
	enlarge(times) { return this.at(this.width * times, this.height * times, (x, y) => [Math.floor(x / times), Math.floor(y / times)]); }
	paste(from, x0, y0) {
		for (let y = 0; y < from.height; ++y) {
			if (y0 + y >= this.height) break;
			const width = Math.min(from.width, this.width - x0);
			this.data.set(from.data.subarray(y * from.width * 4, (y * from.width + width) * 4), ((y0 + y) * this.width + x0) * 4);
		}
		return this;
	}
	multiply(r, g, b) { const by = [r, g, b]; return this.map(p => { for (let k = 0; k < 3; ++k) p[k] = Math.floor(p[k] * by[k] / 255); }); }
	gray() { return this.map(p => { p[0] = p[1] = p[2] = luma(p); }); }
	opaque() { return this.map(p => { p[3] = 255; }); }
	over(top) { /* Image.alpha_composite */
		const out = this.copy(), d = out.data, s = top.data;
		for (let i = 0; i < d.length; i += 4) {
			if (!s[i + 3]) continue;
			const blend = d[i + 3] * (255 - s[i + 3]), alpha = s[i + 3] * 255 + blend;
			const a = Math.floor(s[i + 3] * 255 * 255 * 128 / alpha), b = 255 * 128 - a;
			for (let k = 0; k < 3; ++k) { const v = s[i + k] * a + d[i + k] * b + (0x80 << 7); d[i + k] = ((v >> 8) + v) >> 8 >> 7; }
			const v = alpha + 0x80;
			d[i + 3] = ((v >> 8) + v) >> 8;
		}
		return out;
	}
}
function luma(p) { return (p[0] * 19595 + p[1] * 38470 + p[2] * 7471 + 0x8000) >> 16; }

async function readPng(bytes) {
	const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
	if (view.getUint32(0) !== 0x89504e47) throw new Error('not a PNG picture');
	let at = 8, width = 0, height = 0, depth = 0, kind = 0, palette = null, clear = null;
	const parts = [];
	while (at < bytes.length) {
		const size = view.getUint32(at), type = String.fromCharCode(...bytes.subarray(at + 4, at + 8)), body = bytes.subarray(at + 8, at + 8 + size);
		if (type === 'IHDR') {
			width = view.getUint32(at + 8); height = view.getUint32(at + 12); depth = body[8]; kind = body[9];
			if (body[12]) throw new Error('interlaced pictures are not supported');
		} else if (type === 'PLTE') palette = body;
		else if (type === 'tRNS') clear = body;
		else if (type === 'IDAT') parts.push(body);
		else if (type === 'IEND') break;
		at += 12 + size;
	}
	const raw = await inflate(await new Blob(parts).arrayBuffer(), 'deflate');
	const channels = { 0: 1, 2: 3, 3: 1, 4: 2, 6: 4 }[kind], bits = channels * depth, step = Math.max(1, bits >> 3), stride = (width * bits + 7) >> 3;
	const out = new Picture(width, height), sample = new Array(4);
	let before = new Uint8Array(stride);
	for (let y = 0; y < height; ++y) {
		const filter = raw[y * (stride + 1)], row = raw.slice(y * (stride + 1) + 1, (y + 1) * (stride + 1));
		for (let i = 0; i < stride; ++i) {
			const a = i >= step ? row[i - step] : 0, b = before[i], c = i >= step ? before[i - step] : 0;
			let add = 0;
			if (filter === 1) add = a;
			else if (filter === 2) add = b;
			else if (filter === 3) add = (a + b) >> 1;
			else if (filter === 4) { const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c); add = pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
			row[i] += add;
		}
		before = row;
		for (let x = 0; x < width; ++x) {
			for (let k = 0; k < channels; ++k)
				sample[k] = depth === 8 ? row[x * channels + k] : depth === 16 ? row[(x * channels + k) * 2] : (row[(x * depth) >> 3] >> (8 - depth - (x * depth & 7))) & ((1 << depth) - 1);
			const p = out.data.subarray((y * width + x) * 4, (y * width + x) * 4 + 4);
			if (kind === 3) { const i = sample[0]; p[0] = palette[i * 3]; p[1] = palette[i * 3 + 1]; p[2] = palette[i * 3 + 2]; p[3] = clear && i < clear.length ? clear[i] : 255; }
			else {
				const color = kind & 2, low = depth < 8 ? 255 / ((1 << depth) - 1) : 1;
				p[0] = sample[0] * low; p[1] = color ? sample[1] : p[0]; p[2] = color ? sample[2] : p[0];
				p[3] = kind === 4 ? sample[1] : kind === 6 ? sample[3] : clear && (color ? [0, 1, 2] : [0]).every(k => clear[k * 2 + 1] === sample[k]) ? 0 : 255;
			}
		}
	}
	return out;
}

/* The texture formats of the Wii, by gxtexconv's colfmt numbers. */
const I8 = 1, IA4 = 2, RGB565 = 4, RGB5A3 = 5, RGBA8 = 6, CMPR = 14;

/* One 4 by 4 block of CMPR: two colours and two between them. */
function packBlock(px, out, at) {
	let best = null;
	const mean = [0, 0, 0], cov = [0, 0, 0, 0, 0, 0];
	for (const p of px) for (let k = 0; k < 3; ++k) mean[k] += p[k] / 16;
	for (const p of px) {
		const r = p[0] - mean[0], g = p[1] - mean[1], b = p[2] - mean[2];
		cov[0] += r * r; cov[1] += r * g; cov[2] += r * b; cov[3] += g * g; cov[4] += g * b; cov[5] += b * b;
	}
	let axis = [1, 1, 1];
	for (let i = 0; i < 12; ++i) {
		const [x, y, z] = axis, v = [cov[0] * x + cov[1] * y + cov[2] * z, cov[1] * x + cov[3] * y + cov[4] * z, cov[2] * x + cov[4] * y + cov[5] * z], most = Math.max(...v.map(Math.abs));
		if (!most) break;
		axis = v.map(c => c / most);
	}
	const along = px.map(p => p[0] * axis[0] + p[1] * axis[1] + p[2] * axis[2]);
	let ends = [px[along.indexOf(Math.max(...along))], px[along.indexOf(Math.min(...along))]].map(p => p.slice(0, 3));
	const to565 = c => { const q = (v, m) => Math.max(0, Math.min(m, Math.round(v * m / 255))); return q(c[0], 31) << 11 | q(c[1], 63) << 5 | q(c[2], 31); };
	const from565 = v => { const r = v >> 11, g = v >> 5 & 63, b = v & 31; return [r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2]; };
	for (let round = 0; round < 6; ++round) {
		let c0 = to565(ends[0]), c1 = to565(ends[1]);
		if (c0 < c1) [c0, c1] = [c1, c0];
		const a = from565(c0), b = from565(c1), table = [a, b, a.map((v, k) => (v * 2 + b[k]) / 3), a.map((v, k) => (v + b[k] * 2) / 3)];
		let error = 0;
		const picks = px.map(p => {
			let pick = 0, least = Infinity;
			for (let i = 0; i < (c0 === c1 ? 1 : 4); ++i) { const d = (p[0] - table[i][0]) ** 2 + (p[1] - table[i][1]) ** 2 + (p[2] - table[i][2]) ** 2; if (d < least) { least = d; pick = i; } }
			error += least;
			return pick;
		});
		if (!best || error < best.error) best = { error, c0, c1, picks }; else break;
		/* the two ends that fit these picks best */
		const share = [1, 0, 2 / 3, 1 / 3];
		let aa = 0, ab = 0, bb = 0;
		const ax = [0, 0, 0], bx = [0, 0, 0];
		picks.forEach((pick, i) => { const s = share[pick], t = 1 - s; aa += s * s; ab += s * t; bb += t * t; for (let k = 0; k < 3; ++k) { ax[k] += s * px[i][k]; bx[k] += t * px[i][k]; } });
		const det = aa * bb - ab * ab;
		if (Math.abs(det) < 1e-9) break;
		ends = [ax.map((v, k) => (v * bb - bx[k] * ab) / det), bx.map((v, k) => (v * aa - ax[k] * ab) / det)];
	}
	out[at] = best.c0 >> 8; out[at + 1] = best.c0; out[at + 2] = best.c1 >> 8; out[at + 3] = best.c1;
	for (let y = 0; y < 4; ++y) out[at + 4 + y] = best.picks[y * 4] << 6 | best.picks[y * 4 + 1] << 4 | best.picks[y * 4 + 2] << 2 | best.picks[y * 4 + 3];
}

function makeTpl(picture, format) {
	const { width, height, data } = picture;
	const [bw, bh, bytes] = { [I8]: [8, 4, 32], [IA4]: [8, 4, 32], [RGB565]: [4, 4, 32], [RGB5A3]: [4, 4, 32], [RGBA8]: [4, 4, 64], [CMPR]: [8, 8, 32] }[format];
	const out = new Uint8Array(0x40 + Math.ceil(width / bw) * Math.ceil(height / bh) * bytes), head = new DataView(out.buffer), whole = v => (v & (v - 1)) === 0;
	const wrap = whole(width) && whole(height) ? 1 : 0;
	[[0, 0x0020af30], [4, 1], [8, 12], [12, 0x14], [0x18, format], [0x1c, 0x40], [0x20, wrap], [0x24, wrap], [0x28, 1], [0x2c, 1]].forEach(([at, v]) => head.setUint32(at, v));
	head.setUint16(0x14, height);
	head.setUint16(0x16, width);
	const none = new Uint8Array(4), pixel = (x, y) => x < width && y < height ? data.subarray((y * width + x) * 4, (y * width + x) * 4 + 4) : none;
	let at = 0x40;
	for (let by = 0; by < height; by += bh)
		for (let bx = 0; bx < width; bx += bw) {
			if (format === CMPR) {
				for (let q = 0; q < 4; ++q, at += 8) {
					const px = [];
					for (let i = 0; i < 16; ++i) px.push(Array.from(pixel(bx + (q & 1) * 4 + (i & 3), by + (q >> 1) * 4 + (i >> 2))));
					packBlock(px, out, at);
				}
				continue;
			}
			for (let i = 0; i < bw * bh; ++i) {
				const [r, g, b, a] = pixel(bx + i % bw, by + Math.floor(i / bw)), light = (r * 76 + g * 151 + b * 29) >> 8;
				if (format === I8) out[at + i] = light;
				else if (format === IA4) out[at + i] = (a & 0xf0) | light >> 4;
				else if (format === RGBA8) { out[at + i * 2] = a; out[at + i * 2 + 1] = r; out[at + 32 + i * 2] = g; out[at + 33 + i * 2] = b; }
				else head.setUint16(at + i * 2, format === RGB565 ? (r >> 3) << 11 | (g >> 2) << 5 | b >> 3 : a >= 0xe0 ? 0x8000 | (r >> 3) << 10 | (g >> 3) << 5 | b >> 3 : (a >> 5) << 12 | (r >> 4) << 8 | (g >> 4) << 4 | b >> 4);
			}
			at += bytes;
		}
	return out;
}

/* Every sheet that is one of the game's own pictures as it is. */
const PLAIN = {
	hud_icons: 'gui/icons', hud_widgets: 'gui/widgets', skin: 'entity/steve', sign: 'entity/sign', rain: 'environment/rain', snow: 'environment/snow', boat: 'entity/boat',
	minecart: 'entity/minecart', arrow: 'entity/arrow', xp_orb: 'entity/experience_orb', achievement: 'gui/achievement/achievement_background', underwater: 'misc/underwater',
	beacon_beam: 'entity/beacon_beam', enchant_book: 'entity/enchanting_table_book', beacon_ui: 'gui/container/beacon', pumpkinblur: 'misc/pumpkinblur', shadow: 'misc/shadow',
	explosion: 'entity/explosion', particles: 'particle/particles', book: 'gui/book', portal_strip: 'blocks/portal',
	mob_pig: 'entity/pig/pig', mob_pig_saddle: 'entity/pig/pig_saddle', mob_cow: 'entity/cow/cow', mob_mooshroom: 'entity/cow/mooshroom', mob_sheep: 'entity/sheep/sheep', mob_sheep_fur: 'entity/sheep/sheep_fur',
	mob_chicken: 'entity/chicken', mob_zombie: 'entity/zombie/zombie', mob_zombie_villager: 'entity/zombie/zombie_villager', mob_zombie_pigman: 'entity/zombie_pigman', mob_skeleton: 'entity/skeleton/skeleton',
	mob_wither_skeleton: 'entity/skeleton/wither_skeleton', mob_creeper: 'entity/creeper/creeper', mob_creeper_armor: 'entity/creeper/creeper_armor', mob_spider: 'entity/spider/spider',
	mob_cave_spider: 'entity/spider/cave_spider', mob_spider_eyes: 'entity/spider_eyes', mob_silverfish: 'entity/silverfish', mob_wolf: 'entity/wolf/wolf', mob_wolf_tame: 'entity/wolf/wolf_tame',
	mob_wolf_angry: 'entity/wolf/wolf_angry', mob_wolf_collar: 'entity/wolf/wolf_collar', mob_ocelot: 'entity/cat/ocelot', mob_cat_black: 'entity/cat/black', mob_cat_red: 'entity/cat/red',
	mob_cat_siamese: 'entity/cat/siamese', mob_barding_iron: 'entity/horse/armor/horse_armor_iron', mob_barding_gold: 'entity/horse/armor/horse_armor_gold', mob_barding_diamond: 'entity/horse/armor/horse_armor_diamond',
	mob_donkey: 'entity/horse/donkey', mob_mule: 'entity/horse/mule', mob_undead_zombie: 'entity/horse/horse_zombie', mob_undead_skeleton: 'entity/horse/horse_skeleton', mob_lead_knot: 'entity/lead_knot',
	mob_enderman: 'entity/enderman/enderman', mob_enderman_eyes: 'entity/enderman/enderman_eyes', mob_squid: 'entity/squid', mob_bat: 'entity/bat', mob_slime: 'entity/slime/slime', mob_magmacube: 'entity/slime/magmacube',
	mob_ghast: 'entity/ghast/ghast', mob_ghast_shooting: 'entity/ghast/ghast_shooting', mob_blaze: 'entity/blaze', mob_snowman: 'entity/snowman', mob_villager: 'entity/villager/villager', mob_farmer: 'entity/villager/farmer',
	mob_librarian: 'entity/villager/librarian', mob_priest: 'entity/villager/priest', mob_smith: 'entity/villager/smith', mob_butcher: 'entity/villager/butcher', mob_iron_golem: 'entity/iron_golem', mob_witch: 'entity/witch',
	mob_wither: 'entity/wither/wither', mob_wither_invulnerable: 'entity/wither/wither_invulnerable', mob_ender_crystal: 'entity/endercrystal/endercrystal', mob_crystal_beam: 'entity/endercrystal/endercrystal_beam',
	mob_ender_dragon: 'entity/enderdragon/dragon', mob_dragon_eyes: 'entity/enderdragon/dragon_eyes', mob_dragon_exploding: 'entity/enderdragon/dragon_exploding',
};
for (const coat of ['white', 'creamy', 'chestnut', 'brown', 'black', 'gray', 'darkbrown', 'markings_white', 'markings_whitefield', 'markings_whitedots', 'markings_blackdots']) PLAIN['mob_horse_' + coat] = 'entity/horse/horse_' + coat;

class Workshop {
	/* files: the jar from openZip. recipe: see build.py. controls: the two drawings of the controllers, as PNG files. */
	constructor(files, recipe, controls) {
		this.files = files;
		this.recipe = recipe;
		this.controls = controls;
		this.kept = new Map();
	}
	/* A picture of the jar under assets/minecraft/textures, without .png. */
	picture(name) {
		if (!this.kept.has(name)) {
			const read = this.files.get('assets/minecraft/textures/' + name + '.png');
			this.kept.set(name, read ? read().then(readPng) : Promise.reject(new Error('This jar has no ' + name + '.png, so it is not a complete 1.7.10.')));
		}
		return this.kept.get(name);
	}
	/* A 16 by 16 block tile: one of the jar's (the first frame of an animated one), or one made out of them. */
	async tile(name) {
		let m;
		const block = async n => this.picture('blocks/' + n);
		if (name === 'bed_empty') return new Picture(16, 16);
		if ((m = /^(.*)_rot(\d)$/.exec(name))) return (await block(m[1] === 'rail_curve' ? 'rail_normal_turned' : m[1])).turn(+m[2]);
		if ((m = /^bed_(head|feet)_top_(nz|pz)$/.exec(name))) { const t = await block('bed_' + m[1] + '_top'); return m[2] === 'nz' ? t.turn(3) : t.turn(1).mirror(); }
		if ((m = /^dust_(cross|line)_(\d)(?:_([hv]))?$/.exec(name))) {
			/* redstone wire at power 0, 4, 11 and 15 */
			const power = [0, 4, 11, 15][+m[2]], f = power / 15, by = [power ? f * 0.6 + 0.4 : 0.3, Math.max(0, f * f * 0.7 - 0.5), Math.max(0, f * f * 0.6 - 0.7)];
			const t = (await block('redstone_dust_' + m[1])).map(p => { for (let k = 0; k < 3; ++k) p[k] = Math.floor(p[k] * by[k]); });
			return m[3] === 'v' ? t.turn(3) : t;
		}
		if ((m = /^skull_(\w+)_(\d)$/.exec(name))) {
			const skin = await this.picture('entity/' + { creeper: 'creeper/creeper', skeleton: 'skeleton/skeleton', steve: 'steve', wither: 'skeleton/wither_skeleton', zombie: 'zombie/zombie' }[m[1]]);
			const [x, y] = [[8, 0], [16, 0], [8, 8], [24, 8], [0, 8], [16, 8]][+m[2]];
			return skin.crop(x, y, x + 8, y + 8).enlarge(2);
		}
		if ((m = /^(chest|ender)_(side|front|back|top|bottom|inner|lid_inner|latch)$/.exec(name))) {
			const sheet = await this.picture('entity/chest/' + (m[1] === 'chest' ? 'normal' : 'ender')), t = new Picture(16, 16);
			const put = (x0, y0, x1, y1, x, y) => t.paste(sheet.crop(x0, y0, x1, y1), x, y), side = x => { put(x, 14, x + 14, 19, 1, 2); put(x, 34, x + 14, 43, 1, 7); };
			if (m[2] === 'side') side(0);
			else if (m[2] === 'front') side(14);
			else if (m[2] === 'back') side(28);
			else if (m[2] === 'top') put(14, 0, 28, 14, 1, 1);
			else if (m[2] === 'inner') put(14, 19, 28, 33, 1, 1);
			else if (m[2] === 'bottom') t.paste(sheet.crop(28, 19, 42, 33).flip(), 1, 1);
			else if (m[2] === 'lid_inner') t.paste(sheet.crop(28, 0, 42, 14).flip(), 1, 1);
			else { put(1, 1, 3, 5, 7, 5); put(0, 1, 1, 5, 15, 5); put(3, 1, 4, 5, 0, 5); put(1, 0, 3, 1, 7, 15); put(3, 0, 5, 1, 7, 0); }
			return t;
		}
		if (name === 'cauldron_water') return (await block('water_still')).crop(0, 0, 16, 16).opaque();
		if (name === 'end_portal') {
			/* the stars over a dark ground, in the colour TileEntityEndPortalRenderer gives them */
			const stars = await this.picture('entity/end_portal');
			return new Picture(16, 16).at(16, 16, () => [0, 0]).map(p => { p.set([12, 20, 22, 255]); }).paint((x, y) => {
				const s = (((y * 4 + 1) % stars.height) * stars.width + (x * 4 + 1) % stars.width) * 4, [r, g, b] = stars.data.subarray(s, s + 3);
				return r + g + b > 90 ? [Math.floor(r * 2 / 5), Math.floor(g * 3 / 4), Math.floor(b * 3 / 4), 255] : null;
			});
		}
		const t = await block(name);
		if (t.width !== 16) throw new Error(name + '.png is not 16 pixels wide: use the jar without a texture pack in it.');
		return t.height > 16 ? t.crop(0, 0, 16, 16) : t;
	}
	async item(name) {
		const [file, frame] = name.replace('.png', '').split(':'), egg = this.recipe.eggs[file];
		if (egg) {
			/* the jar's egg and its spots, each in its colour */
			const dye = (mask, c) => mask.map(p => { const v = luma(p); p[0] = Math.floor(v * (c >> 16) / 255); p[1] = Math.floor(v * (c >> 8 & 255) / 255); p[2] = Math.floor(v * (c & 255) / 255); });
			return dye(await this.picture('items/spawn_egg'), egg[0]).over(dye(await this.picture('items/spawn_egg_overlay'), egg[1]));
		}
		const top = (+frame || 0) * 16;
		return (await this.picture('items/' + file)).crop(0, top, 16, top + 16);
	}
	async sheet(name) {
		const p = n => this.picture(n), gui = n => this.picture('gui/' + n), box = n => this.picture('gui/container/' + n);
		const twice = t => t.at(32, 32, (x, y) => [x & 15, y & 15]);
		const wide = { water_strip: ['blocks/water_still', RGBA8], lava_strip: ['blocks/lava_still', CMPR], font: ['font/ascii', IA4], end_sky: ['environment/end_sky', RGB565], end_portal: ['entity/end_portal', CMPR], glint: ['misc/enchanted_item_glint', I8], menu_options: ['gui/options_background', RGB565] }[name];
		if (wide) return makeTpl(await p(wide[0]), wide[1]);
		if (PLAIN[name]) return makeTpl(await p(PLAIN[name]), RGB5A3);
		let out;
		switch (name) {
		case 'block_tiles': {
			out = new Picture(1024, 1024);
			for (const [i, [kind, file, a]] of this.recipe.blocks.entries()) {
				let t = await this.tile(file);
				if (kind === 'tint') t = t.gray().multiply(...a);
				else if (kind === 'multiply') t = t.multiply(...a);
				else if (kind === 'stem') {
					/* renderBlockStem: the top rows of the picture, standing on the ground, yellower with age */
					const by = [a * 32, 255 - a * 8, a * 4], rows = a * 2 + 2;
					t = new Picture(16, 16).paste(t.crop(0, 0, 16, rows), 0, 16 - rows).map(q => { for (let k = 0; k < 3; ++k) q[k] = Math.floor(q[k] * by[k] / 255); });
				}
				out.paste(twice(t), i % 32 * 32, (i >> 5) * 32);
			}
			break;
		}
		case 'tint_tiles':
			out = new Picture(1024, 32);
			for (const [i, file] of ['grass_top', 'grass_side_overlay', 'tallgrass', 'fern', 'leaves_oak_opaque', 'leaves_jungle_opaque', 'leaves_acacia_opaque', 'leaves_big_oak_opaque', 'vine', 'waterlily', 'glass',
				'double_plant_grass_bottom', 'double_plant_grass_top', 'double_plant_fern_bottom', 'double_plant_fern_top', 'mob_spawner', 'reeds'].entries()) {
				let t = await this.tile(file);
				if (i < 15) t = t.gray();
				if (file === 'waterlily') t = t.multiply(0x20, 0x80, 0x30);
				out.paste(twice(t), i * 32, 0);
			}
			break;
		case 'items':
			out = new Picture(256, 512);
			for (const [i, item] of this.recipe.items.entries()) if (item) out.paste(await this.item(item), i % 16 * 16, (i >> 4) * 16);
			break;
		case 'sky_sprites':
			out = new Picture(64, 32).paste((await p('environment/sun')).crop(0, 0, 32, 32), 0, 0).paste((await p('environment/moon_phases')).crop(0, 0, 32, 32), 32, 0);
			break;
		case 'cloud_tile': {
			const part = (await p('environment/clouds')).crop(40, 52, 104, 116);
			out = new Picture(128, 128).paste(part, 0, 0).paste(part.mirror(), 64, 0).paste(part.flip(), 0, 64).paste(part.mirror().flip(), 64, 64);
			break;
		}
		case 'destroy_stages':
			out = new Picture(16, 160);
			for (let i = 0; i < 10; ++i) out.paste(await p('blocks/destroy_stage_' + i), 0, i * 16);
			break;
		case 'fire_strip':
			out = new Picture(32, 512).paste(await p('blocks/fire_layer_0'), 0, 0).paste(await p('blocks/fire_layer_1'), 16, 0);
			break;
		case 'creative_ui':
			out = new Picture(256, 416).paste((await box('creative_inventory/tabs')).crop(0, 0, 256, 128), 0, 0).paste((await box('creative_inventory/tab_items')).crop(0, 0, 195, 136), 0, 128)
				.paste((await box('creative_inventory/tab_inventory')).crop(0, 0, 195, 136), 0, 264).paste((await box('creative_inventory/tab_item_search')).crop(80, 4, 170, 16), 0, 400);
			break;
		case 'container_ui': {
			out = new Picture(1024, 512);
			for (const [file, x, y] of [['inventory', 0, 0], ['crafting_table', 256, 0], ['furnace', 0, 256], ['generic_54', 256, 256], ['enchanting_table', 512, 0], ['anvil', 768, 0], ['brewing_stand', 512, 256]]) out.paste(await box(file), x, y);
			for (const [i, part] of ['helmet', 'chestplate', 'leggings', 'boots'].entries()) out.paste(await p('items/empty_armor_slot_' + part), 232, i * 16);
			out.paste(await p('font/ascii_sga'), 768, 256);
			const horse = await box('horse'), villager = await box('villager');
			out.paste(horse.crop(0, 0, 176, 83), 256, 168).paste(horse.crop(0, 220, 18, 238), 432, 168).paste(horse.crop(0, 166, 90, 220), 144, 168);
			out.paste((await box('dispenser')).crop(0, 0, 176, 83), 768, 384).paste((await box('hopper')).crop(0, 0, 176, 44), 768, 467);
			out.paste(villager.crop(0, 0, 176, 84), 0, 424).paste(villager.crop(176, 0, 240, 38), 176, 424).paste(villager.crop(212, 0, 240, 21), 176, 464);
			break;
		}
		case 'painting': {
			const frame = (await p('blocks/planks_oak')).copy().paste((await p('blocks/itemframe_background')).crop(1, 1, 15, 15), 1, 1);
			out = (await p('painting/paintings_kristoffer_zetterstrand')).copy().paste(frame, 128, 64);
			break;
		}
		case 'armor': {
			const art = n => p('models/armor/' + n);
			out = new Picture(64, 448);
			for (const [i, material] of ['leather', 'chainmail', 'iron', 'gold', 'diamond'].entries())
				for (const layer of [1, 2]) {
					let t = await art(material + '_layer_' + layer);
					if (material === 'leather') t = t.multiply(0xa0, 0x65, 0x40).over(await art('leather_layer_' + layer + '_overlay'));
					out.paste(t, 0, (i * 2 + layer - 1) * 32);
				}
			for (const layer of [1, 2]) out.paste(await art('leather_layer_' + layer), 0, (9 + layer) * 32).paste(await art('leather_layer_' + layer + '_overlay'), 0, (11 + layer) * 32);
			break;
		}
		case 'mob_pumpkin_head': case 'mob_jack_head': {
			const top = await p('blocks/pumpkin_top'), side = await p('blocks/pumpkin_side'), face = await p('blocks/pumpkin_face_' + (name === 'mob_jack_head' ? 'on' : 'off'));
			out = new Picture(64, 64).paste(top, 16, 0).paste(top, 32, 0).paste(side, 0, 16).paste(face, 16, 16).paste(side, 32, 16).paste(side, 48, 16);
			break;
		}
		case 'menu_logo': {
			const logo = await gui('title/minecraft');
			out = new Picture(312, 44).paste(logo.crop(0, 0, 155, 44), 0, 0).paste(logo.crop(0, 45, 155, 89), 155, 0);
			break;
		}
		case 'menu_widgets': out = (await gui('widgets')).crop(0, 46, 200, 146); break;
		case 'menu_panorama':
			out = new Picture(768, 512);
			for (let i = 0; i < 6; ++i) out.paste(await gui('title/background/panorama_' + i), i % 3 * 256, Math.floor(i / 3) * 256);
			return makeTpl(out, RGB565);
		case 'menu_controls_wii': case 'menu_controls_gc': out = await readPng(this.controls[name]); break;
		default: throw new Error('no recipe for ' + name);
		}
		return makeTpl(out, RGB5A3);
	}
}
Picture.prototype.paint = function (color) {
	for (let y = 0; y < this.height; ++y) for (let x = 0; x < this.width; ++x) { const c = color(x, y); if (c) this.data.set(c, (y * this.width + x) * 4); }
	return this;
};

/* A zip of files as they are (they do not get smaller): parts for a Blob, so the whole never sits in memory twice. */
function makeZip(files) {
	const table = new Uint32Array(256), names = new TextEncoder(), parts = [], list = [];
	for (let i = 0; i < 256; ++i) { let c = i; for (let k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320 ^ c >>> 1 : c >>> 1; table[i] = c; }
	let at = 0;
	for (const [path, data] of files) {
		const name = names.encode(path), head = new DataView(new ArrayBuffer(30)), entry = new DataView(new ArrayBuffer(46));
		let crc = -1;
		for (let i = 0; i < data.length; ++i) crc = table[(crc ^ data[i]) & 255] ^ crc >>> 8;
		crc = ~crc >>> 0;
		head.setUint32(0, 0x04034b50, true); entry.setUint32(0, 0x02014b50, true); entry.setUint16(4, 20, true);
		for (const [v, o] of [[head, 4], [entry, 6]]) {
			v.setUint16(o, 20, true); v.setUint16(o + 2, 0x800, true); v.setUint16(o + 8, 0x5c21, true); /* 1 January 2026 */
			v.setUint32(o + 10, crc, true); v.setUint32(o + 14, data.length, true); v.setUint32(o + 18, data.length, true); v.setUint16(o + 22, name.length, true);
		}
		entry.setUint32(42, at, true);
		parts.push(head.buffer, name, data);
		list.push(entry.buffer, name);
		at += 30 + name.length + data.length;
	}
	const size = list.reduce((n, part) => n + part.byteLength, 0), end = new DataView(new ArrayBuffer(22));
	end.setUint32(0, 0x06054b50, true); end.setUint16(8, files.length, true); end.setUint16(10, files.length, true); end.setUint32(12, size, true); end.setUint32(16, at, true);
	return [...parts, ...list, end.buffer];
}

if (typeof module !== 'undefined') module.exports = { openZip, readPng, Workshop, makeTpl, makeZip, Picture, inflate };
