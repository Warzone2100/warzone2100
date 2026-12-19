// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

// Writes vectors-v1.json from the reference library. Run with Node from anywhere:
//   node lib/insignia/test/make-vectors.js > lib/insignia/test/vectors-v1.json
// Argon2id runs in plain JavaScript here, so this takes several minutes. With --cache <file>, outputs found in that
// JSON object (input hex to output hex, ex. from libsodium) are used instead, and one in ten is checked here.
'use strict';
const path = require('path');
const WI = require(path.join(__dirname, '../js/wz2100-insignia.js'));
const A = require(path.join(__dirname, '../js/argon2.js'));
const I = WI.create(require(path.join(__dirname, '../data/insignia-v1.json')));

const utf8 = s => new TextEncoder().encode(s);
const b64 = b => Buffer.from(b).toString('base64');
// an ID: 32 bytes, then the format byte
const idOf = hash => { const id = new Uint8Array(33); id.set(hash); id[32] = 1; return id; };

const ids = [
  { label: 'all zero', id: idOf(new Uint8Array(32)) },
  { label: 'all 0xff', id: idOf(new Uint8Array(32).fill(255)) },
  { label: 'byte j is 7j (the benchmark\'s key 0)', id: idOf(Uint8Array.from({ length: 32 }, (x, j) => (j * 7) & 255)) },
];
for (let i = 0; ids.length < 100; i++) ids.push({ label: 'SHA-256("wz2100-insignia-v1 test id ' + i + '"), then 0x01', id: idOf(WI.sha256(utf8('wz2100-insignia-v1 test id ' + i))) });

const ci = process.argv.indexOf('--cache'), cache = ci > 0 ? JSON.parse(require('fs').readFileSync(process.argv[ci + 1], 'utf8')) : {};
let derived = 0;
const derive = input => {
  const h = WI.hex(input), c = cache[h];
  if (c && derived++ % 10) return Uint8Array.from(Buffer.from(c, 'hex'));
  const out = A.argon2id(I.argon2id(input));
  if (c && c !== WI.hex(out)) throw new Error('the cache disagrees for ' + h);
  return out;
};
const entry = (output, extra, svgHashOnly) => {
  const f = I.features(output), svg = I.svg(f);
  return Object.assign(extra, { output: WI.hex(output), features: f, bits: +I.bits(f).toFixed(4), describe: I.describe(f) },
    svgHashOnly ? { svgSha256: WI.hex(WI.sha256(utf8(svg))) } : { svg });
};

const marks = [];
ids.forEach((k, n) => {
  const input = I.markInput(k.id), out = derive(input);
  marks.push(entry(out, { label: k.label, id: b64(k.id), input: WI.hex(input), fingerprint: I.fingerprint(out) }));
  process.stderr.write(`\r${n + 1}/${ids.length}`);
});
process.stderr.write('\n');

// Features and drawings straight from 32-byte outputs, so every rule comes up without many Argon2id runs.
// Each entry is kept for a reason: a rule fired, or it is the first to show some feature value.
const features = [], seen = new Set(), need = new Map([['star redraws its colors', 0], ['charge drawn again (blocked)', 0],
  ["star's band skips red", 0], ['chief star drawn again', 0]]);
const D = I.data, RED = D.palette.findIndex(p => p.name === D.rules.starColorExcluded);
for (let i = 0; features.length < 400 && i < 200000; i++) {
  const out = WI.sha256(utf8('wz2100-insignia-v1 feature test ' + i)), f = I.features(out), why = [];
  const first = I.stream(out, 'charge').pick(I.data.charges.length);
  if (first !== f.charge) why.push('charge drawn again (blocked)');
  else if (f.charge === 0) {
    const sc = I.schemes[I.stream(out, 'colors').pick(I.schemes.length)];
    if (sc.join() !== [f.fieldColor, f.secondColor, f.chargeColor].join()) why.push('star redraws its colors');
  }
  if (f.charge === 0 && f.band) {
    // the band list as it would be without the star rule: a different pick shows the rule at work
    const all = D.palette.map((p, c) => c).filter(c => ![f.fieldColor, f.secondColor, f.chargeColor].includes(c)
      && D.contrast[c][f.fieldColor] >= D.rules.bandColor.minContrastField);
    if (all.includes(RED) && all[I.stream(out, 'band color').pick(all.length)] !== f.bandColor) why.push("star's band skips red");
  }
  if (I.stream(out, 'chief charge').pick(D.charges.length) !== f.chiefCharge) why.push('chief star drawn again');
  for (const k of ['shape', 'division', 'charge', 'count', 'band', 'bandColor', 'chiefColor', 'chiefCharge', 'fieldColor', 'secondColor', 'chargeColor']) {
    const id = k + '=' + f[k];
    if (!seen.has(id)) { seen.add(id); why.push('first ' + id); }
  }
  const pair = 'scheme=' + [f.fieldColor, f.secondColor, f.chargeColor].join(',');
  if (!seen.has(pair) && features.length < 300) { seen.add(pair); why.push('first ' + pair); }
  const keep = why.filter(w => !need.has(w) || need.get(w) < 8);
  if (!keep.length) continue;
  for (const w of keep) if (need.has(w)) need.set(w, need.get(w) + 1);
  features.push(entry(out, { label: 'SHA-256("wz2100-insignia-v1 feature test ' + i + '")', why: keep.join('; ') }, true));
}
for (const [w, n] of need) if (!n) throw new Error('no vector for: ' + w);

process.stdout.write(JSON.stringify({
  _comment: 'Test vectors for wz2100-insignia-v1. Every implementation must give the same output, features, ' +
    'fingerprint and SVG text, byte for byte ("svgSha256" is SHA-256 of the UTF-8 SVG text). ' +
    '"bits", "describe" and "why" are informational.',
  version: 'wz2100-insignia-v1',
  marks,
  features,
}, null, 1) + '\n');
