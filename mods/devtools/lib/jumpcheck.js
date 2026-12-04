// comcheck jump: the jump of the player, sampled every 50 ms (debug.heroMove: the state of the movement and the position).
// A flat open place is looked for at the waypoints (the ground in 200 around it is level and nothing is over it), there the
// player jumps standing and running: he leaves the ground, lands within 2 s, nowhere hangs in the air (the same height for
// 300 ms while not on the ground) and does not fall faster than a free fall. Then the start of CoM on the ship: running into
// the wall with a jump (the climb and the objects over the head, Npc::tryTranslate) must not throw the player up or through the
// floor; at the hatch of the ship the player stays under the grate. The last line is "jump: N passed, M failed".
"use strict";

const FREE_FALL = 12;   // cm per ms: the most the speed of a fall gets in 2 s of the gravity of OpenGothic (with a margin)

function createJumpCheck({ debug, player, world, console, later }) {
    const results = [];
    function check(name, ok, detail) {
        results.push({ name, ok: !!ok });
        const line = `${ok ? "PASS" : "FAIL"} jump ${name}${detail ? ": " + detail : ""}`;
        if (ok) console.log(line); else console.error(line);
    }
    function sample() {
        const m = String(debug.heroMove() || "").split(" ").map(Number);
        return { t: Date.now(), state: m[0], y: m[5], x: m[4], z: m[6] };
    }
    // samples every 50 ms for ms, then done(trace)
    function record(ms, done) {
        const trace = [sample()];
        const end = Date.now() + ms;
        const step = () => {
            trace.push(sample());
            if (Date.now() < end) return later(50, step);
            done(trace);
        };
        later(50, step);
    }
    // the flight of a trace: the highest point over the start, the time to the landing, the longest hang, the fastest fall
    function flight(trace) {
        // the trace in the log, for a failed check: state:height over the start, every 50 ms
        const y00 = trace[0].y;
        const text = trace.map(s => `${s.state}:${Math.round(s.y - y00)}`);
        for (let i = 0; i < text.length; i += 25) console.log(`  trace ${text.slice(i, i + 25).join(" ")}`);
        const y0 = trace[0].y;
        let top = 0, landed = -1, left = -1, hang = 0, fast = 0;
        let same = null;
        for (let i = 1; i < trace.length; ++i) {
            const s = trace[i], p = trace[i - 1];
            top = Math.max(top, s.y - y0);
            // in the air: not on the ground and not in the water (7 InWater, 8 Swim, 9 Dive: G1, a run into a lake)
            const air = s.state !== 0 && s.state < 7;
            if (air && left < 0) left = i;
            if (left >= 0 && landed < 0 && !air) landed = i;
            const dt = Math.max(1, s.t - p.t);
            fast = Math.max(fast, (p.y - s.y) / dt);
            if (air && Math.abs(s.y - p.y) < 0.5) {
                if (same === null) same = p.t;
                hang = Math.max(hang, s.t - same);
            } else {
                same = null;
            }
        }
        const airMs = left >= 0 && landed >= 0 ? trace[landed].t - trace[left].t : -1;
        return { top: Math.round(top), airMs, hang, fast: Math.round(fast * 10) / 10, dy: Math.round(trace[trace.length - 1].y - y0) };
    }
    function judge(name, f, needLeave) {
        check(`${name}: leaves the ground and lands`, (!needLeave || f.top > 20) && f.airMs > 0 && f.airMs < 2000,
            `up ${f.top}, in the air ${f.airMs} ms`);
        check(`${name}: does not hang in the air`, f.hang < 300, `the longest hang ${f.hang} ms`);
        check(`${name}: no fall faster than a free fall`, f.fast < FREE_FALL, `${f.fast} cm/ms`);
    }

    function flatPlace() {
        const names = debug.points("", 3000);
        for (const n of names) {
            if (!player.teleport(n)) continue;
            const p = player.position;
            const g = debug.groundScan(p.x - 200, p.z - 200, p.x + 200, p.z + 200, 100, p.y + 600).map(s => Number(s.split(" ")[2]));
            if (g.length < 25 || g.some(y => !isFinite(y))) continue;
            const lo = Math.min(...g), hi = Math.max(...g);
            if (hi - lo < 4) return { name: n, y: hi };
        }
        return null;
    }

    // the hatch of the ship of CoM (patch 086): the stairs lead under a flat grate at y -1528; walking to it and jumping, the
    // player stays under it (the body of the physics is thin and went through the bars onto its top)
    function hatch(done) {
        player.setPosition(-41338, -1770, -155218);
        player.setRotation(0);
        later(2000, () => {
            debug.heroKey("forward", true);
            later(3000, () => {
                debug.heroKey("jump", true);
                later(150, () => debug.heroKey("jump", false));
                record(3000, trace => {
                    debug.heroKey("forward", false);
                    const f = flight(trace);
                    const high = Math.max(...trace.map(s => s.y));
                    check("the hatch grate: the player stays under it", high < -1560, `the highest ${Math.round(high)} (the grate -1528)`);
                    check("the hatch grate: does not hang in the air", f.hang < 300, `the longest hang ${f.hang} ms`);
                    done();
                });
            });
        });
    }

    function run() {
        results.length = 0;
        // the flat place may be at a spawn of monsters (G1: OW_PATH_BLOODFLY11_SPAWN01): the god mode for the time of the check
        const god = debug.god();
        debug.god(true);
        const finish = () => {
            debug.god(god);
            const fail = results.filter(r => !r.ok).length;
            console.log(`jump: ${results.length - fail} passed, ${fail} failed`);
        };
        const ship = player.position;
        const shipRot = player.rotation;
        const place = flatPlace();
        check("a flat open place", !!place, place ? place.name : "none of the waypoints");
        if (!place) return finish();
        later(3000, () => {
            // one jump: the key is let go soon (held, the player jumps again on landing)
            debug.heroKey("jump", true);
            later(150, () => debug.heroKey("jump", false));
            record(2500, standing => {
                judge("standing", flight(standing), true);
                debug.heroKey("forward", true);
                later(1000, () => {
                    debug.heroKey("jump", true);
                    later(150, () => debug.heroKey("jump", false));
                    record(2500, running => {
                        debug.heroKey("forward", false);
                        const f = flight(running);
                        judge("running", f, true);
                        // the start (CoM: the ship): into the wall in front of it, with a jump
                        player.setPosition(ship.x, ship.y, ship.z);
                        player.setRotation(shipRot);
                        later(2000, () => {
                            debug.heroKey("forward", true);
                            later(1000, () => {
                                debug.heroKey("jump", true);
                                record(4000, wall => {
                                    debug.heroKey("jump", false);
                                    debug.heroKey("forward", false);
                                    const w = flight(wall);
                                    const low = Math.min(...wall.map(s => s.y));
                                    check("the start wall: not thrown through the floor", low > ship.y - 200 && !player.dead,
                                        `the lowest ${Math.round(low)} (start ${Math.round(ship.y)}), dead ${player.dead}`);
                                    check("the start wall: no fall faster than a free fall", w.fast < FREE_FALL, `${w.fast} cm/ms`);
                                    check("the start wall: does not hang in the air", w.hang < 300, `the longest hang ${w.hang} ms`);
                                    // the hatch is of the ship of CoM only; in another game the start is the wall
                                    if (/^ARCHOLOS_MAINLAND/i.test(String(world.name()))) hatch(finish); else finish();
                                });
                            });
                        });
                    });
                });
            });
        });
    }
    return { run };
}

module.exports = { createJumpCheck };
