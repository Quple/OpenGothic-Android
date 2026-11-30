// soak: a long run of the game without a person, to see whether it grows or slows down with the time. Every minute a line
// "soak N min: ..." with the time of the frames (the mean, the worst one, how many were longer than 50 ms), the memory of the
// process and of the scripts of Ikarus/LeGo, the characters of the world and the new errors of the log. Every 3 minutes the
// hero is put at another way point of the world (other places are loaded), every 10 minutes the time of the world goes on
// by 6 hours (the routines change). At the end "soak: Done ..." with the growth per hour (an unattended run waits for it).
//
//   soak [minutes]       (default 60)
"use strict";

const TeleportEvery = 3;     // minutes
const TimeEvery = 10;        // minutes

function createSoak({ debug, console, world, player }) {
    let run = null;

    function sample() {
        const s = debug.stats();
        return { at: Date.now(), process: s.processMB || 0, priv: s.privateMB || 0, regions: s.scriptRegions || 0,
                 bytes: s.scriptBytes || 0, npcs: s.npcs || 0, callStack: s.callStack || 0 };
    }

    function errorsSince() {
        const r = debug.log(run.serial, 2000);
        let errors = 0;
        if (r && r.lines) for (const [level, text] of r.lines) if (level === 1 && !text.startsWith("[zenkit] in ") && !text.startsWith("[zenkit] -")) errors++;
        run.serial = r ? r.last : run.serial;
        return errors;
    }

    // a fixed choice of the way points (the same run every time): every 37th of the list
    function nextPoint() {
        if (!run.points || run.points.length === 0) return null;
        run.pointAt = (run.pointAt + 37) % run.points.length;
        return run.points[run.pointAt];
    }

    function minute() {
        const m = ++run.minutes;
        const s = sample();
        const f = run.frames;
        const mean = f.count ? f.sum / f.count : 0;
        const errors = errorsSince();
        run.totalErrors += errors;
        run.samples.push({ m, mean, ...s });
        console.log(`soak ${m} min: frame ${mean.toFixed(1)} ms mean, ${f.max.toFixed(0)} ms worst, ${f.slow} over 50 ms, ` +
            `${f.count} frames; process ${s.process.toFixed(0)} MB (private ${s.priv.toFixed(0)} MB); scripts ${s.regions} blocks ` +
            `${(s.bytes / 1048576).toFixed(1)} MB; ${s.npcs} characters; VM frames ${s.callStack}; ${errors} errors; ${world.name()}`);
        run.frames = { sum: 0, count: 0, max: 0, slow: 0 };

        if (m % TeleportEvery === 0) {
            const wp = nextPoint();
            if (wp && player.valid) {
                const ok = player.teleport(wp);
                console.log(`soak - the hero goes to ${wp}${ok ? "" : " (failed)"}`);
            }
        }
        if (m % TimeEvery === 0) {
            const t = world.time();
            world.setTime((t.hour + 6) % 24, t.minute);
            console.log(`soak - the time of the world ${t.hour}:${String(t.minute).padStart(2, "0")} -> ${(t.hour + 6) % 24}:${String(t.minute).padStart(2, "0")}`);
        }
        if (m >= run.length) finish();
    }

    function finish() {
        const r = run;
        run = null;
        const first = r.samples[0], last = r.samples[r.samples.length - 1];
        if (!first || !last) { console.log("soak: Done, no sample"); return; }
        const hours = Math.max(1 / 60, (last.at - first.at) / 3600000);
        const timed = r.samples.filter(x => x.m > 0);
        const early = timed.slice(0, 5), late = timed.slice(-5);
        const avg = (a, k) => a.reduce((x, y) => x + y[k], 0) / Math.max(1, a.length);
        console.log(`soak: Done ${r.minutes} min: process ${first.process.toFixed(0)} -> ${last.process.toFixed(0)} MB ` +
            `(${((last.process - first.process) / hours).toFixed(0)} MB per hour), private ${first.priv.toFixed(0)} -> ${last.priv.toFixed(0)} MB, ` +
            `scripts ${(first.bytes / 1048576).toFixed(1)} -> ${(last.bytes / 1048576).toFixed(1)} MB (${first.regions} -> ${last.regions} blocks), ` +
            `frame ${avg(early, "mean").toFixed(1)} ms in the first 5 min, ${avg(late, "mean").toFixed(1)} ms in the last 5 min, ` +
            `characters ${first.npcs} -> ${last.npcs}, ${r.totalErrors} errors`);
    }

    function tick(e) {
        if (!run) return;
        const dt = e && typeof e.dt === "number" ? e.dt : 0;
        if (dt > 0 && debug.loadState() === 0) {
            run.frames.sum += dt;
            run.frames.count++;
            if (dt > run.frames.max) run.frames.max = dt;
            if (dt > 50) run.frames.slow++;
        }
        if (Date.now() - run.minuteAt >= 60000) {
            run.minuteAt += 60000;
            minute();
        }
    }

    console.registerCommand("soak", ({ args }) => {
        if (args[0] === "stop") { if (run) finish(); return; }
        if (run) { console.log("soak - it is running already (soak stop)"); return; }
        const length = Math.max(1, Number(args[0] || 60));
        let points = [];
        try { points = Array.from(debug.points("", 5000) || []); } catch (e) { points = []; }
        debug.god(true);
        run = { length, minutes: 0, minuteAt: Date.now(), frames: { sum: 0, count: 0, max: 0, slow: 0 }, samples: [],
                serial: debug.log(0, 0).last, totalErrors: 0, points, pointAt: 0 };
        const s = sample();
        run.samples.push({ m: 0, mean: 0, ...s });
        console.log(`soak started: ${length} min, ${points.length} way points, process ${s.process.toFixed(0)} MB, scripts ${(s.bytes / 1048576).toFixed(1)} MB`);
    });

    return { tick };
}

module.exports = { createSoak };
