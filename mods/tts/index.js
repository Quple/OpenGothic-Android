// Dialogue reader: reads the lines of the dialogues with the speech synthesizer of the phone (the object `tts`, Android).
// The game does not read anything by itself: it asks the mods about every line (the event dialog:line), and a line that a mod
// reads with tts.speak lasts as long as it is read, and its recording is silent.

const OFF = 0, UNVOICED = 1, ALL = 2;
const MODES = ["Off", "Only lines without a recording", "All lines (recordings are silent)"];
const VOICES = ["Man", "Woman"];

let mode   = storage.get("mode", OFF);       // OFF, UNVOICED, ALL
let female = storage.get("female", 0);       // 0 man, 1 woman
let speed  = storage.get("speed", 100);      // percent

function save() {
    storage.set("mode", mode);
    storage.set("female", female);
    storage.set("speed", speed);
}

events.on("ready", () => {
    // the synthesizer needs a moment to start, the first line should not wait for it
    if (mode !== OFF) tts.start();
});

events.on("dialog:line", (line) => {
    if (mode === OFF) return;
    if (mode === UNVOICED && line.recorded) return;
    // `voice` is the number of the voice of the speaker: every character has his own pitch
    tts.speak(line.text, { voice: line.voice, female: female === 1, speed });
});

events.on("shutdown", () => {
    tts.stop();
    save();
});

ui.tab("Reader", () => {
    const h = ui.fontSize() * 2.3;

    ui.text("Dialogue reader");
    ui.textDisabled(tts.isReady() ? "The speech synthesizer is ready."
        : GothicJS.platform === "android" ? "The speech synthesizer starts when a mode is chosen."
        : "There is no speech synthesizer on this platform.");
    ui.separator();

    ui.text("Reading:");
    MODES.forEach((name, i) => {
        if (ui.button((mode === i ? "[x] " : "[ ] ") + name + "##mode" + i, -1, h)) {
            mode = i;
            if (mode !== OFF) tts.start(); else tts.stop();
            save();
        }
    });

    ui.spacing();
    ui.text("Voice:");
    VOICES.forEach((name, i) => {
        if (i > 0) ui.sameLine();
        if (ui.button((female === i ? "[x] " : "[ ] ") + name + "##voice" + i, ui.width() / 2 - ui.fontSize() * 0.3, h)) {
            female = i;
            save();
        }
    });

    ui.spacing();
    ui.text(`Reading speed: ${speed}%`);
    const step = (label, delta) => {
        if (ui.button(label, ui.width() / 2 - ui.fontSize() * 0.3, h)) {
            speed = Math.max(50, Math.min(200, speed + delta));
            save();
        }
    };
    step("Slower", -10);
    ui.sameLine();
    step("Faster", 10);

    ui.spacing();
    if (ui.button("Test", -1, h)) {
        tts.speak("Witaj, wędrowcze. Tak brzmi czytanie dialogów.", { voice: 0, female: female === 1, speed });
    }
});

console.registerCommand("tts", ({ args }) => {
    if (args.length) tts.speak(args.join(" "), { voice: 0, female: female === 1, speed });
    else console.log(`mode ${MODES[mode]}, voice ${VOICES[female]}, speed ${speed}%, ready: ${tts.isReady()}`);
}, "tts [text] - reads the text, without it shows the settings");
