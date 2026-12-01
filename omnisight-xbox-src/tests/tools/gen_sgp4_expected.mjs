// Writes tests/fixtures/sgp4_expected.tsv: positions from satellite.js (the
// library the web client propagates with) for the TLE fixtures, so the C++
// propagator can be checked against it.
//
//   cd ../omnisight-web-src && node ../omnisight-xbox-src/tests/tools/gen_sgp4_expected.mjs
//
// Resolves satellite.js from the web client's node_modules (run from there).
import { readFileSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const require = createRequire(path.join(process.cwd(), 'package.json'));
const satellite = require('satellite.js');
const fixtures = path.join(here, '..', 'fixtures');

const rows = ['#group\tnorad\tminutes\trx\try\trz\tvx\tvy\tvz'];
for (const group of ['stations', 'gps-ops']) {
  const lines = readFileSync(path.join(fixtures, 'tle', `${group}.tle`), 'utf8').split(/\r?\n/).filter((l) => l.trim());
  for (let i = 0; i + 2 < lines.length; i += 3) {
    const rec = satellite.twoline2satrec(lines[i + 1], lines[i + 2]);
    for (const minutes of [0, 7.5, 360, 1440, -720, 4320]) {
      const out = satellite.sgp4(rec, minutes);
      if (!out || !out.position) continue;
      const { position: p, velocity: v } = out;
      rows.push([group, lines[i + 1].slice(2, 7).trim(), minutes, p.x, p.y, p.z, v.x, v.y, v.z].join('\t'));
    }
  }
}
// Sidereal time at a few instants, as satellite.js computes it.
for (const iso of ['2026-12-01T00:00:00Z', '2026-06-21T12:34:56Z', '2030-01-01T00:00:00Z']) {
  const date = new Date(iso);
  rows.push(['gmst', date.getTime(), 0, satellite.gstime(date), 0, 0, 0, 0, 0].join('\t'));
}
writeFileSync(path.join(fixtures, 'sgp4_expected.tsv'), rows.join('\n') + '\n');
console.log(`${rows.length - 1} rows`);
