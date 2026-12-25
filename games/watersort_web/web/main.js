import { createBloodyWebGpuExecutor } from "./vendor/bloody_webgpu.js";
import { BloodyWebAudio } from "./vendor/bloody_webaudio.js";
import { attachWebInput, fitCanvasDpr, domCodeToHid } from "./vendor/bloody_webinput.js";

const CLIPS = [
  "select1", "select2", "select3", "deselect",
  "pour01", "pour02", "pour03", "pour04", "pour11", "pour12", "pour13",
  "pour21", "pour22", "pour31",
  "done", "tube", "invalid", "undo", "restart", "pause", "resume", "won",
];
const SAVE_KEY = "watersort_save_v1";

const canvas = document.getElementById("game");
const statusLine = document.getElementById("status");

let running = false;
let booting = false;
let exp = null;
let executor = null;
let audio = null;
let input = null;
let pendingPointerBits = 0;
const pendingHids = new Set();

function setStatus(text, error = false) {
  statusLine.textContent = text;
  statusLine.classList.toggle("error", error);
  statusLine.classList.remove("hidden");
}

function hideStatus() {
  statusLine.classList.add("hidden");
}

function writeScratch(bytes) {
  const ptr = exp.ws_wasm_scratch_ptr(bytes.length) >>> 0;
  if (!ptr) throw new Error("Could not allocate Wasm scratch memory.");
  new Uint8Array(exp.memory.buffer, ptr, bytes.length).set(bytes);
}

function drainGpu() {
  const ptr = exp.ws_wasm_cmd_ptr() >>> 0;
  const len = exp.ws_wasm_cmd_len() >>> 0;
  if (ptr && len) executor.execute(exp.memory, ptr, len);
}

function drainAudio() {
  const len = exp.ws_wasm_audio_len() >>> 0;
  if (!len) return;
  const ptr = exp.ws_wasm_audio_ptr() >>> 0;
  if (ptr) audio.drainEvents(exp.memory, ptr, len);
}

function syncInput() {
  const hid = input.getHidWords();
  for (const code of pendingHids) {
    if (code > 0 && code < 256) {
      const idx = code >>> 5;
      hid[idx] = (hid[idx] | (1 << (code & 31))) >>> 0;
    }
  }
  pendingHids.clear();
  exp.ws_wasm_set_hid(
    hid[0] >>> 0, hid[1] >>> 0, hid[2] >>> 0, hid[3] >>> 0,
    hid[4] >>> 0, hid[5] >>> 0, hid[6] >>> 0, hid[7] >>> 0,
  );
  const ptr = input.getPointer();
  const buttons = (ptr.buttons | pendingPointerBits) >>> 0;
  pendingPointerBits = 0;
  exp.ws_wasm_set_pointer(ptr.x, ptr.y, buttons, ptr.wheel);
  const pads = input.pollGamepads();
  if (pads) {
    for (let slot = 0; slot < 4; slot++) {
      const st = pads[slot];
      if (st) {
        exp.ws_wasm_set_pad(
          slot, 1, st.buttons >>> 0,
          st.lx, st.ly, st.rx, st.ry, st.lt, st.rt,
        );
      } else {
        exp.ws_wasm_set_pad(slot, 0, 0, 0, 0, 0, 0, 0, 0);
      }
    }
  }
}

function flushSave() {
  const len = exp.ws_wasm_save_len() >>> 0;
  if (!len) return;
  const ptr = exp.ws_wasm_save_ptr() >>> 0;
  if (ptr) {
    try {
      const bytes = new Uint8Array(exp.memory.buffer, ptr, len);
      localStorage.setItem(SAVE_KEY, new TextDecoder().decode(bytes));
    } catch (_) {}
  }
  exp.ws_wasm_save_ack();
}

async function fetchBytes(url) {
  const response = await fetch(url, { cache: "no-cache" });
  if (!response.ok) throw new Error(`Could not load ${url} (${response.status}).`);
  return new Uint8Array(await response.arrayBuffer());
}

function enableAudioOnGesture() {
  if (!audio) return;
  try {
    const pending = audio.unlock();
    if (pending && typeof pending.catch === "function") pending.catch(() => {});
  } catch (_) {}
}

// Browsers keep WebAudio suspended until the first user gesture. Calling
// unlock() now creates the context (still suspended) so clips can be defined;
// this resumes it on the first click, tap or key press, before the game's input
// is sampled for that frame.
window.addEventListener("pointerdown", enableAudioOnGesture, { capture: true });
window.addEventListener("keydown", enableAudioOnGesture, { capture: true });
window.addEventListener("touchstart", enableAudioOnGesture, { capture: true, passive: true });

