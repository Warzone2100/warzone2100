// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026  Warzone 2100 Project (https://github.com/Warzone2100)

/* Argon2id (RFC 9106, version 0x13) and BLAKE2b in plain JavaScript, no WebAssembly.
 * Slower than a WebAssembly or native build, but it runs anywhere and needs nothing else.
 *
 *   const tag = WZARGON.argon2id({ password, salt, secret?, ad?, passes, memKiB, lanes, tagLength });  // Uint8Array
 *
 * 64-bit words are kept as pairs of 32-bit halves (lo, hi) in Uint32Arrays.
 */
(function (root) {
  'use strict';

  // ---------------- BLAKE2b ----------------
  const IV = new Uint32Array([0xf3bcc908, 0x6a09e667, 0x84caa73b, 0xbb67ae85, 0xfe94f82b, 0x3c6ef372, 0x5f1d36f1, 0xa54ff53a,
    0xade682d1, 0x510e527f, 0x2b3e6c1f, 0x9b05688c, 0xfb41bd6b, 0x1f83d9ab, 0x137e2179, 0x5be0cd19]);
  const SIGMA = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15], [14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3],
    [11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4], [7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8],
    [9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13], [2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9],
    [12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11], [13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10],
    [6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5], [10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0]];
  const v = new Uint32Array(32), mw = new Uint32Array(32);
  function add64(a, b) { const lo = v[a] + v[b]; v[a + 1] = v[a + 1] + v[b + 1] + (lo >= 0x100000000 ? 1 : 0); v[a] = lo; }
  function addm(a, x, y) { const lo = v[a] + x; v[a + 1] = v[a + 1] + y + (lo >= 0x100000000 ? 1 : 0); v[a] = lo; }
  function B2G(a, b, c, d, ix, iy) {
    const x0 = mw[ix], x1 = mw[ix + 1], y0 = mw[iy], y1 = mw[iy + 1];
    add64(a, b); addm(a, x0, x1);
    let xl = v[d] ^ v[a], xh = v[d + 1] ^ v[a + 1]; v[d] = xh; v[d + 1] = xl;                       // rotr 32
    add64(c, d);
    xl = v[b] ^ v[c]; xh = v[b + 1] ^ v[c + 1]; v[b] = (xl >>> 24) ^ (xh << 8); v[b + 1] = (xh >>> 24) ^ (xl << 8); // rotr 24
    add64(a, b); addm(a, y0, y1);
    xl = v[d] ^ v[a]; xh = v[d + 1] ^ v[a + 1]; v[d] = (xl >>> 16) ^ (xh << 16); v[d + 1] = (xh >>> 16) ^ (xl << 16); // rotr 16
    add64(c, d);
    xl = v[b] ^ v[c]; xh = v[b + 1] ^ v[c + 1]; v[b] = (xh >>> 31) ^ (xl << 1); v[b + 1] = (xl >>> 31) ^ (xh << 1);   // rotr 63
  }
  function compress(ctx, last) {
    for (let i = 0; i < 16; i++) { v[i] = ctx.h[i]; v[i + 16] = IV[i]; }
    v[24] ^= ctx.t; v[25] ^= ctx.t / 0x100000000;
    if (last) { v[28] = ~v[28]; v[29] = ~v[29]; }
    for (let i = 0; i < 32; i++) mw[i] = ctx.b[4 * i] ^ (ctx.b[4 * i + 1] << 8) ^ (ctx.b[4 * i + 2] << 16) ^ (ctx.b[4 * i + 3] << 24);
    for (let i = 0; i < 12; i++) {
      const s = SIGMA[i % 10];
      B2G(0, 8, 16, 24, s[0] * 2, s[1] * 2); B2G(2, 10, 18, 26, s[2] * 2, s[3] * 2); B2G(4, 12, 20, 28, s[4] * 2, s[5] * 2); B2G(6, 14, 22, 30, s[6] * 2, s[7] * 2);
      B2G(0, 10, 20, 30, s[8] * 2, s[9] * 2); B2G(2, 12, 22, 24, s[10] * 2, s[11] * 2); B2G(4, 14, 16, 26, s[12] * 2, s[13] * 2); B2G(6, 8, 18, 28, s[14] * 2, s[15] * 2);
    }
    for (let i = 0; i < 16; i++) ctx.h[i] = ctx.h[i] ^ v[i] ^ v[i + 16];
  }
  function b2init(outlen) {
    const ctx = { b: new Uint8Array(128), h: new Uint32Array(16), t: 0, c: 0, outlen };
    for (let i = 0; i < 16; i++) ctx.h[i] = IV[i];
    ctx.h[0] ^= 0x01010000 ^ outlen;
    return ctx;
  }
  function b2update(ctx, input) {
    for (let i = 0; i < input.length; i++) {
      if (ctx.c === 128) { ctx.t += ctx.c; compress(ctx, false); ctx.c = 0; }
      ctx.b[ctx.c++] = input[i];
    }
  }
  function b2final(ctx) {
    ctx.t += ctx.c;
    while (ctx.c < 128) ctx.b[ctx.c++] = 0;
    compress(ctx, true);
    const out = new Uint8Array(ctx.outlen);
    for (let i = 0; i < ctx.outlen; i++) out[i] = ctx.h[i >> 2] >> (8 * (i & 3));
    return out;
  }
  function blake2b(input, outlen = 64) { const c = b2init(outlen); b2update(c, input); return b2final(c); }

  // ---------------- Argon2 ----------------
  const le32 = n => new Uint8Array([n & 255, (n >>> 8) & 255, (n >>> 16) & 255, (n >>> 24) & 255]);
  function cat(...parts) { let n = 0; parts.forEach(p => { n += p.length; }); const o = new Uint8Array(n); let k = 0; parts.forEach(p => { o.set(p, k); k += p.length; }); return o; }
  // H': variable-length hash
  function Hprime(T, X) {
    const inp = cat(le32(T), X);
    if (T <= 64) return blake2b(inp, T);
    const out = new Uint8Array(T), r = Math.ceil(T / 32) - 2;
    let V = blake2b(inp, 64); out.set(V.subarray(0, 32), 0);
    for (let i = 1; i < r; i++) { V = blake2b(V, 64); out.set(V.subarray(0, 32), i * 32); }
    V = blake2b(V, T - 32 * r); out.set(V, 32 * r);
    return out;
  }

  // block compression G on 256 32-bit words (128 64-bit words), using the BlaMka multiply
  const R = new Uint32Array(256), Z = new Uint32Array(256);
  function fBlaMka(x, a, b) {
    // x[a] = x[a] + x[b] + 2 * lo32(x[a]) * lo32(x[b])   (64-bit)
    const al = x[a], bl = x[b];
    // 32x32 -> 64 multiply via 16-bit pieces
    const a0 = al & 0xffff, a1 = al >>> 16, b0 = bl & 0xffff, b1 = bl >>> 16;
    const p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    const mid = (p00 >>> 16) + (p01 & 0xffff) + (p10 & 0xffff);
    let mlo = ((mid & 0xffff) << 16 | (p00 & 0xffff)) >>> 0;
    let mhi = (p11 + (p01 >>> 16) + (p10 >>> 16) + (mid >>> 16)) >>> 0;
    // times 2
    mhi = ((mhi << 1) | (mlo >>> 31)) >>> 0; mlo = (mlo << 1) >>> 0;
    let lo = x[a] + x[b], hi = x[a + 1] + x[b + 1] + (lo >= 0x100000000 ? 1 : 0); lo >>>= 0;
    const lo2 = lo + mlo; hi = hi + mhi + (lo2 >= 0x100000000 ? 1 : 0);
    x[a] = lo2; x[a + 1] = hi;
  }
  function rot(x, d, a, n) { // x[d] = rotr64(x[d] ^ x[a], n)
    const l = x[d] ^ x[a], h = x[d + 1] ^ x[a + 1];
    if (n === 32) { x[d] = h; x[d + 1] = l; }
    else if (n < 32) { x[d] = (l >>> n) | (h << (32 - n)); x[d + 1] = (h >>> n) | (l << (32 - n)); }
    else { const m = n - 32; x[d] = (h >>> m) | (l << (32 - m)); x[d + 1] = (l >>> m) | (h << (32 - m)); }
  }
  function GB(x, a, b, c, d) {
    fBlaMka(x, a, b); rot(x, d, a, 32);
    fBlaMka(x, c, d); rot(x, b, c, 24);
    fBlaMka(x, a, b); rot(x, d, a, 16);
    fBlaMka(x, c, d); rot(x, b, c, 63);
  }
  // P on 16 64-bit words given by word indices (each idx is a 64-bit word number)
  function P(x, i) { // i: array of 16 word indices
    const w = k => i[k] * 2;
    GB(x, w(0), w(4), w(8), w(12)); GB(x, w(1), w(5), w(9), w(13)); GB(x, w(2), w(6), w(10), w(14)); GB(x, w(3), w(7), w(11), w(15));
    GB(x, w(0), w(5), w(10), w(15)); GB(x, w(1), w(6), w(11), w(12)); GB(x, w(2), w(7), w(8), w(13)); GB(x, w(3), w(4), w(9), w(14));
  }
  const ROWS = [], COLS = [];
  for (let r = 0; r < 8; r++) { const a = []; for (let k = 0; k < 16; k++) a.push(16 * r + k); ROWS.push(a); }
  for (let c = 0; c < 8; c++) { const a = []; for (let r = 0; r < 8; r++) { a.push(16 * r + 2 * c, 16 * r + 2 * c + 1); } COLS.push(a); }
  // out = G(X, Y) (xor out's old value in too when `xor`)
  function G(mem, xo, yo, oo, xor) {
    for (let k = 0; k < 256; k++) { R[k] = mem[xo + k] ^ mem[yo + k]; Z[k] = R[k]; }
    for (let r = 0; r < 8; r++) P(Z, ROWS[r]);
    for (let c = 0; c < 8; c++) P(Z, COLS[c]);
    if (xor) for (let k = 0; k < 256; k++) mem[oo + k] ^= Z[k] ^ R[k];
    else for (let k = 0; k < 256; k++) mem[oo + k] = Z[k] ^ R[k];
  }

  function argon2id({ password, salt, secret = new Uint8Array(0), ad = new Uint8Array(0), passes = 2, memKiB = 32768, lanes = 1, tagLength = 32 }) {
    const TYPE = 2, VERSION = 0x13;
    const H0 = blake2b(cat(le32(lanes), le32(tagLength), le32(memKiB), le32(passes), le32(VERSION), le32(TYPE),
      le32(password.length), password, le32(salt.length), salt, le32(secret.length), secret, le32(ad.length), ad), 64);
    let blocks = Math.max(memKiB, 8 * lanes);
    const segLen = Math.floor(blocks / (lanes * 4)); blocks = segLen * lanes * 4;
    const laneLen = segLen * 4;
    const mem = new Uint32Array(blocks * 256); // 1 KiB per block
    const B = (l, j) => (l * laneLen + j) * 256;
    const put = (off, bytes) => { for (let k = 0; k < 256; k++) mem[off + k] = bytes[4 * k] | (bytes[4 * k + 1] << 8) | (bytes[4 * k + 2] << 16) | (bytes[4 * k + 3] << 24); };
    for (let l = 0; l < lanes; l++) { put(B(l, 0), Hprime(1024, cat(H0, le32(0), le32(l)))); put(B(l, 1), Hprime(1024, cat(H0, le32(1), le32(l)))); }

    // scratch blocks for data-independent addressing: zero, input, address (kept outside `mem`)
    const scratch = new Uint32Array(256 * 3), ZERO = 0, INP = 256, ADDR = 512;
    const Gs = (xo, yo, oo) => { // G over the scratch array
      for (let k = 0; k < 256; k++) { R[k] = scratch[xo + k] ^ scratch[yo + k]; Z[k] = R[k]; }
      for (let r = 0; r < 8; r++) P(Z, ROWS[r]);
      for (let c = 0; c < 8; c++) P(Z, COLS[c]);
      for (let k = 0; k < 256; k++) scratch[oo + k] = Z[k] ^ R[k];
    };
    const nextAddresses = () => { scratch[INP + 12] = scratch[INP + 12] + 1; Gs(ZERO, INP, ADDR); Gs(ZERO, ADDR, ADDR); };

    for (let pass = 0; pass < passes; pass++) {
      for (let slice = 0; slice < 4; slice++) {
        for (let lane = 0; lane < lanes; lane++) {
          const indep = pass === 0 && slice < 2;
          if (indep) {
            scratch.fill(0);
            scratch[INP + 0] = pass; scratch[INP + 2] = lane; scratch[INP + 4] = slice; scratch[INP + 6] = blocks; scratch[INP + 8] = passes; scratch[INP + 10] = TYPE;
          }
          let start = 0;
          if (pass === 0 && slice === 0) { start = 2; if (indep) nextAddresses(); }
          let cur = lane * laneLen + slice * segLen + start;
          let prev = cur % laneLen === 0 ? cur + laneLen - 1 : cur - 1;
          for (let idx = start; idx < segLen; idx++, cur++, prev++) {
            if (cur % laneLen === 1) prev = cur - 1;
            let rlo, rhi;
            if (indep) {
              if (idx % 128 === 0) nextAddresses();
              rlo = scratch[ADDR + 2 * (idx % 128)]; rhi = scratch[ADDR + 2 * (idx % 128) + 1];
            } else { rlo = mem[prev * 256]; rhi = mem[prev * 256 + 1]; }
            let refLane = rhi % lanes;
            if (pass === 0 && slice === 0) refLane = lane;
            const same = refLane === lane;
            let area;
            if (pass === 0) {
              if (slice === 0) area = idx - 1;
              else if (same) area = slice * segLen + idx - 1;
              else area = slice * segLen + (idx === 0 ? -1 : 0);
            } else {
              if (same) area = laneLen - segLen + idx - 1;
              else area = laneLen - segLen + (idx === 0 ? -1 : 0);
            }
            // relative = area - 1 - (area * (rlo^2 >> 32) >> 32), in exact 32-bit pieces
            const xx = mulhi(rlo, rlo);
            const y = mulhi(area >>> 0, xx);
            const rel = area - 1 - y;
            const startPos = pass !== 0 ? (slice === 3 ? 0 : (slice + 1) * segLen) : 0;
            const abs = (startPos + rel) % laneLen;
            const refOff = (refLane * laneLen + abs) * 256;
            G(mem, prev * 256, refOff, cur * 256, pass > 0);
          }
        }
      }
    }
    const C = new Uint32Array(256);
    for (let l = 0; l < lanes; l++) { const o = B(l, laneLen - 1); for (let k = 0; k < 256; k++) C[k] ^= mem[o + k]; }
    const cb = new Uint8Array(1024);
    for (let k = 0; k < 256; k++) { cb[4 * k] = C[k] & 255; cb[4 * k + 1] = (C[k] >>> 8) & 255; cb[4 * k + 2] = (C[k] >>> 16) & 255; cb[4 * k + 3] = (C[k] >>> 24) & 255; }
    return Hprime(tagLength, cb);
  }
  // high 32 bits of a 32x32-bit product, exactly
  function mulhi(a, b) {
    const a0 = a & 0xffff, a1 = a >>> 16, b0 = b & 0xffff, b1 = b >>> 16;
    const p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    const mid = (p00 >>> 16) + (p01 & 0xffff) + (p10 & 0xffff);
    return (p11 + (p01 >>> 16) + (p10 >>> 16) + (mid >>> 16)) >>> 0;
  }

  root.WZARGON = { argon2id, blake2b };
  if (typeof module === 'object' && module.exports) module.exports = root.WZARGON;
})(typeof self !== 'undefined' ? self : globalThis);
