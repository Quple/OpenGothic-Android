// comcheck catinv: the inventory categories of CoM (CATINV_* of the scripts, hooked in oCItemContainer and oCNpcInventory)
// against the inventory window of OpenGothic. What the hooks do in the original, by the bytecode of the mod:
//  - CATINV_OPEN: a chest, a trade or a body opens at the first category, the own inventory keeps its category
//  - CATINV_DEADRESETCATEGORY: the body of a dead character opens at the first category
//  - CATINV_RIGHT/LEFT with Shift, CATINV_SETCATEGORY: the next category, it stops at the first and the last
//  - CATINV_HANDLEEVENT: Home/End the first and the last item, Shift+Home/End the first and the last category,
//    the key of the weapon goes to the other list of a chest or of a trade (CATINV_SWITCHCONTAINER)
//  - CATINV_MANIPULATECREATELIST: a list shows only the items of the category (INV_CAT_GROUPS)
//  - CATINV_PREVENTCLOSEDEADINV: a body stays open while it has items in another category
//  - APPLYSOMESETTINGS_HOOK: after the main menu the option invCatG1Mode is read again (no category "all")
// Every step says PASS or FAIL with what it read; the last line is "catinv: N passed, M failed".
"use strict";

function createCatInvCheck({ debug, player, npcs, console, later }) {
    const results = [];
    // the touch screen has tabs for the categories and no keys of the keyboard: the same states, set by the tabs
    const touch = debug.uiCategory();
    function skip(name) { console.log(`SKIP catinv ${name}: the touch screen has no keys`); }
    function catTo(index) {
        if (touch) { debug.uiCategory(index); return; }
        key("Home", true);
        for (let i = 0; i < index; ++i) key("Right", true);
    }

    function call(name, args) {
        const r = debug.call(name, args, {});
        if (!r.ok) throw new Error(`${name}: ${r.error}`);
        return r.result;
    }
    function sym(name) {
        const s = debug.symbol(name);
        return s ? s.value : undefined;
    }
    function inv() { return debug.uiInventory(false); }
    function has(list, item) { return list.some(x => x.startsWith(item + ":")); }
    function check(name, ok, detail) {
        results.push({ name, ok: !!ok });
        const line = `${ok ? "PASS" : "FAIL"} catinv ${name}${detail ? ": " + detail : ""}`;
        if (ok) console.log(line); else console.error(line);
    }
    function key(k, shift) {
        if (!debug.uiKey(k, !!shift)) throw new Error(`no key ${k}`);
    }
    function closeAll() {
        for (let i = 0; i < 3 && inv() && inv().state !== "Closed"; ++i) key("Escape");
    }
    function spawnInFront(name, dist) {
        const p = player.position;
        const a = player.rotation * Math.PI / 180;
        const npc = npcs.spawn(name, p.x + Math.cos(a) * dist, p.y, p.z + Math.sin(a) * dist, player.rotation + 180);
        if (!npc || !npc.valid) throw new Error(`cannot spawn ${name}`);
        debug.parkNpc(npc);
        return npc;
    }

    const steps = [];
    let trader = null;
    let body = null;
    let start = null; // the chests move the player: the place is given back at the end (the next check spawns in front of him)

    // the own inventory
    steps.push(() => {
        closeAll();
        const p = player.position;
        start = [p.x, p.y, p.z];
        for (const [item, n] of [["ITMW_1H_MIL_SWORD", 1], ["ITFO_APPLE", 3], ["ITPO_HEALTH_01", 2], ["ITRI_PROT_FIRE_01", 1]])
            if (!player.hasItem(item)) player.addItem(item, n);
        call("CATINV_SETCATEGORY", [0]);
        let s = debug.uiInventory(true);
        check("own inventory opens", s && s.state === "Equip", JSON.stringify(s && s.state));
        if (touch) {
            catTo(1);
            s = inv();
            check("tab: weapons", s.scriptCategory === 1 && has(s.mine, "ITMW_1H_MIL_SWORD") && !has(s.mine, "ITFO_APPLE"),
                `category ${s.scriptCategory}, ${s.mine.length} items`);
            for (const n of ["Shift+Left/Right/Home/End", "Home and End"]) skip(n);
        } else {
            key("Left", true);
            s = inv();
            check("Shift+Left stops at the first category", s.scriptCategory === 0, `category ${s.scriptCategory}`);
            key("Right", true);
            s = inv();
            check("Shift+Right: weapons", s.scriptCategory === 1 && has(s.mine, "ITMW_1H_MIL_SWORD") && !has(s.mine, "ITFO_APPLE"),
                `category ${s.scriptCategory}, ${s.mine.length} items`);
            key("End", true);
            s = inv();
            check("Shift+End: the last category", s.scriptCategory === 8, `category ${s.scriptCategory}`);
            key("Right", true);
            s = inv();
            check("Shift+Right stops at the last category", s.scriptCategory === 8, `category ${s.scriptCategory}`);
            key("Home", true);
            s = inv();
            check("Shift+Home: the first category", s.scriptCategory === 0, `category ${s.scriptCategory}`);
            key("End");
            s = inv();
            check("End: the last item", s.mine.length > 1 && s.sel === s.mine.length - 1, `sel ${s.sel} of ${s.mine.length}`);
            key("Home");
            s = inv();
            check("Home: the first item", s.sel === 0, `sel ${s.sel}`);
        }
        catTo(5);
        s = inv();
        check("food shows only food", s.scriptCategory === 5 && has(s.mine, "ITFO_APPLE") && !has(s.mine, "ITMW_1H_MIL_SWORD") && !has(s.mine, "ITPO_HEALTH_01"),
            `category ${s.scriptCategory}: ${s.mine.join(" ")}`);
        // CATINV_NPCINVINSERT: an item that comes while the category is shown is in the list at once
        player.addItem("ITFO_CHEESE", 1);
        s = inv();
        check("a new item shows at once", has(s.mine, "ITFO_CHEESE"), s.mine.join(" "));
        key("Escape");
        s = debug.uiInventory(true);
        check("the own inventory keeps its category", s.scriptCategory === 5, `category ${s.scriptCategory}`);
        key("Escape");
    });

    // a trade
    steps.push(() => {
        trader = spawnInFront("BAU_719_BAKER", 250);
        trader.addItem("ITFO_APPLE", 2);
        trader.addItem("ITMW_1H_MIL_SWORD", 1);
        player.openTrade(trader);
        let s = inv();
        check("trade opens at the first category", s.state === "Trade" && s.scriptCategory === 0, `${s.state}, category ${s.scriptCategory}`);
        if (touch) skip("the key of the weapon");
        else {
            const before = s.active;
            key("weapon");
            s = inv();
            const after = s.active;
            key("weapon");
            s = inv();
            check("the key of the weapon switches the list", before !== after && s.active === before, `${before} -> ${after} -> ${s.active}`);
        }
        catTo(1);
        s = inv();
        check("trade: weapons in both lists", s.scriptCategory === 1 && has(s.mine, "ITMW_1H_MIL_SWORD") && !has(s.mine, "ITFO_APPLE") &&
            !has(s.other, "ITFO_APPLE"), `mine ${s.mine.join(" ")} | other ${s.other.join(" ")}`);
        key("Escape");
        trader.remove();
        trader = null;
    });

    // a body
    steps.push(() => {
        call("CATINV_SETCATEGORY", [5]);
        body = spawnInFront("BAU_719_BAKER", 150);
        body.addItem("ITFO_APPLE", 1);
        body.setFlags(0); // the characters of CoM are immortal until the story lets them die
        body.kill();
    });
    steps.push(() => {
        const opened = debug.uiInteract(body);
        let s = inv();
        check("a body opens at the first category", opened && s.state === "Ransack" && s.scriptCategory === 0,
            `${opened} ${s.state}, category ${s.scriptCategory}, other ${s.other.join(" ")}`);
        catTo(1);
        s = inv();
        check("body: weapons only", s.other.length > 0 && s.other.every(x => x.startsWith("ITMW_") || x.startsWith("ITRW_")),
            `other ${s.other.join(" ")}`);
        for (let n = 0; n < 10 && inv().other.length > 0 && inv().state === "Ransack"; ++n) key("action");
        s = inv();
        check("the weapons are taken", s.other.length === 0, `other ${s.other.join(" ")}`);
    });
    steps.push(() => {
        // a tick later: the body still has the apple in another category
        const s = inv();
        check("the body stays open with items in another category", s.state === "Ransack", s.state);
        catTo(0);
        // CoM draws the loot of a body again at the death (ITMW_SENSE_GENERATE), the other items are not known before
        check("the rest is in the first category", inv().other.length > 0 && !inv().other.some(x => x.startsWith("ITMW_")), inv().other.join(" "));
        closeAll();
        if (body && body.valid) body.remove();
        body = null;
    });

    // a chest near the player: the player stands at the point where the chest is used (the game walks him there)
    let chest = "";
    let chestOpen = false;
    const chestTries = [];
    for (let t = 0; t < 3; ++t) {
        steps.push(() => {
            if (chestOpen) return 0;
            const tags = debug.containers(3000);
            chest = tags[t] || "";
            if (!chest) return 0;
            call("CATINV_SETCATEGORY", [5]);
            debug.setLock(chest, ""); // the hero of the start has no lockpicks: the lock is not what is checked
            const p = debug.mobPoint(chest);
            if (!p) return 0;
            player.setPosition(p[0], p[1] + 20, p[2]);
            return 1500;
        });
        steps.push(() => {
            if (chestOpen || !chest) return 0;
            const r = debug.uiInteract(chest);
            chestTries.push(`${chest} ${r} ${inv().state}`);
            if (inv().state !== "Chest") { closeAll(); return 2500; } // "too far" is said by the hero: wait for the end
            chestOpen = true;
            const s = inv();
            check("a chest opens at the first category", s.scriptCategory === 0, `${chest}: category ${s.scriptCategory}`);
            if (touch) skip("chest: the key of the weapon");
            else {
                const before = s.active;
                key("weapon");
                check("chest: the key of the weapon switches the list", inv().active !== before, `${before} -> ${inv().active}`);
            }
            closeAll();
            return 0;
        });
    }
    steps.push(() => {
        if (!chestOpen) console.log(`SKIP catinv chest: no container within 30 m opened (${chestTries.join(", ")})`);
        return 0;
    });

    // the option invCatG1Mode of the menu of CoM, read again after the main menu
    let g1Before = 0;
    steps.push(() => {
        closeAll();
        g1Before = sym("CATINV_G1MODE");
        call("CATINV_SETCATEGORY", [0]);
        call("MEM_SETGOTHOPT", ["GAME", "invCatG1Mode", "1"]);
        key("Escape");
        check("the main menu opens", debug.uiMenu(), "");
        key("Escape");
    });
    steps.push(() => {
        check("the main menu closes", !debug.uiMenu(), "");
        check("after the menu the G1 mode is on", sym("CATINV_G1MODE") === 1 && sym("CATINV_ACTIVECATEGORY") >= 1,
            `CATINV_G1MODE ${sym("CATINV_G1MODE")} (before ${g1Before}), category ${sym("CATINV_ACTIVECATEGORY")}`);
        debug.uiInventory(true);
        catTo(0);
        check("G1 mode: no category all", inv().scriptCategory === 1, `category ${inv().scriptCategory}`);
        closeAll();
        call("MEM_SETGOTHOPT", ["GAME", "invCatG1Mode", "0"]);
        key("Escape");
        key("Escape");
    });
    steps.push(() => {
        check("after the menu the G1 mode is off again", sym("CATINV_G1MODE") === 0, `CATINV_G1MODE ${sym("CATINV_G1MODE")}`);
        if (start) player.setPosition(start[0], start[1], start[2]);
        return 1500;
    });

    function run() {
        results.length = 0;
        let i = 0;
        const next = () => {
            if (i >= steps.length) {
                const fail = results.filter(r => !r.ok).length;
                console.log(`catinv: ${results.length - fail} passed, ${fail} failed`);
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

module.exports = { createCatInvCheck };
