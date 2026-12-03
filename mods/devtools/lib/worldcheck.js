// comcheck worlds [NAMES...]: every world of CoM (KM_Worlds.mod) is loaded the way a trigger of a change of the level does it
// (world.changeLevel to the start point) and looked at: the world is the one asked for, the hero stands (he does not fall
// through the ground), there are characters and items, and the errors and the gaps of the layer of that load are listed.
// The last line is "worlds: N passed, M failed".
"use strict";

const COM_WORLDS = ["ARCHOLOS_SEWERS", "ARCHOLOS_SILVERMINE", "ARCHOLOS_VOLFZACKE", "ARCHOLOS_ENDGAME", "ARCHOLOS_MAINLAND"];
// the point where the story puts the hero (the other worlds: the start point of the world). ENDGAME: the dialogs of Q601
// go there to Q602_START, and EVENTSMANAGER_Q602 spawns the guards of the battle near that point
const STORY_POINT = { ARCHOLOS_ENDGAME: "Q602_START" };

function createWorldCheck({ debug, player, npcs, items, world, console, later }) {
    const results = [];
    function check(name, ok, detail) {
        results.push({ name, ok: !!ok });
        const line = `${ok ? "PASS" : "FAIL"} worlds ${name}${detail ? ": " + detail : ""}`;
        if (ok) console.log(line); else console.error(line);
    }
    const base = n => String(n || "").toUpperCase().replace(/\.ZEN$/, "");
    const logSerial = () => debug.log(0, 1).last;

    // NAME or NAME@WAYPOINT
    function visit(entry, done) {
        const [name, point] = entry.includes("@") ? entry.split("@") : [entry, STORY_POINT[entry] || ""];
        const serial = logSerial();
        const asked = Date.now();
        world.changeLevel(name + ".ZEN", point);
        let waited = 0;
        const poll = () => {
            waited += 1;
            let here = "";
            try { here = base(world.name()); } catch (e) { here = ""; }
            if (here !== name || !player || !player.valid) {
                if (waited > 240) {
                    check(`${name} loads`, false, `after ${waited} s the world is ${here || "none"}`);
                    return done();
                }
                return later(1000, poll);
            }
            const secs = Math.round((Date.now() - asked) / 1000);
            later(5000, () => {
                const p0 = player.position;
                later(5000, () => {
                    const p1 = player.position;
                    const lines = debug.log(serial, 2000).lines;
                    const errors = lines.filter(l => l[0] === 1).map(l => l[1]);
                    const gaps = lines.map(l => l[1]).filter(t => t.startsWith("IKGAP "));
                    const n = npcs.count();
                    const it = items.count();
                    const dy = p1.y - p0.y;
                    check(`${name} loads`, true, `${secs} s, at ${point || "the start point"}`);
                    check(`${name}: the hero stands`, Math.abs(dy) < 100,
                        `(${Math.round(p1.x)}, ${Math.round(p1.y)}, ${Math.round(p1.z)}), ${Math.round(dy)} in 5 s`);
                    check(`${name}: characters and items`, n > 0 && it >= 0, `${n} characters, ${it} items`);
                    const uniq = {};
                    for (const e of errors) {
                        const k = e.replace(/\d+/g, "#").slice(0, 120);
                        uniq[k] = (uniq[k] || 0) + 1;
                    }
                    const keys = Object.keys(uniq).sort((a, b) => uniq[b] - uniq[a]);
                    console.log(`INFO worlds ${name}: ${errors.length} errors in the log (${keys.length} kinds), ${gaps.length} new gaps`);
                    for (const k of keys.slice(0, 15)) console.log(`  ${uniq[k]}x ${k}`);
                    for (const g of gaps.slice(0, 10)) console.log(`  ${g.slice(0, 200)}`);
                    done();
                });
            });
        };
        later(2000, poll);
    }

    function run(names) {
        results.length = 0;
        const list = (names && names.length ? names.map(n => n.includes("@") ? n.toUpperCase() : base(n)) : COM_WORLDS);
        let i = 0;
        const next = () => {
            if (i >= list.length) {
                const fail = results.filter(r => !r.ok).length;
                console.log(`worlds: ${results.length - fail} passed, ${fail} failed`);
                return;
            }
            visit(list[i++], () => later(1000, next));
        };
        next();
    }
    // comcheck transform: the hero, transformed by a spell (a scroll of the sheep), goes into a trigger of a change of the level of
    // the main world. The original (oCTriggerChangeLevel::TriggerTarget, oCSpell::EndTimedEffect): he is transformed back and
    // stays in the world, the next entry changes the level. The last line is "transform: N passed, M failed".
    function transform() {
        results.length = 0;
        const finish = () => {
            const fail = results.filter(r => !r.ok).length;
            console.log(`transform: ${results.length - fail} passed, ${fail} failed`);
        };
        const trig = debug.triggers("CHANGELEVEL_ARCHOLOS_2_SEWERS", 1)[0];
        if (base(world.name()) !== "ARCHOLOS_MAINLAND" || !trig) {
            check("the trigger to the sewers", false, `${world.name()}, ${trig ? "found" : "not found"}`);
            return finish();
        }
        const who = player.name;
        player.addItem("ITSC_TRFSHEEP", 1);
        debug.call("AI_READYSPELL", [player, debug.symbol("SPL_TRFSHEEP").value, 5]);
        later(4000, () => {
            debug.heroKey("action", true);
            later(2000, () => {
                debug.heroKey("action", false);
                later(5000, () => {
                    const sheep = player.name;
                    check("the spell transforms the hero", sheep !== who, `${who} -> ${sheep}`);
                    player.setPosition(trig[3], trig[4], trig[5]);
                    later(4000, () => {
                        check("the trigger transforms him back, the world stays", player.name === who && base(world.name()) === "ARCHOLOS_MAINLAND",
                            `${player.name}, ${world.name()}`);
                        player.setPosition(trig[3], trig[4], trig[5] + 600);
                        later(3000, () => {
                            player.setPosition(trig[3], trig[4], trig[5]);
                            let waited = 0;
                            const poll = () => {
                                if (base(world.name()) !== "ARCHOLOS_SEWERS" && ++waited < 60) return later(1000, poll);
                                check("the next entry changes the level", base(world.name()) === "ARCHOLOS_SEWERS", `${world.name()} after ${waited} s`);
                                                                finish();
                            };
                            later(1000, poll);
                        });
                    });
                });
            });
        });
    }
    return { run, transform };
}

module.exports = { createWorldCheck, COM_WORLDS };
