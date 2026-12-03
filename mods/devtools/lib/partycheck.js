// comcheck partyfocus: the companions of CoM out of the focus (HIDEFOCUSFORPARTYMEMBERS_*, hooked in oCNpc::CollectFocusVob,
// oCAIHuman::CheckFocusVob, oCNpc::ToggleFocusVob and oCGame::UpdatePlayerStatus). By the bytecode of the mod: a character
// with AIVAR[15] (AIV_PARTYMEMBER) is not in the focus of a player who holds a weapon and the target switch skips him;
// without the weapon he is in the focus as anyone. The last line is "partyfocus: N passed, M failed".
"use strict";

function createPartyCheck({ debug, player, npcs, console, later }) {
    const results = [];
    let npc = null;

    function call(name, args) {
        const r = debug.call(name, args, {});
        if (!r.ok) throw new Error(`${name}: ${r.error}`);
        return r.result;
    }
    function check(name, ok, detail) {
        results.push({ name, ok: !!ok });
        const line = `${ok ? "PASS" : "FAIL"} partyfocus ${name}${detail ? ": " + detail : ""}`;
        if (ok) console.log(line); else console.error(line);
    }
    function idOf(n) { return n ? `${n.name || "?"} #${n.id}` : "nobody"; }
    function isNpc(n) { return !!n && !!npc && n.id === npc.id; }

    const steps = [];
    steps.push(() => {
        const sword = "ITMW_1H_MIL_SWORD";
        if (!player.hasItem(sword)) player.addItem(sword, 1);
        call("EQUIPITEM", [player, debug.symbol(sword).index]);
        call("NPC_CHANGEATTRIBUTE", [player, debug.symbol("ATR_STRENGTH").value, 100]);
        // nobody else near: the focus and the target switch see only the companion (a rat of the ship would win)
        for (const n of npcs.nearby(3000)) if (n.valid && n.id !== player.id) n.remove();
        const p = player.position;
        const a = player.rotation * Math.PI / 180;
        npc = npcs.spawn("BAU_719_BAKER", p.x + Math.cos(a) * 300, p.y, p.z + Math.sin(a) * 300, player.rotation + 180);
        if (!npc || !npc.valid) throw new Error("cannot spawn the companion");
        debug.parkNpc(npc);
        npc.setAiVar(15, 1);
        return 1000;
    });
    steps.push(() => {
        const f = debug.focus();
        check("without a weapon the companion is in the focus", isNpc(f.focus), idOf(f.focus));
        call("AI_READYMELEEWEAPON", [player]);
        return 2500;
    });
    steps.push(() => {
        check("the weapon is drawn", player.weaponState !== 0, `weaponState ${player.weaponState}`);
        const f = debug.focus();
        check("with a weapon the companion is not in the focus", !isNpc(f.focus), idOf(f.focus));
        debug.cycleTarget();
        check("the target switch skips the companion", !isNpc(debug.focus().locked), idOf(debug.focus().locked));
        npc.setAiVar(15, 0);
        return 1000;
    });
    steps.push(() => {
        const f = debug.focus();
        check("the same character without AIVAR[15] is in the focus", isNpc(f.focus) || isNpc(f.locked), idOf(f.focus));
        if (!debug.focus().locked) debug.cycleTarget();
        check("and the target switch takes him", isNpc(debug.focus().locked), idOf(debug.focus().locked));
        if (debug.focus().locked) debug.cycleTarget();
        call("AI_REMOVEWEAPON", [player]);
        return 1500;
    });
    steps.push(() => {
        if (npc && npc.valid) npc.remove();
        npc = null;
        return 1;
    });

    function run() {
        results.length = 0;
        let i = 0;
        const next = () => {
            if (i >= steps.length) {
                const fail = results.filter(r => !r.ok).length;
                console.log(`partyfocus: ${results.length - fail} passed, ${fail} failed`);
                return;
            }
            const step = steps[i++];
            let wait = 700;
            try {
                const w = step();
                if (typeof w === "number") wait = Math.max(w, 1);
            } catch (e) {
                check(`step ${i}`, false, String(e && e.message || e));
            }
            later(wait, next);
        };
        next();
    }
    return { run };
}

module.exports = { createPartyCheck };
