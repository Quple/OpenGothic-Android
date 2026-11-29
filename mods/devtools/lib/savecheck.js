// savecheck: the save and the load keep the state of the game. Two rounds: the first save and load lets the scripts of the
// entry into the world do what they do after every load, the second one is compared. A snapshot (debug.snapshot: the variables of the scripts, the
// world, the hero, his items, the journal, the dialogs that he has had, every character) is taken, the game is saved to a file
// of its own next to the other saves, the file is loaded, and after some steps of the game a second snapshot is compared with
// the first. The result is one line "savecheck: PASS ..." or "savecheck: FAIL ..." (an unattended run waits for "savecheck:"),
// the differences follow it.
//
//   savecheck [file]        (default autotest_saveload.sav)
"use strict";

// what may change between the two snapshots without a fault: the game runs some steps after the load
const Volatile = [
    /^var:(MEM_|MEMINT_|_|LEGO_|ASMINT_|CALLINT_|CALL_|HT_|FF_|PM_|SB_|BUFF_|STR_|STRINT_|PRINT_|VIEW_|CURSOR_|TIMER)/,   // the memory of Ikarus and LeGo
    /^var:NEXTHANDLE$/,           // LeGo: the scripts of the start of the world make new handles after a load
    /^var:\$/,                    // the helpers of ZenKit ($PHOENIX_FAKE_STRINGS)
    /^var:\w*_RANDOMIZER$/,        // CoM draws the monsters again at the start of a world (INIT)
    /^var:NPCUNIQUEIDCOUNTER$/,    // ... and gives the characters without one an identifier
];
// the AI variables of a character that the game may change in the steps after a load: AIV_LASTTARGET (7, the target of a
// fight), AIV_TAPOSITION (19, the routine starts again); AIV_IDENTIFIER (89) when the start of the world gives it (0 before)
const VolatileAivars = new Set([7, 19, 97]);   // 97 AIV_PREACH: the sermon of a routine counts on with the time
const IdentifierAivar = 89;