async function boot() {
  if (booting || running) return;
  booting = true;

  try {
    if (!navigator.gpu) {
      throw new Error("WebGPU is not available in this browser. Try a recent Chrome, Edge, Safari or Firefox with WebGPU enabled.");
    }
    const adapter = await navigator.gpu.requestAdapter();
    if (!adapter) throw new Error("No WebGPU adapter was found on this device.");
    const device = await adapter.requestDevice();
    device.addEventListener?.("uncapturederror", (event) => {
      console.error("WebGPU error:", event.error?.message || event.error);
    });
    device.lost?.then(() => {
      if (!running) return;
      running = false;
      setStatus("The graphics device was lost. Reload the page to continue.", true);
    });

    const context = canvas.getContext("webgpu");
    if (!context) throw new Error("This browser could not create a WebGPU canvas.");
    const format = navigator.gpu.getPreferredCanvasFormat();
    const formatCode = format === "rgba8unorm" ? 0 : 1;
    context.configure({ device, format, alphaMode: "opaque" });

    audio = new BloodyWebAudio();
    enableAudioOnGesture();

    const wasmResponse = await fetch("./watersort.wasm", { cache: "no-cache" });
    if (!wasmResponse.ok) throw new Error("Could not load watersort.wasm.");
    const { instance } = await WebAssembly.instantiate(await wasmResponse.arrayBuffer(), {});
    exp = instance.exports;
    if (typeof exp.__wasm_call_ctors === "function") exp.__wasm_call_ctors();
    if ((exp.ws_wasm_init(formatCode) >>> 0) !== 1) {
      throw new Error("Could not initialise the game module.");
    }

    const syncSize = () => {
      const dpr = fitCanvasDpr(canvas, 2.0);
      const rect = canvas.getBoundingClientRect();
      const w = Math.max(1, Math.round(rect.width));
      const h = Math.max(1, Math.round(rect.height));
      exp.ws_wasm_set_canvas(w, h, dpr);
    };
    syncSize();
    if (typeof ResizeObserver === "function") new ResizeObserver(syncSize).observe(canvas);
    window.addEventListener("resize", syncSize);
    window.addEventListener("orientationchange", syncSize);

    try {
      const saved = localStorage.getItem(SAVE_KEY);
      if (saved) {
        const bytes = new TextEncoder().encode(saved);
        writeScratch(bytes);
        exp.ws_wasm_load_save();
      }
    } catch (_) {}

    writeScratch(await fetchBytes("./fonts.bin"));
    if ((exp.ws_wasm_load_fonts() >>> 0) !== 1) {
      throw new Error("Could not load fonts.bin.");
    }

    for (let i = 0; i < CLIPS.length; i++) {
      writeScratch(await fetchBytes(`./assets/${CLIPS[i]}.wav`));
      if ((exp.ws_wasm_add_wav(i) >>> 0) !== 1) {
        throw new Error(`Could not decode assets/${CLIPS[i]}.wav.`);
      }
    }
    exp.ws_wasm_finish_audio();

    executor = createBloodyWebGpuExecutor(device, context, format);
    drainGpu();
    drainAudio();

    input = attachWebInput(canvas, {
      onPointerDown: (_x, _y, bit) => { pendingPointerBits |= bit; },
    });
    window.addEventListener("keydown", (event) => {
      if (running && !event.repeat) pendingHids.add(domCodeToHid(event.code));
    });
    syncSize();

    running = true;
    booting = false;
    hideStatus();

    let last = performance.now();
    const frame = (now) => {
      if (!running) return;
      let dt = (now - last) / 1000;
      last = now;
      if (dt < 0) dt = 0;
      if (dt > 0.1) dt = 0.1;
      try {
        syncInput();
        const ok = exp.ws_wasm_step_frame(dt) >>> 0;
        if (!ok && !frame.warned) {
          frame.warned = true;
          console.error("Water Sort: step_frame returned 0");
        }
        drainGpu();
        drainAudio();
        flushSave();
      } catch (err) {
        console.error(err);
        running = false;
        setStatus(err && err.message ? err.message : String(err), true);
        return;
      }
      requestAnimationFrame(frame);
    };
    requestAnimationFrame(frame);
  } catch (err) {
    console.error(err);
    booting = false;
    running = false;
    setStatus(err && err.message ? err.message : String(err), true);
  }
}

boot();
