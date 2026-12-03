// storyrun: the main story of CoM step by step with the story helpers of the mod (STORYHELPER_MAINSTORYLINE_CHAPTERk_N: each
// one sets the quests, the items and the dialogs up to a point of the story and puts the hero there). After a step the game runs
// for some seconds (its scenes and events start, the lines are skipped by -autorun); the errors of the log and the gaps of the
// layer of that time are the result of the step. At the end of a chapter the game is saved and loaded (savecheck).
//
//   storyrun [chapter ...] [araxos|militia] [side] [end] [nosave]
//       all the chapters without a number; the steps with a number only, or with the way of a guild (araxos: the
//       mercenaries of Araxos, militia: the city guard); end: the ending at the end (final boards, credits)
//   side: after the steps of a chapter the helpers of its side quests (STORYHELPER_SIDESTORYLINE_CHAPTERk_N: each one
//       starts a quest, writes it to the log and puts the hero where it begins; the variants _A.._D of a quest that forks
//       one after another, the variants of a guild with the way)
//   ending=A..D pick=A..D fates=A|B death=A..C: the variants of the ending (the decisions of the final boards, the fates
//       of the companions, who dies in Q308); ending= implies end. Chapter 6 alone is enough: storyrun 6 militia ending=B
//
// The result: a line "storyrun step <name>: ..." per step, "storyrun: Done ..." at the end (an unattended run waits for it),
// the file storyrun_report.txt next to log.txt.
"use strict";

const StepPattern = /^STORYHELPER_MAINSTORYLINE_CHAPTER(\d+)_(\d+)$/;
// a side quest: its number, then a variant (_A.._D) or the way of a guild (_MILITIA, _ARAXOS, _ARAXOS_1)
const SidePattern = /^STORYHELPER_SIDESTORYLINE_CHAPTER(\d+)_(\d+)(?:_([A-D])|_(MILITIA|ARAXOS)(?:_(\d+))?)?$/;
// the time of the world (ms) that a step has for its scenes before the next one
const StepTime = 15000;
// lines that the original engine gives as well (zSpy): a character killed by a script has no killer (ZS_DEAD reads OTHER,
// oCNpc::DoDie sets it to the killer), a model of the mod a byte longer than its section (ZenKit)
const Benign = [/without an instance set \(in ZS_DEAD\)/, /bytes overflowed in section/];
const StackLine = /^\[(start|end) of stacktrace\]|^\[zenkit\] (in |-------|\d+: |[A-Z_<][\w<>_]* = )/;