function createSaveCheck({ debug, console, player }) {
    let job = null;

    function finish(ok) {
        const done = job && job.onDone;
        job = null;
        if (done) done(ok);
    }

    function fail(message) {
        console.log(`savecheck: FAIL ${message}`);
        finish(false);
    }

    // "npc:X aivar[95]: 42 -> 0": a long value (a character, an array) by the parts that differ
    function describe(k, a, b) {
        if (a === undefined) return `${k}: new after the load: ${b.slice(0, 60)}`;
        if (b === undefined) return `${k}: missing after the load (was ${a.slice(0, 60)})`;
        if (k.startsWith("npc:")) {
            // "420/420 guild 2" -> "0/420 dead guild 2": the health and the death first, then the AI variables
            const ha = a.split(" aivar")[0], hb = b.split(" aivar")[0];
            if (ha !== hb) return `${k}: ${ha} -> ${hb}`;
        }
        const sep = k.startsWith("npc:") ? " " : ",";
        const ta = a.split(sep), tb = b.split(sep);
        if (ta.length !== tb.length || ta.length < 4) return `${k}: ${a} -> ${b}`;
        const at = k.startsWith("npc:") ? ta.indexOf("aivar") : -1;
        const parts = [];
        for (let i = 0; i < ta.length && parts.length < 8; ++i)
            if (ta[i] !== tb[i]) parts.push(`${at >= 0 && i > at ? `aivar[${i - at - 1}]` : `[${i}]`}: ${ta[i]} -> ${tb[i]}`);
        return `${k} ${parts.join(", ")}`;
    }

    // the same character but for the AI variables that change after a load anyway
    function sameCharacter(a, b) {
        const ta = a.split(" "), tb = b.split(" ");
        const at = ta.indexOf("aivar");
        if (at < 0 || ta.length !== tb.length || tb.indexOf("aivar") !== at) return false;
        for (let i = 0; i < ta.length; ++i) {
            if (ta[i] === tb[i]) continue;
            const v = i - at - 1;
            if (i > at && (VolatileAivars.has(v) || (v === IdentifierAivar && ta[i] === "0"))) continue;
            return false;
        }
        return true;
    }

    function compare(before, after) {
        const keys = new Set([...Object.keys(before), ...Object.keys(after)]);
        const diffs = [];
        let same = 0, skipped = 0;
        for (const k of keys) {
            const a = before[k], b = after[k];
            if (a === b) { same++; continue; }
            if (k.startsWith("npc:") && a !== undefined && b !== undefined && sameCharacter(a, b)) { skipped++; continue; }
            if (Volatile.some(r => r.test(k))) { skipped++; continue; }
            diffs.push(describe(k, a, b));
        }
        return { diffs, same, skipped };
    }

    function tick() {
        if (!job) return;
        const state = debug.loadState();
        const now = Date.now();
        if (now - job.started > 600000) return fail(`no result in 10 minutes (step ${job.step}, load state ${state})`);
        switch (job.step) {
            case "waitsave":
                // a dialog, a cutscene or a scene of the mod (ENABLESAVEGAME) does not let the game save: the check waits
                if (!debug.canSave()) {
                    if (now - job.stepAt > 120000) return fail("the game could not be saved for 2 minutes (a dialog, a cutscene or a scene of the mod)");
                    return;
                }
                job.before = debug.snapshot();
                if (!debug.saveGame(job.file, "savecheck")) return fail(`cannot save to ${job.file}`);
                job.step = "saving";
                job.stepAt = now;
                console.log(`savecheck: ${Object.keys(job.before).length} values, the save goes to ${job.file}`.replace("savecheck:", "savecheck -"));
                return;
            case "saving":
                if (state === 5) return fail("the save failed");
                if (state !== 0) { job.busy = true; return; }
                // the save goes on in the background: idle after it has been busy, or after a second without it
                if (!job.busy && now - job.stepAt < 1000) return;
                job.step = "loading";
                job.stepAt = now;
                job.busy = false;
                if (!debug.loadGame(job.file)) return fail(`cannot load ${job.file}`);
                return;
            case "loading":
                if (state === 4) return fail("the load failed (see 'loading error' in the log: no file means that the save was not written)");
                if (state !== 0) { job.busy = true; return; }
                if (!job.busy && now - job.stepAt < 1000) return;
                job.step = "settle";
                job.stepAt = now;
                return;
            case "settle": {
                // a few frames of the loaded game: the scripts of the start of the world have run
                if (now - job.stepAt < 1500) return;
                const after = debug.snapshot();
                if (job.round === 1) {
                    // The first load runs the scripts of the entry into the world (B_Enter_ArcholosMainland removes the
                    // refugees of Q308, ...), they change the state as they do after every load in the original. Their
                    // changes are only told; the second round, from the state after them, is the check of the save.
                    const first = compare(job.before, after);
                    console.log(`savecheck - the first load: ${first.diffs.length} values changed by the scripts of the start of the world`);
                    for (const d of first.diffs.slice(0, 12)) console.log(`    ${d}`);
                    job.round = 2;
                    job.step = "waitsave";
                    job.stepAt = now;
                    return;
                }
                const { diffs, same, skipped } = compare(job.before, after);
                const total = Object.keys(job.before).length;
                if (diffs.length === 0)
                    console.log(`savecheck: PASS ${same} of ${total} values are the same after the load of ${job.file} (${skipped} that change after a load anyway: the memory of Ikarus/LeGo, drawn numbers, AI targets and routines)`);
                else {
                    console.log(`savecheck: FAIL ${diffs.length} values differ after the load of ${job.file} (${same} the same, ${skipped} that change after a load anyway, not compared)`);
                    for (const d of diffs.slice(0, 120)) console.log(`  ${d}`);
                    if (diffs.length > 120) console.log(`  ... and ${diffs.length - 120} more`);
                }
                finish(diffs.length === 0);
                return;
            }
        }
    }

    // onDone(ok) is called at the end (storyrun goes on with it)
    function start(file, onDone) {
        if (job) { console.log("savecheck: a check is running already"); return false; }
        if (!player.valid) { console.log("savecheck: FAIL there is no game"); if (onDone) onDone(false); return false; }
        job = { file, before: null, onDone, step: "waitsave", round: 1, started: Date.now(), stepAt: Date.now(), busy: false };
        console.log(`savecheck started: the save goes to ${file} when the game can save`);
        return true;
    }

    console.registerCommand("savecheck", ({ args }) => { start(args[0] || "autotest_saveload.sav"); });

    return { tick, start, running: () => job !== null };
}

module.exports = { createSaveCheck };
