// The tab Dialogs: the dialogs of the scripts of a mod (Chronicles of Myrtana), their conditions, a simulation of one dialog or of all of
// them, and the report of what the game still lacks for the mod. The work is done by the game (game/dialogtest.cpp): it reads the
// condition of a dialog from the bytecode, sets what it needs (variables, dialogs that were told, status of a quest, items, place,
// time), runs the dialog and lets the queue of its commands go on at once.
//
// NOTE: a simulation changes the state of the game (quests, items, places). Save before, run it on a game that you can throw away.
"use strict";

const Gold = [0.82, 0.66, 0.34, 1];
const Green = [0.45, 0.85, 0.45, 1];
const Red = [0.95, 0.40, 0.35, 1];
const Amber = [0.95, 0.75, 0.30, 1];
const Grey = [0.6, 0.6, 0.6, 1];
const Blue = [0.50, 0.75, 0.95, 1];

const StatusColor = {
    ok: Green,
    issues: Amber,
    error: Red,
    "cond-unsolved": Red,
    "cond-false": Amber,
    "no-npc": Grey,
    "no-world": Grey,
    unknown: Grey,
};

const ReportFile = "dialogtest_report.txt";
// the time of the world (ms) that the run of all the dialogs stays in a world after its dialogs, before it goes to the next one
const SettleTime = 5000;
const PageSize = 400;

class DialogView {
    constructor(env) {
        this.env = env;           // { debug, ... }
        this.filter = "";
        this.appliedFilter = null;
        this.rows = [];
        this.total = 0;
        this.selected = null;
        this.analysis = "";
        this.result = null;
        this.solve = true;
        this.execute = true;
        this.queue = null;        // the run of all: { names, pos, started, step }
        this.lastRefresh = 0;
        this.message = "";
        this.fnQuery = "";
        this.fnLast = null;
        this.fnFound = [];
        this.fnSelected = null;
        this.fnSelf = "";
        this.fnResult = null;
        this.section = "Dialogs";
        // dialogs per step of the game (16 ms of the world in dlgall): the whole list takes ca. 5 s of the world, so that the
        // events of the story that come with the time (a change of the world) do not come in the middle of the run
        this.perFrame = 20;
    }

    refresh() {
        const r = this.env.debug.dlgList(this.filter, 0, PageSize);
        this.rows = r ? r.rows : [];
        this.total = r ? r.total : 0;
        this.appliedFilter = this.filter;
        this.lastRefresh = Date.now();
    }

    select(row) {
        this.selected = row;
        this.analysis = this.env.debug.dlgAnalyze(row.name) ?? "";
        this.result = null;
    }

    runSelected(solve, execute) {
        if (!this.selected) return;
        this.result = this.env.debug.dlgRun(this.selected.name, solve, execute);
        this.analysis = this.env.debug.dlgAnalyze(this.selected.name) ?? "";
        this.refresh();
    }

    // all the dialogs of the filter, the whole list (the page of the list is only for the eyes). resume: the results of the run that the
    // game did not finish are read from dialogtest_progress.txt, only the dialogs without a result are run (the one that has crashed
    // the game is marked and left)
    startAll(resume) {
        let have = 0;
        if (resume) have = this.env.debug.dlgResume(); else this.env.debug.dlgReset();
        const names = [];
        let skip = 0;
        for (;;) {
            // one call for the whole list (each call goes through all the dialogs of the scripts)
            const r = this.env.debug.dlgList(this.filter, skip, 100000);
            if (!r || r.rows.length === 0) break;
            for (const row of r.rows) if (!resume || !row.status) names.push(row.name);
            skip += r.rows.length;
            if (skip >= r.total) break;
        }
        this.env.debug.dlgGuard(true);   // the scripts that the dialogs prepare must not end the game between two of them
        // Every dialog runs in the world of its character: first the dialogs of the characters of this world, then the player goes
        // to the other worlds of the mod one after another, and back to this one for the rest (the characters that no world has
        // at its start: they are put next to the player). A dialog run in a world that is not its own reads the vobs of its world
        // through a null pointer (Q514_CHANGEDOOR_APPLY looks for the doors of ARCHOLOS_VOLFZACKE).
        const home = this.worldName();
        const worlds = (this.env.debug.dlgWorlds ? Array.from(this.env.debug.dlgWorlds()) : []).map(w => String(w).toUpperCase()).filter(w => w !== home);
        if (home && worlds.length > 0) worlds.push(home);
        this.queue = { names: [], pending: new Set(names), all: names, worlds, world: home, started: Date.now(), lastRefresh: 0, pos: 0 };
        this.takeWorld(this.queue, worlds.length === 0);
        this.message = resume ? `Resumed: ${have} results read from dialogtest_progress.txt, ${names.length} dialogs to run...` : `Running ${names.length} dialogs...`;
    }

