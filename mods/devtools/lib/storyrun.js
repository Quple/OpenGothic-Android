// storyrun: the main story of CoM step by step with the story helpers of the mod (STORYHELPER_MAINSTORYLINE_CHAPTERk_N: each
// one sets the quests, the items and the dialogs up to a point of the story and puts the hero there). After a step the game runs
// for some seconds (its scenes and events start, the lines are skipped by -autorun); the errors of the log and the gaps of the
// layer of that time are the result of the step. At the end of a chapter the game is saved and loaded (savecheck).
//
//   storyrun [chapter ...] [nosave]     (all the chapters without a number; the steps with a number only, the branches
//                                        _A/_B and the guild ways ARAXOS/MILITIA are not run)
//
// The result: a line "storyrun step <name>: ..." per step, "storyrun: Done ..." at the end (an unattended run waits for it),
// the file storyrun_report.txt next to log.txt.
"use strict";

const StepPattern = /^STORYHELPER_MAINSTORYLINE_CHAPTER(\d+)_(\d+)$/;
// the time of the world (ms) that a step has for its scenes before the next one
const StepTime = 15000;
// lines that the original engine gives as well (zSpy): a character killed by a script has no killer (ZS_DEAD reads OTHER,
// oCNpc::DoDie sets it to the killer), a model of the mod a byte longer than its section (ZenKit)
const Benign = [/without an instance set \(in ZS_DEAD\)/, /bytes overflowed in section/];
const StackLine = /^\[(start|end) of stacktrace\]|^\[zenkit\] (in |-------|\d+: |[A-Z_<][\w<>_]* = )/;

function createStoryRun({ debug, console, world, player, saveCheck }) {
    let run = null;

    function steps(chapters) {
        const all = [];
        for (const name of debug.functions("STORYHELPER_MAINSTORYLINE_CHAPTER", 1000)) {
            const m = StepPattern.exec(name);
            if (!m) continue;
            const chapter = Number(m[1]), step = Number(m[2]);
            if (chapters.length > 0 && !chapters.includes(chapter)) continue;
            all.push({ name, chapter, step });
        }
        all.sort((a, b) => a.chapter - b.chapter || a.step - b.step);
        return all;
    }

    function logSince(serial) {
        const r = debug.log(serial, 2000);
        const lines = r && r.lines ? r.lines : [];
        let errors = 0, gaps = 0, benign = 0;
        const first = [];
        for (const [level, text] of lines) {
            if (text.startsWith("IKGAP ")) { gaps++; if (first.length < 4) first.push(text.slice(0, 160)); continue; }
            if (level !== 1) continue;
            // the lines of a stack trace belong to the error before them
            if (StackLine.test(text)) continue;
            if (Benign.some(r => r.test(text))) { benign++; continue; }
            errors++;
            const t = text.slice(0, 160);
            if (first.length < 4 && !first.includes(t)) first.push(t);
        }
        return { errors, gaps, benign, first, last: r ? r.last : serial };
    }

    function note(text) {
        console.log(text);
        if (run) run.report.push(text);
    }

    function finish(reason) {
        const r = run;
        run = null;
        if (!r) return;
        const bad = r.results.filter(x => !x.ok).length;
        const text = `storyrun: ${reason} ${r.results.length} of ${r.steps.length} steps, ${bad} with errors, ${r.saveFails} of ${r.saves} save checks failed, ${((Date.now() - r.started) / 1000).toFixed(0)} s`;
        r.report.push(text);
        try { debug.writeText && debug.writeText("storyrun_report.txt", r.report.join("\n") + "\n"); } catch (e) { }
        console.log(text);
    }

    function startStep() {
        const s = run.steps[run.pos];
        run.serial = debug.log(0, 0).last;
        const res = debug.call(s.name, [], undefined);
        run.stepStart = undefined;
        run.current = { name: s.name, chapter: s.chapter, callOk: !!(res && res.ok), callError: res && !res.ok ? res.error : "" };
    }

    function endStep() {
        const c = run.current;
        const l = logSince(run.serial);
        const hero = player.valid ? `${Math.round(player.position.x)}/${Math.round(player.position.y)}/${Math.round(player.position.z)}` : "no hero";
        const ok = c.callOk && l.errors === 0 && l.gaps === 0 && player.valid;
        run.results.push({ name: c.name, ok });
        note(`storyrun step ${c.name}: ${ok ? "ok" : "PROBLEMS"}, world ${world.name()}, hero ${hero}, ${l.errors} errors, ${l.gaps} new gaps, ${l.benign} warnings as in the original` +
            (c.callOk ? "" : `, the call failed: ${c.callError}`) + (l.first.length ? ` | ${l.first.join(" | ")}` : ""));
        run.current = null;
        run.pos++;
    }

    function tick(gameTime) {
        if (!run || (saveCheck && saveCheck.running())) return;
        if (debug.loadState() !== 0) return;
        if (run.current) {
            if (typeof gameTime !== "number" || gameTime < 0) return;
            if (run.stepStart === undefined) { run.stepStart = gameTime; return; }
            if (gameTime - run.stepStart < StepTime) return;
            endStep();
            const next = run.steps[run.pos];
            const chapterEnds = !next || next.chapter !== run.steps[run.pos - 1].chapter;
            if (chapterEnds && run.save && saveCheck) {
                const chapter = run.steps[run.pos - 1].chapter;
                run.saves++;
                note(`storyrun at the end of chapter ${chapter}, save and load`);
                saveCheck.start(`autotest_story_ch${chapter}.sav`, (ok) => { if (run && !ok) run.saveFails++; });
                return;
            }
        }
        if (run.pos >= run.steps.length) { finish("Done"); return; }
        startStep();
    }

    console.registerCommand("storyrun", ({ args }) => {
        if (args[0] === "stop") { finish("Stopped"); return; }
        if (run) { console.log("storyrun: it is running already (storyrun stop)"); return; }
        const chapters = args.filter(a => /^\d+$/.test(a)).map(Number);
        const list = steps(chapters);
        if (list.length === 0) { console.log("storyrun: Done 0 steps: the mod has no story helpers (STORYHELPER_MAINSTORYLINE_CHAPTERk_N)"); return; }
        // the hero does not die in the fights that the steps start
        debug.god(true);
        run = { steps: list, pos: 0, results: [], report: [], current: null, started: Date.now(), save: !args.includes("nosave"), saves: 0, saveFails: 0 };
        console.log(`storyrun started: ${list.length} steps of the chapters ${[...new Set(list.map(s => s.chapter))].join(", ")}`);
    });

    return { tick };
}

module.exports = { createStoryRun };
