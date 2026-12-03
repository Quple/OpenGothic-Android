// comcheck crafting auto: the preview of a recipe of CoM in the menu of a crafting dialog (CRAFTINGVIEW_UPDATE, hooked in
// oCInformationManager::Update; OpenGothic calls CRAFTINGVIEW_SHOW/HIDE of the mod when the selected choice changes,
// DirectMemory::eventDialogChoice). By the bytecode of the mod: the selected choice of a known recipe shows the preview
// (CRAFTINGVIEW_ISOPEN, CV_CURRENTITEM = the recipe), another choice hides it. The hero learns a recipe of a mana potion
// (ITRE_POTIONMANA_BLUEPLANT, alchemy 3) and uses an alchemy table by its script (POTIONALCHEMY_S1).
// Then the typed answer of a dialog (ZCVIEWDIALOGCHOICE__HANDLEEVENT_HOOK; OpenGothic: the "?Name" choice opens a field,
// the text goes to INFOMANAGERANSWER): the stray dog of CoM (NONE_13336_DOGGO) is taken home and gets a name.
// The last line is "crafting: N passed, M failed".
"use strict";

function createCraftCheck({ debug, player, npcs, console, later }) {
    const results = [];
    let autoBefore = true;
    let dog = null;

    function call(name, args, ctx) {
        const r = debug.call(name, args, ctx || {});
        if (!r.ok) throw new Error(`${name}: ${r.error}`);
        return r.result;
    }
    function sym(name) { const s = debug.symbol(name); return s ? s.value : undefined; }
    function check(name, ok, detail) {
        results.push({ name, ok: !!ok });
        const line = `${ok ? "PASS" : "FAIL"} crafting ${name}${detail ? ": " + detail : ""}`;
        if (ok) console.log(line); else console.error(line);
    }
    function dlg() { return debug.uiDialog() || { active: false, choices: [], sel: 0 }; }
    function view() { return `open ${sym("CRAFTINGVIEW_ISOPEN")}, item ${sym("CV_CURRENTITEM")}`; }
    function selectTitle(part) {
        const d = dlg();
        const i = d.choices.findIndex(c => c.includes(part));
        if (i < 0) return false;
        for (let n = 0; n < 10 && dlg().sel !== i; ++n) debug.uiKey(dlg().sel < i ? "Down" : "Up");
        return dlg().sel === i;
    }

    const recipe = debug.symbol("RECIPE_ITPO_MANA_BLUEPLANT");
    const steps = [];
    steps.push(() => {
        autoBefore = debug.autoChoices();
        debug.autoChoices(false);
        call("NPC_SETTALENTSKILL", [player, sym("NPC_TALENT_ALCHEMY"), 3]);
        player.addItem("ITRE_POTIONMANA_BLUEPLANT", 1);
        call("AI_USEITEM", [player, debug.symbol("ITRE_POTIONMANA_BLUEPLANT").index]);
        return 4000;
    });
    steps.push(() => {
        call("POTIONALCHEMY_S1", [], { self: player });
        return 3000;
    });
    steps.push(() => {
        const d = dlg();
        check("the menu of the alchemy table opens", d.active && d.choices.length > 1, d.choices.join(" | "));
        debug.uiKey("Return"); // the first group: the regenerating potions
        return 2000;
    });
    steps.push(() => {
        check("the group of the mana potions", selectTitle("many"), dlg().choices.join(" | "));
        debug.uiKey("Return");
        return 2000;
    });
    steps.push(() => {
        const d = dlg();
        const known = d.choices.findIndex(c => c.includes("("));
        check("the learnt recipe is in the list", known >= 0, d.choices.join(" | "));
        check("the choice back: no preview", d.sel !== known && sym("CRAFTINGVIEW_ISOPEN") === 0, view());
        if (known >= 0) for (let n = 0; n < 10 && dlg().sel !== known; ++n) debug.uiKey("Down");
        return 1000;
    });
    steps.push(() => {
        check("the recipe selected: the preview of it", sym("CRAFTINGVIEW_ISOPEN") === 1 && recipe && sym("CV_CURRENTITEM") === recipe.index,
            `${view()}, the recipe ${recipe && recipe.index}`);
        debug.uiKey("Down"); // back to the choice back
        return 1000;
    });
    steps.push(() => {
        check("another choice hides it", sym("CRAFTINGVIEW_ISOPEN") === 0, view());
        for (let n = 0; n < 6 && dlg().active; ++n) {
            if (!selectTitle("WRÓĆ") && !selectTitle("KONIEC")) break;
            debug.uiKey("Return");
        }
        return 2000;
    });
    steps.push(() => {
        check("the menu closes without a preview", !dlg().active && sym("CRAFTINGVIEW_ISOPEN") === 0, `${dlg().active} ${view()}`);
        const p = player.position;
        dog = npcs.spawn("NONE_13336_DOGGO", p.x + 150, p.y, p.z, 0);
        if (!dog || !dog.valid) throw new Error("cannot spawn the dog");
        return 2000;
    });
    steps.push(() => {
        debug.uiInteract(dog);
        return 3000;
    });
    steps.push(() => {
        selectTitle("Zabierz"); // the first talk: "(Zabierz do domu)", the dog follows the hero
        debug.uiKey("Return");
        return 12000;
    });
    steps.push(() => {
        debug.uiInteract(dog);
        return 4000;
    });
    steps.push(() => {
        check("the dog offers a name", selectTitle("Nadaj"), dlg().choices.join(" | "));
        debug.uiKey("Return");
        return 3000;
    });
    steps.push(() => {
        check("the answer is typed", dlg().choices.length === 1, dlg().choices.join(" | "));
        debug.uiKey("Return"); // the field opens
        return 1000;
    });
    steps.push(() => {
        for (const k of ["B", "U", "R", "E", "K"]) debug.uiKey(k);
        debug.uiKey("Return");
        return 4000;
    });
    steps.push(() => {
        check("the dog has the typed name", dog.name === "Burek" && sym("INFOMANAGERANSWER") === "Burek" && !dlg().choices.some(c => c.includes("Nadaj")),
            `${dog.name}, INFOMANAGERANSWER ${sym("INFOMANAGERANSWER")}, ${dlg().choices.join(" | ")}`);
        for (let n = 0; n < 4 && dlg().active; ++n) {
            if (!selectTitle("KONIEC") && !selectTitle("Skończ")) break;
            debug.uiKey("Return");
        }
        return 2000;
    });
    steps.push(() => {
        if (dog && dog.valid) dog.remove();
        dog = null;
        debug.autoChoices(autoBefore);
        return 1;
    });

    function run() {
        results.length = 0;
        let i = 0;
        const next = () => {
            if (i >= steps.length) {
                const fail = results.filter(r => !r.ok).length;
                console.log(`crafting: ${results.length - fail} passed, ${fail} failed`);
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

module.exports = { createCraftCheck };