    // the name of the world without the folder and .ZEN, in capitals ("" when there is no world)
    worldName() {
        const w = this.env.world && this.env.world.name ? String(this.env.world.name() || "") : "";
        return w.replace(/^.*[\\/]/, "").replace(/\.zen$/i, "").toUpperCase();
    }

    // the dialogs that run in the world where the player is now: the ones of its characters (all that are left in the last world)
    takeWorld(q, last) {
        let batch;
        if (last) {
            batch = q.all.filter(n => q.pending.has(n));
        } else {
            const here = new Set();
            for (const row of this.allRows()) if (row.worldHere ?? row.inWorld) here.add(row.name);
            batch = q.all.filter(n => q.pending.has(n) && here.has(n));
        }
        for (const n of batch) q.pending.delete(n);
        if (!last && this.env.debug.dlgPoints) {
            // what the tool knows of the world of a few characters that it leaves for another world
            const npcs = new Set();
            for (const row of this.allRows()) if (q.pending.has(row.name) && npcs.size < 3) npcs.add(row.npc);
            for (const npc of npcs) console.log(`dlgall: ${npc} is left for another world, its points: ${Array.from(this.env.debug.dlgPoints(npc)).join(", ") || "none"}`);
        }
        q.names = batch;
        q.pos = 0;
        console.log(`dlgall: ${batch.length} dialogs in the world ${q.world || "?"}` + (last ? " (all that are left)" : ""));
    }

    // all the rows of the filter (dlgList gives a page of them per call)
    allRows() {
        const rows = [];
        for (let skip = 0; ;) {
            const r = this.env.debug.dlgList(this.filter, skip, 100000);
            if (!r || r.rows.length === 0) break;
            for (const row of r.rows) rows.push(row);
            skip += r.rows.length;
            if (skip >= r.total) break;
        }
        return rows;
    }

    // the dialogs done so far, of all the worlds
    doneCount(q) {
        return q.all.length - q.pending.size - (q.names.length - q.pos);
    }

    stopAll(reason) {
        if (!this.queue) return;
        const q = this.queue;
        this.queue = null;
        this.env.debug.dlgGuard(false);
        const ok = this.env.debug.dlgSave(ReportFile);
        this.message = `${reason}: ${this.doneCount(q)}/${q.all.length} dialogs in ${((Date.now() - q.started) / 1000).toFixed(1)} s. ` +
            (ok ? `The report is in ${ReportFile} (next to log.txt) and in the log.` : "The report could not be written.");
        const report = this.env.debug.dlgReport();
        if (report) for (const line of report.split("\n").slice(0, 80)) console.log(line);
        // last, after the report: "waitfor Done:" of -autorun waits for this line
        console.log(this.message);
        this.refresh();
    }