function createStoryRun({ debug, console, world, player, saveCheck }) {
    let run = null;

    // The steps of the chapters. Without a way: the steps with a number only. With a way of a guild (araxos, militia): the
    // steps of the chapter 2 of that guild after the common ones (the variant _A where the story forks), and in the chapters
    // 3..6 the helper that chooses the guild (CHAPTERk_ARAXOS: STORYHELPERMAINSTORYLINE_CHAPTERk_CHOSENGUILD) before the
    // steps of the chapter. end: the ending at the end (CHAPTER6_STARTCREDITS: the final boards, the credits, ExitSession).
    function steps(chapters, way, end, opts = {}) {
        const names = debug.functions("STORYHELPER_MAINSTORYLINE_CHAPTER", 1000);
        const all = [];
        for (const name of names) {
            const m = StepPattern.exec(name);
            if (!m) continue;
            const chapter = Number(m[1]), step = Number(m[2]);
            if (chapters.length > 0 && !chapters.includes(chapter)) continue;
            // the steps that go to another world of the mod have a helper of their own (CHANGEWORLD): CHAPTER5_13_START
            // goes to ARCHOLOS_VOLFZACKE (VOLFZACKE_START), CHAPTER6_START is the step 2 of the chapter 6 in ARCHOLOS_ENDGAME
            const start = chapter === 6 && step === 2 ? "STORYHELPER_MAINSTORYLINE_CHAPTER6_START" : `${name}_START`;
            all.push({ name: names.includes(start) ? start : name, chapter, step, order: 0 });
        }
        if (way) {
            const W = way.toUpperCase();
            const own = new RegExp("^STORYHELPER_MAINSTORYLINE_CHAPTER2_" + W + "_([0-9]+)(_A)?$");
            for (const name of names) {
                const m = own.exec(name);
                if (!m || (chapters.length > 0 && !chapters.includes(2))) continue;
                // after the common steps of the chapter 2; the variant _A right after its step
                all.push({ name, chapter: 2, step: 1000 + Number(m[1]) * 2 + (m[2] ? 1 : 0), order: 0 });
            }
            for (let k = 3; k <= 6; ++k) {
                const name = `STORYHELPER_MAINSTORYLINE_CHAPTER${k}_${W}`;
                if (!names.includes(name) || (chapters.length > 0 && !chapters.includes(k))) continue;
                all.push({ name, chapter: k, step: -1, order: 0, quick: true });
            }
        }
        if (opts.side) {
            // after the steps of the chapter (and after the helper of the guild): the side quests in their order; a quest
            // with variants runs them all (each one starts the quest again with another choice), a quest of a guild only
            // with that way
            const W = way ? way.toUpperCase() : "";
            for (const name of debug.functions("STORYHELPER_SIDESTORYLINE_CHAPTER", 1000)) {
                const m = SidePattern.exec(name);
                if (!m) continue;
                const chapter = Number(m[1]);
                if (chapters.length > 0 && !chapters.includes(chapter)) continue;
                if (m[4] && m[4] !== W) continue;
                const variant = m[3] ? m[3].charCodeAt(0) - 64 : m[4] ? 5 + Number(m[5] || 0) : 0;
                all.push({ name, chapter, step: 100000 + Number(m[2]) * 100 + variant, order: 0 });
            }
        }
        if (end) {
            // The variants of the ending (after the save of the chapter 6): fates=A|B the companions (CHAPTER6_ARWIDA, ...),
            // death=A|B|C who dies in Q308, ending=A..D the kind of the ending; then the 24 decisions of the final boards
            // (CHAPTER6_CHOICEnn_<pick>, A where there is no such letter) and the last one (CHOICE24_A) starts the credits.
            // ENDINGC goes to the credits at once. Without ending: STARTCREDITS with the state as the steps left it.
            const P = "STORYHELPER_MAINSTORYLINE_CHAPTER6_";
            let n = 0;
            const quick = (name) => { if (names.includes(name)) all.push({ name, chapter: 7, step: n++, quick: true }); };
            const final = (name) => { if (names.includes(name)) all.push({ name, chapter: 7, step: n++, untilEnd: true }); };
            if (opts.fates)
                for (const who of ["ARWID", "BLAKE", "CARAMON", "FABIO", "IVY", "JAVAD", "MARVIN", "RAMSEY", "RUUD", "SILVESTR", "YEZEGAN"])
                    quick(names.includes(P + who + opts.fates) ? P + who + opts.fates : P + who + "A");
            if (opts.death) quick(P + "DEATH" + opts.death);
            if (opts.ending === "C") final(P + "ENDINGC");
            else if (opts.ending) {
                quick(P + "ENDING" + opts.ending);
                const pick = opts.pick || "A";
                for (let c = 1; c <= 23; ++c) {
                    const nn = String(c).padStart(2, "0");
                    quick(names.includes(`${P}CHOICE${nn}_${pick}`) ? `${P}CHOICE${nn}_${pick}` : `${P}CHOICE${nn}_A`);
                }
                final(P + "CHOICE24_A");
            } else final(P + "STARTCREDITS");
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
        run.current = { name: s.name, chapter: s.chapter, untilEnd: !!s.untilEnd, quick: !!s.quick, startedAt: Date.now(), callOk: !!(res && res.ok), callError: res && !res.ok ? res.error : "" };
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
        if (!player.valid && !(run.current && run.current.untilEnd)) return;
        if (run.current) {
            if (run.current.untilEnd) {
                // the ending: the final boards and the credits run until the scripts end the session (ExitSession)
                if (player.valid && Date.now() - run.current.startedAt < 900000) return;
                const ended = !player.valid;
                note(`storyrun step ${run.current.name}: ${ended ? "ok, the game has ended (the credits, ExitSession)" : "PROBLEMS, the ending has not ended the game in 15 minutes"}`);
                run.results.push({ name: run.current.name, ok: ended });
                run.current = null;
                run.pos++;
                if (run.pos >= run.steps.length) finish("Done");
                return;
            }
            if (typeof gameTime !== "number" || gameTime < 0) return;
            if (run.stepStart === undefined) { run.stepStart = gameTime; return; }
            if (gameTime - run.stepStart < (run.current.quick ? 1000 : StepTime)) return;
            endStep();
            const next = run.steps[run.pos];
            const chapterEnds = !next || next.chapter !== run.steps[run.pos - 1].chapter;
            // the ending follows the save of the chapter 6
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
        const way = args.find(a => /^(araxos|militia)$/i.test(a));
        const opt = (k) => { const a = args.find(x => x.toLowerCase().startsWith(k + "=")); return a ? a.slice(k.length + 1).toUpperCase() : undefined; };
        const opts = { ending: opt("ending"), pick: opt("pick"), fates: opt("fates"), death: opt("death") };
        opts.side = args.includes("side");
        const list = steps(chapters, way, args.includes("end") || !!opts.ending, opts);
        if (list.length === 0) { console.log("storyrun: Done 0 steps: the mod has no story helpers (STORYHELPER_MAINSTORYLINE_CHAPTERk_N)"); return; }
        // the hero does not die in the fights that the steps start
        debug.god(true);
        run = { steps: list, pos: 0, results: [], report: [], current: null, started: Date.now(), save: !args.includes("nosave"), saves: 0, saveFails: 0 };
        console.log(`storyrun started: ${list.length} steps of the chapters ${[...new Set(list.map(s => s.chapter))].join(", ")}`);
    });

    return { tick };
}

module.exports = { createStoryRun };
