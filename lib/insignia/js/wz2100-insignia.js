// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

/* Reference implementation of wz2100-insignia-v1, the identity mark Warzone 2100 draws for a player's ID.
 *
 * The specification is ../spec/wz2100-insignia-v1.md, and the tables are in ../data/insignia-v1.json, which the
 * game's C++ implementation loads too. The two implementations produce the same features and the same SVG text,
 * byte for byte, for every input (see ../test/vectors-v1.json).
 *
 *   const I = WZInsignia.create(require('../data/insignia-v1.json'));
 *   const input = I.markInput(id);                         // Uint8Array: the 33-byte ID
 *   const out = await deriveArgon2id(input, I.argon2id);   // 32 bytes, from any Argon2id implementation
 *   const f = I.features(out);
 *   const svg = I.svg(f, { size: 64 });
 *   const fp = I.fingerprint(out);                         // "JVLW BBYM DJXQ"
 *
 * Argon2id itself is not in this file. argon2.js (next to it) is a plain JavaScript implementation that is slow but
 * needs nothing else.
 *
 * No dependencies. Works in browsers and in Node.
 */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.WZInsignia = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  // ---- SHA-256 ---------------------------------------------------------------------------------
  const K = new Uint32Array([
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
    0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
    0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
    0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2]);
  function sha256(msg) {
    const l = msg.length, nb = ((l + 9 + 63) >> 6) << 6, m = new Uint8Array(nb);
    m.set(msg); m[l] = 0x80;
    const bits = l * 8;
    m[nb - 4] = bits >>> 24; m[nb - 3] = (bits >>> 16) & 255; m[nb - 2] = (bits >>> 8) & 255; m[nb - 1] = bits & 255;
    m[nb - 5] = Math.floor(bits / 2 ** 32) & 255;
    const H = new Uint32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
    const W = new Uint32Array(64);
    const r = (x, n) => (x >>> n) | (x << (32 - n));
    for (let o = 0; o < nb; o += 64) {
      for (let i = 0; i < 16; i++) W[i] = (m[o + 4 * i] << 24) | (m[o + 4 * i + 1] << 16) | (m[o + 4 * i + 2] << 8) | m[o + 4 * i + 3];
      for (let i = 16; i < 64; i++) {
        const s0 = r(W[i - 15], 7) ^ r(W[i - 15], 18) ^ (W[i - 15] >>> 3), s1 = r(W[i - 2], 17) ^ r(W[i - 2], 19) ^ (W[i - 2] >>> 10);
        W[i] = (W[i - 16] + s0 + W[i - 7] + s1) | 0;
      }
      let [a, b, c, d, e, f, g, h] = H;
      for (let i = 0; i < 64; i++) {
        const t1 = (h + (r(e, 6) ^ r(e, 11) ^ r(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + W[i]) | 0;
        const t2 = ((r(a, 2) ^ r(a, 13) ^ r(a, 22)) + ((a & b) ^ (a & c) ^ (b & c))) | 0;
        h = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
      }
      H[0] += a; H[1] += b; H[2] += c; H[3] += d; H[4] += e; H[5] += f; H[6] += g; H[7] += h;
    }
    const out = new Uint8Array(32);
    for (let i = 0; i < 8; i++) {
      out[4 * i] = H[i] >>> 24; out[4 * i + 1] = (H[i] >>> 16) & 255; out[4 * i + 2] = (H[i] >>> 8) & 255; out[4 * i + 3] = H[i] & 255;
    }
    return out;
  }

  const ascii = s => Uint8Array.from(s, c => {
    const x = c.charCodeAt(0);
    if (x > 0x7e) throw new Error('not ASCII: ' + s);
    return x;
  });
  const hex = b => Array.from(b, x => x.toString(16).padStart(2, '0')).join('');

  // A layer's stream: block i is SHA-256(output || tag || layer || i as 4 bytes big-endian), read most significant
  // bit first. A choice among n reads ceil(log2(n)) bits and reads again while the value is n or more.
  function Stream(output, tag, layer) {
    const prefix = ascii(tag + layer), blocks = [];
    let pos = 0;
    const block = b => {
      while (blocks.length <= b) {
        const i = blocks.length, m = new Uint8Array(output.length + prefix.length + 4);
        m.set(output); m.set(prefix, output.length);
        m[m.length - 4] = i >>> 24; m[m.length - 3] = (i >>> 16) & 255; m[m.length - 2] = (i >>> 8) & 255; m[m.length - 1] = i & 255;
        blocks.push(sha256(m));
      }
      return blocks[b];
    };
    const bit = () => { const i = pos++; return (block(i >> 8)[(i & 255) >> 3] >> (7 - (i & 7))) & 1; };
    return {
      pick(n) {
        if (!(n >= 1)) throw new Error('empty choice');
        if (n === 1) return 0;
        let k = 0;
        while ((1 << k) < n) k++;
        for (;;) {
          let v = 0;
          for (let i = 0; i < k; i++) v = v * 2 + bit();
          if (v < n) return v;
        }
      },
    };
  }

  function create(data) {
    if (data.version !== 'wz2100-insignia-v1') throw new Error('unsupported data version ' + data.version);
    const P = data.palette, C = data.contrast, R = data.rules;
    const index = (list, name) => { const i = list.findIndex(x => x.name === name); if (i < 0) throw new Error('unknown ' + name); return i; };
    const ids = P.map((x, i) => i);
    const salt = ascii(data.argon2id.salt);
    if (salt.length !== 16) throw new Error('the salt must be 16 bytes');

    // every valid (field, second, charge) color scheme, in a fixed order
    const schemes = [];
    for (const t1 of ids) {
      for (const t2 of ids.filter(i => i !== t1 && C[i][t1] >= R.secondColor.minContrastField)) {
        const ok3 = ids.filter(i => i !== t1 && i !== t2 && C[i][t1] >= R.chargeColor.minContrastField && C[i][t2] >= R.chargeColor.minContrastSecond);
        if (!ok3.length) throw new Error('no charge color for a scheme');
        for (const t3 of ok3) schemes.push([t1, t2, t3]);
      }
    }
    const STAR_RED = index(P, R.starColorExcluded), STAR = index(data.charges, 'Star');
    const starSchemes = schemes.filter(s => !s.includes(STAR_RED));
    // the colors a band or a chief may take, by field (and scheme and charge, for the band). A star's band is never
    // red. The data never leaves a list empty.
    const bandColors = (t1, t2, t3, charge) => ids.filter(i => i !== t1 && i !== t2 && i !== t3 && C[i][t1] >= R.bandColor.minContrastField
      && !(charge === STAR && i === STAR_RED));
    const chiefColors = t1 => ids.filter(i => i !== t1 && C[i][t1] >= R.chiefColor.minContrastField);
    for (const [t1, t2, t3] of schemes) if (!bandColors(t1, t2, t3, -1).length || !chiefColors(t1).length) throw new Error('empty color list');
    for (const [t1, t2, t3] of starSchemes) if (!bandColors(t1, t2, t3, STAR).length) throw new Error('empty color list');
    const blocked = R.blocked.map(b => {
      const charge = index(data.charges, b.charge);
      if (b.anyColor !== undefined) { const c = index(P, b.anyColor); return f => f.charge === charge && [f.fieldColor, f.secondColor, f.chargeColor].includes(c); }
      const divs = b.division.map(d => index(data.divisions, d));
      return f => f.charge === charge && divs.includes(f.division);
    });

    function markInput(id) {
      if (!(id instanceof Uint8Array) || id.length !== 33) throw new Error('an ID is 33 bytes');
      return Uint8Array.from(id);
    }
    // the settings for argon2.js (WZARGON.argon2id). Other implementations take the same values
    const argon2id = input => ({ password: input, salt, passes: data.argon2id.passes, memKiB: data.argon2id.memoryKiB, lanes: data.argon2id.lanes, tagLength: data.argon2id.outputBytes });

    function features(output) {
      if (!(output instanceof Uint8Array) || output.length !== 32) throw new Error('an Argon2id output is 32 bytes');
      const L = layer => Stream(output, data.streamTag, layer);
      const f = {};
      f.shape = L('shape').pick(data.shapes.length);
      f.division = L('division').pick(data.divisions.length);
      const rc = L('charge');
      f.charge = rc.pick(data.charges.length);
      // one even pick among the valid schemes. For a star the stream draws again until the scheme has no red.
      const rs = L('colors');
      let s = schemes[rs.pick(schemes.length)];
      if (f.charge === STAR) while (s.includes(STAR_RED)) s = schemes[rs.pick(schemes.length)];
      [f.fieldColor, f.secondColor, f.chargeColor] = s;
      while (blocked.some(b => b(f))) f.charge = rc.pick(data.charges.length);
      f.count = L('count').pick(data.arrangements.length);
      const rn = L('notches');
      f.notches = data.notches.map(() => rn.pick(2));
      f.band = L('band').pick(data.bands.length + 1);
      f.bandColor = -1;
      if (f.band) {
        const ok = bandColors(f.fieldColor, f.secondColor, f.chargeColor, f.charge);
        f.bandColor = ok[L('band color').pick(ok.length)];
      }
      const ok = chiefColors(f.fieldColor);
      f.chiefColor = ok[L('chief color').pick(ok.length)];
      // a star in a red chief draws again, like a star on a red field
      const rh = L('chief charge');
      f.chiefCharge = rh.pick(data.charges.length);
      while (f.chiefCharge === STAR && f.chiefColor === STAR_RED) f.chiefCharge = rh.pick(data.charges.length);
      return f;
    }

    // log2 of the number of choices each feature had, summed: what grinding identities must match for this mark
    function bits(f) {
      const lg = Math.log2;
      let b = lg(data.shapes.length) + lg(data.divisions.length) + lg(data.charges.length);
      b += lg(f.charge === STAR ? starSchemes.length : schemes.length);
      b += lg(data.arrangements.length) + data.notches.length + lg(data.bands.length + 1);
      if (f.band) b += lg(bandColors(f.fieldColor, f.secondColor, f.chargeColor, f.charge).length);
      return b + lg(chiefColors(f.fieldColor).length) + lg(data.charges.length - (f.chiefColor === STAR_RED ? 1 : 0));
    }

    function fingerprint(output) {
      const A = data.fingerprint.alphabet;
      let s = '';
      for (let i = 0; i < 6; i++) s += A[output[i] >> 4] + A[output[i] & 15];
      const g = data.fingerprint.groups, parts = [];
      let at = 0;
      for (const n of g) { parts.push(s.slice(at, at + n)); at += n; }
      return parts.join(' ');
    }

    function svg(f, opts = {}) {
      const size = opts.size === undefined ? 64 : opts.size, id = opts.id === undefined ? 'wzi' : opts.id;
      if (!Number.isInteger(size) || size < 1) throw new Error('size is a positive whole number');
      if (!/^[A-Za-z][A-Za-z0-9_-]*$/.test(id)) throw new Error('id must be a plain XML name');
      const D = data.drawing, shape = data.shapes[f.shape].path, ol = D.outline;
      const c1 = P[f.fieldColor].hex, c2 = P[f.secondColor].hex, c3 = P[f.chargeColor].hex;
      let s = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 64 64" width="${size}" height="${size}">`;
      s += `<defs><clipPath id="${id}"><path d="${shape}"/></clipPath>`;
      s += `<linearGradient id="${id}g" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#fff" stop-opacity=".16"/>` +
        `<stop offset=".5" stop-color="#fff" stop-opacity="0"/><stop offset="1" stop-color="#000" stop-opacity=".22"/></linearGradient></defs>`;
      data.notches.forEach((n, i) => {
        const on = f.notches[i];
        s += `<line x1="${n.x1}" y1="${n.y1}" x2="${n.x2}" y2="${n.y2}" stroke="${on ? D.notchOn : D.notchOff}" stroke-width="${on ? D.notchOnWidth : D.notchOffWidth}"/>`;
      });
      s += `<g transform="${D.outer}"><path d="${shape}" fill="${D.bezel}"/>`;
      s += `<g transform="${D.inner}"><path d="${shape}" fill="${c1}" stroke="${ol}" stroke-width="1.4"/>`;
      const div = data.divisions[f.division].path;
      if (div) s += `<path d="${div}" fill="${c2}" clip-path="url(#${id})" stroke="${ol}" stroke-width="1.6" stroke-linejoin="miter"/>`;
      if (f.band) s += `<path d="${data.bands[f.band - 1].path}" fill="${P[f.bandColor].hex}" stroke="${ol}" stroke-width="1.6" clip-path="url(#${id})"/>`;
      const cc = P[f.chiefColor];
      s += `<path d="${D.chief}" fill="${cc.hex}" stroke="${ol}" stroke-width="1.6" stroke-linejoin="miter" clip-path="url(#${id})"/>`;
      s += `<path d="${data.charges[f.chiefCharge].path}" transform="${D.chiefCharge}" fill="${cc.ink}"/>`;
      s += `<path d="${shape}" fill="url(#${id}g)"/>`;
      const ch = data.charges[f.charge].path;
      for (const a of data.arrangements[f.count].charges) {
        s += `<path d="${ch}" transform="${a.shadow}" fill="#000" fill-opacity=".45"/>`;
        s += `<path d="${ch}" transform="${a.transform}" fill="${c3}" stroke="${ol}" stroke-width="${a.strokeWidth}" stroke-linejoin="round" paint-order="stroke"/>`;
      }
      s += `</g><path d="${shape}" fill="none" stroke="#fff" stroke-opacity=".5" stroke-width="1.1"/></g></svg>`;
      return s;
    }

    // An English description, for screen readers and logs. Not part of the derivation, and its wording may change.
    function describe(f) {
      const lc = i => P[i].name.toLowerCase(), an = w => (/^[aeiou]/.test(w) ? 'an ' : 'a ') + w;
      const cnt = ['one', 'two', 'three', 'four'][f.count];
      let d = `${P[f.fieldColor].name} ${data.shapes[f.shape].name.toLowerCase()}`;
      if (data.divisions[f.division].path) d += `, ${data.divisions[f.division].name.toLowerCase()} ${lc(f.secondColor)}`;
      if (f.band) d += `, ${an(lc(f.bandColor))} ${data.bands[f.band - 1].name.toLowerCase()}`;
      d += `, ${cnt} ${lc(f.chargeColor)} ${data.charges[f.charge].name.toLowerCase()}${f.count ? 's' : ''}`;
      d += `, ${lc(f.chiefColor)} chief with ${an(data.charges[f.chiefCharge].name.toLowerCase())}`;
      return d;
    }

    // a layer's stream, for tests that need to see a draw before a rule replaced it
    const stream = (output, layer) => Stream(output, data.streamTag, layer);

    return { data, schemes, markInput, argon2id, features, bits, fingerprint, svg, describe, stream };
  }

  // base64 (standard or URL-safe, padding optional) to bytes
  function fromBase64(s) {
    const A = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
    s = String(s).trim().replace(/-/g, '+').replace(/_/g, '/').replace(/=+$/, '');
    if (!/^[A-Za-z0-9+/]*$/.test(s) || s.length % 4 === 1) throw new Error('not base64');
    const out = [];
    let acc = 0, n = 0;
    for (const c of s) { acc = (acc << 6) | A.indexOf(c); n += 6; if (n >= 8) { n -= 8; out.push((acc >> n) & 255); } }
    return Uint8Array.from(out);
  }

  return { create, sha256, hex, fromBase64 };
});