    // called every pass of the loop of the window: some of the dialogs of the run of all, once per step of the game
    // (gameTime: the time of the world, the same in the passes between two steps), so that every dialog gets the same time
    // of the world whatever the speed of the computer
    tickAll(gameTime) {
        const q = this.queue;
        if (!q) return;
        if (q.waiting) {
            // the player goes to the next world: the dialogs wait for it (the load takes some seconds)
            if (this.worldName() === q.waiting) {
                // the name comes with the start of the load: the dialogs of the world are chosen after its first steps of the game
                // (its way points are there then)
                if (typeof gameTime === "number" && gameTime >= 0 && gameTime !== q.arrivedTime) {
                    q.arrivedTime = gameTime;
                    q.arrivedSteps = (q.arrivedSteps || 0) + 1;
                }
                if ((q.arrivedSteps || 0) < 3) return;
                q.arrivedSteps = 0;
                q.arrivedTime = undefined;
                q.world = q.waiting;
                q.waiting = null;
                q.lastGameTime = undefined;
                this.takeWorld(q, q.worlds.length === 0);
            } else if (Date.now() - q.waitSince > 180000) {
                console.log(`dlgall: the world ${q.waiting} has not come in 3 minutes, its dialogs run in ${this.worldName()}`);
                q.world = this.worldName();
                q.waiting = null;
                q.worlds = [];
                this.takeWorld(q, true);
            }
            return;
        }
        if (typeof gameTime === "number" && gameTime >= 0) {
            if (gameTime === q.lastGameTime) return;
            q.lastGameTime = gameTime;
        }
        for (let i = 0; i < this.perFrame && q.pos < q.names.length; ++i) {
            // the position goes on before the call: a dialog that has run is not run again when the script is stopped after it
            const r = this.env.debug.dlgRun(q.names[q.pos++], this.solve, this.execute);
            // no game for a while (a dialog has sent the player to another world and it is loading): the dialog waits for the next
            // frame, it is not left out
            if (r === null || r === undefined) {
                q.pos--;
                if (!q.noGame) q.noGame = Date.now();
                if (Date.now() - q.noGame > 300000) { this.stopAll("There is no game for 5 minutes"); return; }
                break;
            }
            q.noGame = 0;
            if (r.status === "no-world") { this.stopAll("There is no world"); return; }
        }
        if (Date.now() - q.lastRefresh > 1500) {
            q.lastRefresh = Date.now();
            this.refresh();
        }
        if (q.pos < q.names.length) return;
        if (q.worlds.length > 0) {
            // the events that the dialogs of this world have started (doors that open, a scene) end here before the player goes:
            // their functions of every frame would look for the vobs of this world in the next one (Q514_CHANGEDOOR_APPLY)
            if (q.names.length > 0 && typeof gameTime === "number" && gameTime >= 0) {
                if (q.settleUntil === undefined) q.settleUntil = gameTime + SettleTime;
                if (gameTime < q.settleUntil) return;
            }
            q.settleUntil = undefined;
            const next = q.worlds.shift();
            if (this.env.debug.dlgGoTo(next + ".ZEN", "")) {
                q.waiting = next;
                q.waitSince = Date.now();
                return;
            }
            console.log(`dlgall: the player cannot go to ${next}, its dialogs run in ${this.worldName()}`);
            this.takeWorld(q, true);
            q.worlds = [];
            return;
        }
        this.stopAll("Done");
    }

    drawRow(ui, row, i) {
        const color = StatusColor[row.status] ?? (row.known ? Grey : [0.85, 0.85, 0.85, 1]);
        const mark = row.status ? `[${row.status}] ` : "";
        const desc = row.description ? ` "${row.description}"` : "";
        const label = `${row.npc}: ${row.name}${desc}  ${mark}${row.inWorld ? "" : "(npc not in this world) "}${row.known ? "(told) " : ""}${row.important ? "(important)" : ""}##d${i}`;
        ui.withColor(color, () => {
            if (ui.selectable(label, this.selected && this.selected.name === row.name)) this.select(row);
        });
    }

