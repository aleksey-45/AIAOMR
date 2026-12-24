// Dev-only oracle: read a Guitar Pro 7/8 .gp with alphaTab and print a JSON summary.
// Usage: node read_gp.mjs <file.gp> [--json out.json]
import fs from 'node:fs';
import * as alphaTab from '@coderline/alphatab';

const args = process.argv.slice(2);
if (args.length === 0) {
    console.error('usage: node read_gp.mjs <file.gp> [--json out.json]');
    process.exit(2);
}
const input = args[0];
let jsonOut = null;
for (let i = 1; i < args.length; i++) {
    if (args[i] === '--json' && i + 1 < args.length) {
        jsonOut = args[++i];
    }
}

const data = new Uint8Array(fs.readFileSync(input));
const settings = new alphaTab.Settings();
settings.core.enableLazyLoading = false;
const score = alphaTab.importer.ScoreLoader.loadScoreFromBytes(data, settings);

const tracks = [];
let totalNotes = 0;
let totalTieEndpoints = 0;
let totalSlurRuns = 0;
for (const track of score.tracks) {
    const staves = [];
    for (const staff of track.staves) {
        let notes = 0;
        let tieEndpoints = 0;
        let tieOrigins = 0;
        let tieDestinations = 0;
        let legatoOrigins = 0;
        let slurRuns = 0;
        let barsWithNotes = 0;
        const pitches = new Set();
        for (const bar of staff.bars) {
            let barHasNote = false;
            for (const voice of bar.voices) {
                let inLegatoRun = false;
                for (const beat of voice.beats) {
                    if (beat.isLegatoOrigin) {
                        legatoOrigins++;
                        if (!inLegatoRun) slurRuns++;
                        inLegatoRun = true;
                    } else {
                        inLegatoRun = false;
                    }
                    for (const note of beat.notes) {
                        notes++;
                        barHasNote = true;
                        pitches.add(note.realValue);
                        if (note.tieOrigin) tieEndpoints++;
                        if (note.tieDestination) tieEndpoints++;
                        if (note.isTieOrigin) tieOrigins++;
                        if (note.isTieDestination) tieDestinations++;
                    }
                }
            }
            if (barHasNote) barsWithNotes++;
        }
        totalNotes += notes;
        totalTieEndpoints += tieEndpoints;
        totalSlurRuns += slurRuns;
        staves.push({
            index: staff.index,
            bars: staff.bars.length,
            barsWithNotes,
            notes,
            tieOrigins,
            tieDestinations,
            // ties = tie 端点标记数（origin + destination 两个方向），不是 tie 条数；
            // tieOrigins/tieDestinations 在链完整时各等于 tie 条数。
            ties: tieEndpoints,
            // alphaTab 只读 Legato.origin；连续 origin=true 的一段即一条 slur 链（中间拍也是 origin）。
            legatoOrigins,
            slurRuns,
            minPitch: pitches.size ? Math.min(...pitches) : null,
            maxPitch: pitches.size ? Math.max(...pitches) : null,
            tuning: Array.from(staff.tuning || []),
            isPercussion: !!staff.isPercussion,
            clef: String(staff.bars[0]?.clef ?? ''),
            showTablature: !!staff.showTablature,
            showStandardNotation: !!staff.showStandardNotation,
        });
    }
    tracks.push({
        index: track.index,
        name: track.name,
        staves,
        program: track.playbackInfo ? track.playbackInfo.program : null,
        channel: track.playbackInfo ? track.playbackInfo.primaryChannel : null,
    });
}

const summary = {
    input,
    alphaTabVersion: alphaTab.meta.version,
    title: score.title,
    artist: score.artist,
    masterBars: score.masterBars.length,
    tracks,
    totals: {
        tracks: tracks.length,
        staves: tracks.reduce((n, t) => n + t.staves.length, 0),
        notes: totalNotes,
        // 所有轨/谱表的 tie 端点标记总数（origin + destination），不是 tie 条数。
        ties: totalTieEndpoints,
        slurRuns: totalSlurRuns,
    },
};

const text = JSON.stringify(summary, null, 2);
if (jsonOut) {
    fs.writeFileSync(jsonOut, text);
}
console.log(text);
