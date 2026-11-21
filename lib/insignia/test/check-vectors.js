// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

// Checks the reference library against vectors-v1.json:
//   node lib/insignia/test/check-vectors.js [--argon2]
// With --argon2 it also runs Argon2id in plain JavaScript for every mark, which takes several minutes.
'use strict';
const path = require('path');
const WI = require(path.join(__dirname, '../js/wz2100-insignia.js'));
const I = WI.create(require(path.join(__dirname, '../data/insignia-v1.json')));
const V = require(path.join(__dirname, 'vectors-v1.json'));
const withArgon2 = process.argv.includes('--argon2'), A = withArgon2 ? require(path.join(__dirname, '../js/argon2.js')) : null;

const bytes = h => Uint8Array.from(Buffer.from(h, 'hex'));
const utf8 = s => new TextEncoder().encode(s);
let failed = 0;
const expect = (ok, what) => { if (!ok) { failed++; console.log('FAIL', what); } };
const order = ['shape', 'division', 'charge', 'fieldColor', 'secondColor', 'chargeColor', 'count', 'notches', 'band', 'bandColor', 'chiefColor', 'chiefCharge'];
const same = (a, b) => JSON.stringify(order.map(k => a[k])) === JSON.stringify(order.map(k => b[k]));

for (const m of V.marks) {
  const input = I.markInput(WI.fromBase64(m.id));
  expect(WI.hex(input) === m.input, `input of ${m.label}`);
  if (A) expect(WI.hex(A.argon2id(I.argon2id(input))) === m.output, `Argon2id of ${m.label}`);
  expect(I.fingerprint(bytes(m.output)) === m.fingerprint, `fingerprint of ${m.label}`);
  const f = I.features(bytes(m.output));
  expect(same(f, m.features), `features of ${m.label}`);
  expect(I.svg(f) === m.svg, `SVG of ${m.label}`);
}
for (const e of V.features) {
  const f = I.features(bytes(e.output));
  expect(same(f, e.features), `features of ${e.label}`);
  expect(WI.hex(WI.sha256(utf8(I.svg(f)))) === e.svgSha256, `SVG of ${e.label}`);
}
console.log(failed ? `${failed} failed` : `ok: ${V.marks.length} marks, ${V.features.length} feature vectors`);
process.exitCode = failed ? 1 : 0;