    drawDialogs(ui) {
        ui.setNextWidth(-ui.fontSize() * 8);
        this.filter = ui.inputText("##dlgfilter", this.filter);
        ui.sameLine();
        if (ui.button("Search", ui.fontSize() * 6, 0) || this.appliedFilter === null) this.refresh();
        ui.textDisabled("words must all appear in the dialog, the character or the text; status:error, status:ok, status:none filter by the last run");

        this.solve = ui.checkbox("Solve the conditions##solve", this.solve);
        ui.sameLine();
        this.execute = ui.checkbox("Run the dialog##exec", this.execute);

        if (this.queue) {
            const q = this.queue;
            const width = 30;
            const done = Math.floor(width * this.doneCount(q) / Math.max(1, q.all.length));
            ui.withColor(Blue, () => ui.text(`[${"#".repeat(done)}${".".repeat(width - done)}] ${this.doneCount(q)}/${q.all.length}${q.world ? " " + q.world : ""}`));
            ui.sameLine();
            if (ui.button("Stop##stopall", ui.fontSize() * 5, 0)) this.stopAll("Stopped");
        } else {
            ui.withColor(Red, () => {
                if (ui.button(`Test all (${this.total})##testall`, ui.fontSize() * 11, ui.fontSize() * 2)) this.startAll(false);
            });
            ui.sameLine();
            if (ui.button("Resume##resume", ui.fontSize() * 6, ui.fontSize() * 2)) this.startAll(true);
            ui.sameLine();
            if (ui.button("Report##report", ui.fontSize() * 6, ui.fontSize() * 2)) {
                const ok = this.env.debug.dlgSave(ReportFile);
                const report = this.env.debug.dlgReport();
                if (report) for (const line of report.split("\n").slice(0, 120)) console.log(line);
                this.message = ok ? `The report is in ${ReportFile} and in the log.` : "The report could not be written.";
            }
            ui.sameLine();
            if (ui.button("Forget results##reset", ui.fontSize() * 9, ui.fontSize() * 2)) { this.env.debug.dlgReset(); this.refresh(); }
        }
        if (this.message) ui.textWrapped(this.message);
        ui.withColor(Gold, () => ui.text(`${this.total} dialogs${this.total > this.rows.length ? ` (the first ${this.rows.length} are listed)` : ""}, ${this.env.debug.dlgCount()} runs`));

        ui.child("##dlglist", -1, ui.fontSize() * 14, () => {
            ui.clipped(this.rows.length, (i) => this.drawRow(ui, this.rows[i], i));
        });

        if (!this.selected) return;
        ui.separator();
        const s = this.selected;
        ui.withColor(Gold, () => ui.textWrapped(`${s.name}  (${s.npc}${s.npcName ? ", " + s.npcName : ""})`));
        if (ui.button("Solve and run##runsel", ui.fontSize() * 11, ui.fontSize() * 2)) this.runSelected(true, true);
        ui.sameLine();
        if (ui.button("Run as it is##runplain", ui.fontSize() * 10, ui.fontSize() * 2)) this.runSelected(false, true);
        ui.sameLine();
        if (ui.button("Analyze##analyze", ui.fontSize() * 7, ui.fontSize() * 2)) this.analysis = this.env.debug.dlgAnalyze(s.name) ?? "";
        ui.sameLine();
        if (ui.button("Go to the character##goto", ui.fontSize() * 12, ui.fontSize() * 2)) {
            const found = this.env.debug.findNpc(s.npcName || s.npc);
            if (found && found.length) this.message = "Use comcheck npc " + (s.npcName || s.npc) + " go";
        }

        if (this.result) {
            const col = StatusColor[this.result.status] ?? Grey;
            ui.withColor(col, () => ui.textWrapped(this.result.text));
        }
        ui.withColor(Blue, () => ui.textWrapped(this.analysis));
    }

    drawScenes(ui) {
        ui.withColor(Gold, () => ui.text("Scenes and events (functions of the scripts)"));
        ui.textDisabled("Run a function as a scene: its commands go through at once. Try: CUTSCENE, TRIALOG, CAMERA, EVT_, _APPLY");
        ui.setNextWidth(-ui.fontSize() * 5);
        this.fnQuery = ui.inputText("##fnq", this.fnQuery);
        if (this.fnQuery !== this.fnLast) {
            this.fnLast = this.fnQuery;
            this.fnFound = this.fnQuery.length >= 3 ? this.env.debug.functions(this.fnQuery, 200) : [];
        }
        ui.sameLine();
        ui.textDisabled("3+ letters");
        ui.child("##fnl", -1, ui.fontSize() * 10, () => {
            ui.clipped(this.fnFound.length, (i) => {
                if (ui.selectable(this.fnFound[i] + "##sf" + i, this.fnFound[i] === this.fnSelected)) { this.fnSelected = this.fnFound[i]; this.fnResult = null; }
            });
        });
        if (!this.fnSelected) return;
        ui.setNextWidth(ui.fontSize() * 16);
        this.fnSelf = ui.inputText("self (an instance, empty: the player)##fnself", this.fnSelf);
        if (ui.button("Run the scene##runfn", ui.fontSize() * 12, ui.fontSize() * 2)) {
            this.fnResult = this.env.debug.dlgRunFn(this.fnSelected, this.fnSelf);
        }
        if (this.fnResult) {
            const col = StatusColor[this.fnResult.status] ?? Grey;
            ui.withColor(col, () => ui.textWrapped(this.fnResult.text));
        }
    }

    draw(ui) {
        for (const name of ["Dialogs", "Scenes"]) {
            ui.withColor(name === this.section ? Gold : [0.85, 0.85, 0.85, 1], () => {
                if (ui.button(name + "##dsec", ui.fontSize() * 7, 0)) this.section = name;
            });
            ui.sameLine();
        }
        ui.withColor(Red, () => ui.text("changes the state of the game: use a throw-away save"));
        ui.separator();
        if (this.section === "Dialogs") this.drawDialogs(ui); else this.drawScenes(ui);
    }
}

module.exports = { DialogView };
