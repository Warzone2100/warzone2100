# Identity marks (wz2100-insignia)

The badge the game draws for a player's ID, and the fingerprint shown beside it.

- `spec/wz2100-insignia-v1.md`: the specification.
- `data/insignia-v1.json`: palettes, paths, geometry and rules. The C++ and JavaScript implementations both load it.
- `js/wz2100-insignia.js`: the JavaScript reference library (features, SVG, fingerprint), and `js/argon2.js`, a
  plain JavaScript Argon2id.
- `test/vectors-v1.json`: test vectors. `node test/check-vectors.js` checks the JavaScript library against them,
  and `test/make-vectors.js` writes them.

The files in `js/`, `data/`, `spec/` and `test/` are GPL-3.0-or-later, so the library can be used outside the game.
