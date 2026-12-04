// comcheck charge [INSTANCE]: a monster put 6 m from the player (G2 monsters do not see him farther) attacks him: it comes to the
// range of its blow (under 3 m) within 15 s and does not strafe while it is far (over 4 m); then it is removed (the next checks). The original (oCNpc::FindNextFightAction) chooses the table of the fight
// by the range: W (the blow), G (G1: 3 times the blow), FK (30 m, MY_FK_FOCUS); the young scavenger of G1 (FAI_MONSTER_COWARD,
// MY_W_NOFOCUS: strafe and wait) only strafed far from the hero when the tables of G and FK were not used.
// The last line is "charge: N passed, M failed".
"use strict";

function createChargeCheck({ debug, player, npcs, console, later }) {
    const results = [];
    function check(name, ok, detail) {
        results.push({ name, ok: !!ok });
        const line = `${ok ? "PASS" : "FAIL"} charge ${name}${detail ? ": " + detail : ""}`;
        if (ok) console.log(line); else console.error(line);
    }
    function finish() {
        const fail = results.filter(r => !r.ok).length;
        console.log(`charge: ${results.length - fail} passed, ${fail} failed`);
    }

    const groundY = (x, z, top) => Number(String(debug.groundScan(x, z, x, z, 1, top)[0] || "").split(" ")[2]);
    // an open path of 6 m from the player: the ground every metre is near the height of the player (no wall, rock or chasm);
    // the player is moved to the waypoints near him until one has it
    function openPath() {
        const here = () => {
            const p = player.position;
            for (let k = 0; k < 8; ++k) {
                const a = k * Math.PI / 4;
                let ok = true, y = p.y;
                for (let r = 100; r <= 600 && ok; r += 100) {
                    y = groundY(p.x + Math.cos(a) * r, p.z + Math.sin(a) * r, p.y + 500);
                    ok = isFinite(y) && Math.abs(y - p.y) < 150;
                }
                if (ok) return { x: p.x + Math.cos(a) * 600, y: y + 20, z: p.z + Math.sin(a) * 600 };
            }
            return null;
        };
        let at = here();
        for (const n of at ? [] : debug.points("", 3000)) {
            if (!player.teleport(n)) continue;
            if ((at = here())) break;
        }
        return at;
    }

    function run(instance) {
        results.length = 0;
        const name = String(instance || "YSCAVENGER").toUpperCase();
        const at = openPath();
        check("an open path of 6 m", !!at, at ? `${Math.round(at.x)} ${Math.round(at.z)}` : "none near the waypoints");
        if (!at) return finish();
        const { x, y, z } = at;
        const m = npcs.spawn(name, x, y, z, 0);
        check(`${name} spawns`, !!(m && m.valid), `${Math.round(x)} ${Math.round(y)} ${Math.round(z)}`);
        if (!m || !m.valid) return finish();
        const t0 = Date.now();
        // the player must not die (a wolf of G1 kills him between two heals): the god mode for the time of the check
        const god = debug.god();
        debug.god(true);
        let closest = 1e9, reached = -1, farStrafe = 0;
        const step = () => {
            player.setHealth(player.maxHealth);
            const a = m.position, b = player.position;
            const d = Math.hypot(a.x - b.x, a.z - b.z);
            const anim = (m.animation() || []).map(l => l[0]).join("+");
            closest = Math.min(closest, d);
            if (d < 300 && reached < 0) reached = Date.now() - t0;
            if (d > 400 && /STRAFE/.test(anim)) farStrafe += 1;
            if (Date.now() - t0 < 15000 && !m.dead) return later(150, step);
            check(`${name} comes to the player`, reached >= 0, `the closest ${Math.round(closest)}, in ${reached} ms`);
            check(`${name} does not strafe far from the player`, farStrafe === 0, `${farStrafe} samples of a strafe over 4 m`);
            if (m.valid) m.remove();
            player.setHealth(player.maxHealth);
            debug.god(god);
            finish();
        };
        later(150, step);
    }
    return { run };
}

module.exports = { createChargeCheck };
