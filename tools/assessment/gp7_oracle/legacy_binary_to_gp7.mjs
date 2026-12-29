// Dev-only: convert a legacy Guitar Pro binary truth/source to a GP7 container via alphaTab 1.9.0.
// Usage: node tools/assessment/gp7_oracle/legacy_binary_to_gp7.mjs <legacy-binary> <out.gp>
//
// alphaTab's legacy importer reads the old binary; Gp7Exporter writes VERSION=7.0 with
// GPIF GPVersion=8.1.3. This was validated for the Phase 3 truth migration (2026-12-24):
// 18/18 target files convert; alphaTab-level note/tie/hammer/slide/legato signatures and
// the pure-Python truth readers match the old PyGuitarPro truth (Phase 3 migration evidence;
// see docs/archive/plan/20261224_guitarpro_gp7_migration.md). Guitar Pro itself is unverified.
import fs from 'node:fs';
import path from 'node:path';
import * as alphaTab from '@coderline/alphatab';

const [input, output] = process.argv.slice(2);
if (!input || !output) {
    console.error(
        'usage: node tools/assessment/gp7_oracle/legacy_binary_to_gp7.mjs <legacy-binary> <out.gp>');
    process.exit(2);
}
const data = new Uint8Array(fs.readFileSync(input));
const settings = new alphaTab.Settings();
settings.core.enableLazyLoading = false;
const score = alphaTab.importer.ScoreLoader.loadScoreFromBytes(data, settings);
const exporter = new alphaTab.exporter.Gp7Exporter();
const out = exporter.export(score, settings);
fs.mkdirSync(path.dirname(path.resolve(output)), { recursive: true });
fs.writeFileSync(output, out);
console.log(JSON.stringify({
    input,
    output,
    bytes: out.length,
    alphaTabVersion: alphaTab.meta.version,
    tracks: score.tracks.length,
    masterBars: score.masterBars.length,
}));
