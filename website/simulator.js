/* HaloDial v2.0 Interactive Circular Simulator + Neon Boot Animation */
(() => {
  const canvas = document.getElementById("dialCanvas");
  const bezel = document.getElementById("dialBezel");
  if (!canvas || !bezel) return;
  const ctx = canvas.getContext("2d");

  const SIZE = 480;
  const CX = 240;
  const CY = 240;
  canvas.width = SIZE;
  canvas.height = SIZE;

  const COL = {
    bg: "#0B0F17",
    bgDeep: "#070A10",
    track: "#1B2434",
    cyan: "#38BDF8",
    neonBlue: "#22D3EE",
    orange: "#FF6B1A",
    teal: "#14B8A6",
    text: "#F4F8FF",
    dim: "#94A3B8",
    amber: "#F59E0B",
    green: "#22C55E",
    surface: "#151D2B",
    border: "#334155",
    warm: "#FFB357",
    cool: "#DCEEFF",
  };

  const TRACKS = [
    { lang: "English", title: "Midnight City", artist: "M83" },
    { lang: "Malayalam", title: "തുള്ളാൻ തുടങ്ങിക്കോ..", artist: "ഡാൻസ് ഹിറ്റ്സ്" },
    { lang: "Hindi", title: "केसरिया", artist: "अरिजीत सिंह" },
    { lang: "Japanese", title: "夜に駆ける", artist: "YOASOBI" },
  ];

  const PRESETS = [
    { name: "Focus", dim: 100, temp: 5000, col: "#DCEEFF" },
    { name: "Cozy", dim: 55, temp: 2700, col: "#FFB357" },
    { name: "Sunset", dim: 40, temp: 2200, col: "#F97316" },
    { name: "Night", dim: 10, temp: 2200, col: "#818CF8" },
  ];

  const state = {
    booting: true,
    bootStart: performance.now(),
    screen: 0, // 0:Home, 1:Light, 2:Media, 3:Focus, 4:Settings
    vol: 64,
    muted: false,
    playing: true,
    trackIdx: 1, // Showcase native Malayalam right away
    lightOn: true,
    lightDim: 65,
    lightTemp: 3000,
    presetIdx: 1,
    focusMin: 25,
    focusRemSec: 25 * 60,
    focusRunning: false,
    lastFocusTick: performance.now(),
    brightness: 88,
    alwaysOn: false,
    homeNp: true,
    volHudUntil: 0,
    dragActive: false,
    lastAngle: 0,
    accumDelta: 0,
  };

  const screenBtns = Array.from(document.querySelectorAll("[data-screen]"));
  const bootBtn = document.getElementById("replayBootBtn");
  const langBtn = document.getElementById("cycleLangBtn");

  function syncChips() {
    screenBtns.forEach((btn) => {
      const idx = Number(btn.getAttribute("data-screen"));
      btn.classList.toggle("active", !state.booting && state.screen === idx);
    });
  }

  screenBtns.forEach((btn) => {
    btn.addEventListener("click", () => {
      state.booting = false;
      state.screen = Number(btn.getAttribute("data-screen"));
      state.volHudUntil = 0;
      syncChips();
    });
  });

  if (bootBtn) {
    bootBtn.addEventListener("click", () => {
      state.booting = true;
      state.bootStart = performance.now();
      state.volHudUntil = 0;
      syncChips();
    });
  }

  if (langBtn) {
    langBtn.addEventListener("click", () => {
      state.trackIdx = (state.trackIdx + 1) % TRACKS.length;
      state.playing = true;
      if (state.booting) {
        state.booting = false;
        state.screen = 2;
        syncChips();
      }
    });
  }

  function applyRotaryDelta(steps) {
    if (!steps) return;
    if (state.booting) {
      state.booting = false;
      syncChips();
      return;
    }
    if (state.screen === 0 || state.screen === 2) {
      state.muted = false;
      state.vol = Math.max(0, Math.min(100, state.vol + steps * 2));
      state.volHudUntil = performance.now() + 1200;
    } else if (state.screen === 1) {
      state.lightOn = true;
      state.lightDim = Math.max(5, Math.min(100, state.lightDim + steps * 4));
    } else if (state.screen === 3 && !state.focusRunning) {
      state.focusMin = Math.max(1, Math.min(60, state.focusMin + steps));
      state.focusRemSec = state.focusMin * 60;
    } else if (state.screen === 4) {
      state.brightness = Math.max(10, Math.min(100, state.brightness + steps * 5));
    }
  }

  // Wheel twist
  bezel.addEventListener(
    "wheel",
    (e) => {
      e.preventDefault();
      const dir = e.deltaY < 0 ? 1 : -1;
      applyRotaryDelta(dir);
    },
    { passive: false }
  );

  // Pointer drag around dial OR tap interactive zones
  let pointerDownPos = null;
  function getCanvasPos(e) {
    const r = canvas.getBoundingClientRect();
    return {
      x: ((e.clientX - r.left) / r.width) * SIZE,
      y: ((e.clientY - r.top) / r.height) * SIZE,
    };
  }

  bezel.addEventListener("pointerdown", (e) => {
    const p = getCanvasPos(e);
    pointerDownPos = p;
    state.dragActive = true;
    state.accumDelta = 0;
    state.lastAngle = Math.atan2(p.y - CY, p.x - CX);
    bezel.setPointerCapture(e.pointerId);
  });

  bezel.addEventListener("pointermove", (e) => {
    if (!state.dragActive) return;
    const p = getCanvasPos(e);
    const dist = Math.hypot(p.x - CX, p.y - CY);
    if (dist < 40) return;
    const ang = Math.atan2(p.y - CY, p.x - CX);
    let diff = ang - state.lastAngle;
    if (diff > Math.PI) diff -= Math.PI * 2;
    if (diff < -Math.PI) diff += Math.PI * 2;
    state.lastAngle = ang;
    state.accumDelta += diff;
    const stepRad = 0.16;
    if (Math.abs(state.accumDelta) >= stepRad) {
      const steps = Math.trunc(state.accumDelta / stepRad);
      state.accumDelta -= steps * stepRad;
      applyRotaryDelta(steps);
    }
  });

  bezel.addEventListener("pointerup", (e) => {
    if (!state.dragActive) return;
    state.dragActive = false;
    const p = getCanvasPos(e);
    const moved = pointerDownPos
      ? Math.hypot(p.x - pointerDownPos.x, p.y - pointerDownPos.y)
      : 99;
    if (moved < 12) {
      handleScreenTap(p.x, p.y);
    }
  });

  function handleScreenTap(x, y) {
    if (state.booting) {
      state.booting = false;
      syncChips();
      return;
    }
    if (state.volHudUntil > performance.now()) {
      state.volHudUntil = 0;
      return;
    }
    // Top pill zone cycles screen
    if (y < 76) {
      state.screen = (state.screen + 1) % 5;
      syncChips();
      return;
    }
    if (state.screen === 0) {
      // Home Now Playing pill -> Media
      if (state.homeNp && state.playing && y > 350 && y < 410) {
        state.screen = 2;
        syncChips();
      }
    } else if (state.screen === 1) {
      // Center power orb
      if (Math.hypot(x - CX, y - 216) < 62) {
        state.lightOn = !state.lightOn;
        return;
      }
      // 4 presets row around y=342
      if (y > 316 && y < 372) {
        const idx = Math.floor((x - 102) / 69);
        if (idx >= 0 && idx < 4) {
          state.presetIdx = idx;
          state.lightOn = true;
          state.lightDim = PRESETS[idx].dim;
          state.lightTemp = PRESETS[idx].temp;
        }
      }
    } else if (state.screen === 2) {
      if (Math.hypot(x - CX, y - 234) < 60) {
        state.playing = !state.playing;
        return;
      }
      if (y > 304 && y < 356) {
        if (x < 190) {
          state.trackIdx = (state.trackIdx + TRACKS.length - 1) % TRACKS.length;
        } else if (x > 290) {
          state.trackIdx = (state.trackIdx + 1) % TRACKS.length;
        } else {
          state.muted = !state.muted;
        }
      }
    } else if (state.screen === 3) {
      if (y > 328 && y < 376 && x > 245) {
        state.focusRunning = false;
        state.focusRemSec = state.focusMin * 60;
      } else {
        state.focusRunning = !state.focusRunning;
        state.lastFocusTick = performance.now();
      }
    } else if (state.screen === 4) {
      // Settings tiles (2x2)
      if (y > 164 && y < 244 && x > 242) {
        state.alwaysOn = !state.alwaysOn;
      } else if (y > 250 && y < 330 && x < 238) {
        state.homeNp = !state.homeNp;
      }
    }
  }

  function degToRad(d) {
    return (d * Math.PI) / 180;
  }

  function drawNotchedArc(pct, accentCol) {
    const r = 221;
    const startDeg = 135;
    const sweepDeg = 270;
    const valDeg = startDeg + (sweepDeg * pct) / 100;

    ctx.lineCap = "round";
    ctx.lineWidth = 14;
    ctx.strokeStyle = COL.track;
    ctx.beginPath();
    ctx.arc(CX, CY, r, degToRad(startDeg), degToRad(startDeg + sweepDeg));
    ctx.stroke();

    if (pct > 0) {
      ctx.strokeStyle = accentCol;
      ctx.beginPath();
      ctx.arc(CX, CY, r, degToRad(startDeg), degToRad(valDeg));
      ctx.stroke();
    }

    // 17 interior radial notches
    ctx.lineCap = "butt";
    ctx.lineWidth = 3;
    ctx.strokeStyle = COL.bg;
    for (let i = 1; i < 18; i++) {
      const a = degToRad(startDeg + (i / 18) * sweepDeg);
      ctx.beginPath();
      ctx.moveTo(CX + 212 * Math.cos(a), CY + 212 * Math.sin(a));
      ctx.lineTo(CX + 230 * Math.cos(a), CY + 230 * Math.sin(a));
      ctx.stroke();
    }
  }

  function roundRect(x, y, w, h, r) {
    ctx.beginPath();
    ctx.roundRect(x, y, w, h, r);
  }

  function drawTopBar(accent) {
    // Wi-Fi green dot
    ctx.fillStyle = COL.green;
    ctx.beginPath();
    ctx.arc(CX, 26, 4.5, 0, Math.PI * 2);
    ctx.fill();

    // 5 screen pills
    const xs = [-36, -18, 0, 18, 36];
    for (let i = 0; i < 5; i++) {
      const active = i === state.screen;
      const w = active ? 20 : 7;
      ctx.fillStyle = active ? accent : COL.track;
      roundRect(CX + xs[i] - w / 2, 44, w, 6, 3);
      ctx.fill();
    }
  }

  function drawBoot(now) {
    const elapsed = now - state.bootStart;
    const total = 2450;
    if (elapsed >= total) {
      state.booting = false;
      syncChips();
      return;
    }

    ctx.fillStyle = COL.bgDeep;
    ctx.fillRect(0, 0, SIZE, SIZE);

    // Subtle dark glow backdrop
    const bgG = ctx.createRadialGradient(CX, CY, 10, CX, CY, 220);
    bgG.addColorStop(0, "rgba(56, 189, 248, 0.08)");
    bgG.addColorStop(1, "rgba(7, 10, 16, 0)");
    ctx.fillStyle = bgG;
    ctx.fillRect(0, 0, SIZE, SIZE);

    // Phase 1: Outer neon-cyan ring sweeps 360° (0..750ms)
    const ringP = Math.min(1, elapsed / 750);
    const ringEase = 1 - Math.pow(1 - ringP, 3);
    ctx.lineCap = "round";
    ctx.lineWidth = 4;
    ctx.strokeStyle = "rgba(56, 189, 248, 0.16)";
    ctx.beginPath();
    ctx.arc(CX, CY, 222, 0, Math.PI * 2);
    ctx.stroke();

    ctx.save();
    ctx.shadowColor = COL.cyan;
    ctx.shadowBlur = 14;
    ctx.strokeStyle = COL.cyan;
    ctx.beginPath();
    ctx.arc(CX, CY, 222, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * ringEase);
    ctx.stroke();
    ctx.restore();

    // Phase 2: "Halodial" neon-blue left-to-right write-on (350..1350ms)
    const textP = Math.max(0, Math.min(1, (elapsed - 350) / 1000));
    const textEase = 1 - Math.pow(1 - textP, 2.5);
    const word = "Halodial";
    ctx.save();
    ctx.font = '700 54px "Inter", system-ui, sans-serif';
    ctx.textAlign = "left";
    ctx.textBaseline = "middle";
    const metrics = ctx.measureText(word);
    const startX = CX - metrics.width / 2 - 8;

    ctx.beginPath();
    ctx.rect(startX - 8, CY - 50, (metrics.width + 16) * textEase, 100);
    ctx.clip();
    ctx.shadowColor = "#38BDF8";
    ctx.shadowBlur = 18;
    ctx.fillStyle = "#7DD3FC";
    ctx.fillText(word, startX, CY + 2);
    ctx.fillStyle = "#E0F2FE";
    ctx.fillText(word, startX, CY + 2);
    ctx.restore();

    // Phase 3: Neon-orange dot orbits 360° then docks right after "l" (700..1950ms)
    if (elapsed > 650) {
      const dockX = startX + metrics.width + 11;
      const dockY = CY + 16;
      const orbitDur = 1100;
      const settleDur = 260;
      const t = elapsed - 650;

      let dx, dy;
      if (t < orbitDur) {
        const op = t / orbitDur;
        const ease = op < 0.5 ? 2 * op * op : 1 - Math.pow(-2 * op + 2, 2) / 2;
        const ang = -Math.PI / 2 + ease * Math.PI * 2;
        const r = 166;
        dx = CX + r * Math.cos(ang);
        dy = CY + r * Math.sin(ang);

        // Orbit trail
        ctx.save();
        ctx.strokeStyle = "rgba(255, 107, 26, 0.35)";
        ctx.lineWidth = 4;
        ctx.lineCap = "round";
        ctx.beginPath();
        ctx.arc(CX, CY, r, ang - 0.65, ang);
        ctx.stroke();
        ctx.restore();
      } else {
        const sp = Math.min(1, (t - orbitDur) / settleDur);
        const ease = 1 - Math.pow(1 - sp, 3);
        const sx = CX;
        const sy = CY - 166;
        dx = sx + (dockX - sx) * ease;
        dy = sy + (dockY - sy) * ease;
      }

      ctx.save();
      ctx.shadowColor = COL.orange;
      ctx.shadowBlur = 18;
      ctx.fillStyle = COL.orange;
      ctx.beginPath();
      ctx.arc(dx, dy, 6.5, 0, Math.PI * 2);
      ctx.fill();
      ctx.fillStyle = "#FFD6B8";
      ctx.beginPath();
      ctx.arc(dx, dy, 2.5, 0, Math.PI * 2);
      ctx.fill();
      ctx.restore();
    }

    // Fade-out transition (2200..2450ms)
    if (elapsed > 2200) {
      const a = (elapsed - 2200) / 250;
      ctx.fillStyle = `rgba(11, 15, 23, ${Math.min(1, a)})`;
      ctx.fillRect(0, 0, SIZE, SIZE);
    }
  }

  function drawHome(now) {
    // Subtle dark atmospheric photo vignette backdrop
    const bgG = ctx.createRadialGradient(CX, CY - 50, 40, CX, CY, 250);
    bgG.addColorStop(0, "#192840");
    bgG.addColorStop(0.6, "#0d1523");
    bgG.addColorStop(1, "#06090f");
    ctx.fillStyle = bgG;
    ctx.fillRect(0, 0, SIZE, SIZE);

    // Subtle perimeter luminous halo (NO watch ticks)
    ctx.lineWidth = 4;
    ctx.strokeStyle = "rgba(27, 36, 52, 0.72)";
    ctx.beginPath();
    ctx.arc(CX, CY, 226, 0, Math.PI * 2);
    ctx.stroke();

    ctx.strokeStyle = "rgba(56, 189, 248, 0.75)";
    ctx.lineCap = "round";
    ctx.beginPath();
    ctx.arc(CX, CY, 226, degToRad(215), degToRad(325));
    ctx.stroke();

    drawTopBar(COL.cyan);

    // Live local time
    const d = new Date();
    const hh = String(d.getHours()).padStart(2, "0");
    const mm = String(d.getMinutes()).padStart(2, "0");
    ctx.fillStyle = COL.text;
    ctx.font = '700 84px "Inter", system-ui, sans-serif';
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillText(`${hh}:${mm}`, CX, 196);

    const days = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"];
    const mos = ["JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"];
    const dateStr = `${days[d.getDay()]}  •  ${String(d.getDate()).padStart(2, "0")} ${mos[d.getMonth()]}`;
    ctx.fillStyle = COL.dim;
    ctx.font = '600 15px "Inter", system-ui, sans-serif';
    ctx.fillText(dateStr, CX, 260);

    // Weather complication pill
    roundRect(CX - 136, 294, 272, 40, 20);
    ctx.fillStyle = "rgba(14, 20, 32, 0.85)";
    ctx.fill();
    ctx.lineWidth = 1.2;
    ctx.strokeStyle = "rgba(56, 189, 248, 0.55)";
    ctx.stroke();

    // Sun/cloud icon
    ctx.fillStyle = "#F59E0B";
    ctx.beginPath();
    ctx.arc(CX - 108, 314, 7, 0, Math.PI * 2);
    ctx.fill();
    ctx.fillStyle = COL.text;
    ctx.font = '600 14px "Inter", system-ui, sans-serif';
    ctx.fillText("24°C  •  Partly Cloudy  •  Bengaluru", CX + 10, 315);

    // Home Now Playing pill (when enabled & playing)
    if (state.homeNp && state.playing) {
      const tr = TRACKS[state.trackIdx];
      roundRect(CX - 123, 356, 246, 46, 23);
      ctx.fillStyle = "rgba(12, 24, 38, 0.88)";
      ctx.fill();
      ctx.strokeStyle = COL.cyan;
      ctx.lineWidth = 1.2;
      ctx.stroke();

      // 3-bar animated EQ
      const phase = Math.floor(now / 150) % 6;
      const heights = [
        [6, 14, 9],
        [11, 8, 15],
        [14, 6, 10],
        [8, 15, 7],
        [6, 11, 13],
        [13, 9, 6],
      ][phase];
      ctx.fillStyle = COL.cyan;
      for (let i = 0; i < 3; i++) {
        roundRect(CX - 106 + i * 5, 386 - heights[i], 3, heights[i], 1.5);
        ctx.fill();
      }

      ctx.fillStyle = COL.text;
      ctx.font = '600 13.5px "Inter", "Nirmala UI", system-ui, sans-serif';
      ctx.fillText(tr.title, CX + 10, 371, 180);
      ctx.fillStyle = COL.cyan;
      ctx.font = '500 11.5px "Inter", "Nirmala UI", system-ui, sans-serif';
      ctx.fillText(tr.artist, CX + 10, 389, 180);
    }
  }

  function drawLight() {
    ctx.fillStyle = COL.bg;
    ctx.fillRect(0, 0, SIZE, SIZE);
    const accent = state.lightOn ? PRESETS[state.presetIdx].col : COL.track;

    drawNotchedArc(state.lightOn ? state.lightDim : 0, accent);
    drawTopBar(COL.warm);

    ctx.fillStyle = COL.text;
    ctx.font = '600 18px "Inter", system-ui, sans-serif';
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillText("Desk Light", CX, 92);

    // Concentric Ambient Aura rings
    if (state.lightOn) {
      const k = state.lightDim / 100;
      ctx.fillStyle = accent;
      ctx.globalAlpha = 0.08 + 0.14 * k;
      ctx.beginPath();
      ctx.arc(CX, 216, 76, 0, Math.PI * 2);
      ctx.fill();
      ctx.globalAlpha = 0.14 + 0.2 * k;
      ctx.beginPath();
      ctx.arc(CX, 216, 63, 0, Math.PI * 2);
      ctx.fill();
      ctx.globalAlpha = 1;
    }

    // Center Power Orb
    ctx.fillStyle = COL.surface;
    ctx.beginPath();
    ctx.arc(CX, 216, 52, 0, Math.PI * 2);
    ctx.fill();
    ctx.lineWidth = 3;
    ctx.strokeStyle = state.lightOn ? accent : COL.dim;
    ctx.stroke();

    ctx.fillStyle = COL.text;
    ctx.font = '700 28px "Inter", system-ui, sans-serif';
    ctx.fillText(`${state.lightDim}%`, CX, 208);
    ctx.fillStyle = state.lightOn ? COL.green : COL.dim;
    ctx.font = '700 12px "Inter", system-ui, sans-serif';
    ctx.fillText(state.lightOn ? "ON" : "OFF", CX, 236);

    ctx.fillStyle = COL.dim;
    ctx.font = '500 13px "Inter", system-ui, sans-serif';
    ctx.fillText(`${state.lightTemp} K  •  WiZ Local UDP`, CX, 304);

    // 4 preset pills
    for (let i = 0; i < 4; i++) {
      const px = 104 + i * 69;
      const active = i === state.presetIdx && state.lightOn;
      roundRect(px, 326, 62, 34, 17);
      ctx.fillStyle = active ? "rgba(255, 179, 87, 0.18)" : COL.surface;
      ctx.fill();
      ctx.lineWidth = active ? 1.5 : 1;
      ctx.strokeStyle = active ? PRESETS[i].col : COL.border;
      ctx.stroke();
      ctx.fillStyle = active ? COL.text : COL.dim;
      ctx.font = '600 11.5px "Inter", system-ui, sans-serif';
      ctx.fillText(PRESETS[i].name, px + 31, 344);
    }
  }

  function drawMedia(now) {
    ctx.fillStyle = COL.bg;
    ctx.fillRect(0, 0, SIZE, SIZE);

    drawNotchedArc(state.muted ? 0 : state.vol, state.muted ? COL.amber : COL.cyan);
    drawTopBar(COL.cyan);

    const tr = TRACKS[state.trackIdx];
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillStyle = COL.text;
    ctx.font = '700 20px "Inter", "Nirmala UI", system-ui, sans-serif';
    ctx.fillText(tr.title, CX, 96, 260);

    ctx.fillStyle = COL.dim;
    ctx.font = '500 14px "Inter", "Nirmala UI", system-ui, sans-serif';
    ctx.fillText(tr.artist, CX, 126, 220);

    // Breathing Turntable Pulse halo
    const pulse = state.playing ? 0.5 - 0.5 * Math.cos(((now % 2400) / 2400) * Math.PI * 2) : 0;
    ctx.strokeStyle = `rgba(56, 189, 248, ${state.playing ? 0.18 + 0.55 * pulse : 0.12})`;
    ctx.lineWidth = 3;
    ctx.beginPath();
    ctx.arc(CX, 234, 69, 0, Math.PI * 2);
    ctx.stroke();

    // Play/Pause orb
    ctx.fillStyle = COL.surface;
    ctx.beginPath();
    ctx.arc(CX, 234, 57, 0, Math.PI * 2);
    ctx.fill();
    ctx.lineWidth = 3;
    ctx.strokeStyle = COL.cyan;
    ctx.stroke();

    ctx.fillStyle = COL.text;
    if (state.playing) {
      roundRect(CX - 11, 220, 7, 28, 2);
      ctx.fill();
      roundRect(CX + 4, 220, 7, 28, 2);
      ctx.fill();
    } else {
      ctx.beginPath();
      ctx.moveTo(CX - 9, 218);
      ctx.lineTo(CX + 15, 234);
      ctx.lineTo(CX - 9, 250);
      ctx.closePath();
      ctx.fill();
    }

    // Transport buttons
    const btns = [
      { x: CX - 94, w: 64, label: "⏮", active: false },
      { x: CX, w: 76, label: state.muted ? "🔇" : "🔊", active: state.muted },
      { x: CX + 94, w: 64, label: "⏭", active: false },
    ];
    btns.forEach((b) => {
      roundRect(b.x - b.w / 2, 306, b.w, 46, 16);
      ctx.fillStyle = COL.surface;
      ctx.fill();
      ctx.lineWidth = b.active ? 2 : 1;
      ctx.strokeStyle = b.active ? COL.amber : COL.border;
      ctx.stroke();
      ctx.fillStyle = COL.text;
      ctx.font = '600 17px "Inter", system-ui, sans-serif';
      ctx.fillText(b.label, b.x, 330);
    });

    ctx.fillStyle = state.muted ? COL.amber : COL.cyan;
    ctx.font = '700 18px "Inter", system-ui, sans-serif';
    ctx.fillText(state.muted ? "MUTED" : `VOL ${state.vol}%`, CX, 412);
  }

  function drawFocus(now) {
    if (state.focusRunning && now - state.lastFocusTick >= 1000) {
      state.lastFocusTick = now;
      if (state.focusRemSec > 0) state.focusRemSec--;
      else state.focusRunning = false;
    }

    ctx.fillStyle = COL.bg;
    ctx.fillRect(0, 0, SIZE, SIZE);

    const frac = state.focusMin > 0 ? state.focusRemSec / (state.focusMin * 60) : 0;
    ctx.lineWidth = 14;
    ctx.strokeStyle = COL.track;
    ctx.beginPath();
    ctx.arc(CX, CY, 221, 0, Math.PI * 2);
    ctx.stroke();

    ctx.strokeStyle = COL.teal;
    ctx.lineCap = "round";
    ctx.beginPath();
    ctx.arc(CX, CY, 221, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * frac);
    ctx.stroke();

    drawTopBar(COL.teal);

    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillStyle = COL.teal;
    ctx.font = '700 13px "Inter", system-ui, sans-serif';
    ctx.fillText(state.focusRunning ? "FOCUS SESSION" : "FOCUS TIMER", CX, 162);

    const mm = String(Math.floor(state.focusRemSec / 60)).padStart(2, "0");
    const ss = String(state.focusRemSec % 60).padStart(2, "0");
    ctx.fillStyle = COL.text;
    ctx.font = '700 84px "Inter", system-ui, sans-serif';
    ctx.fillText(`${mm}:${ss}`, CX, 234);

    ctx.fillStyle = COL.dim;
    ctx.font = '500 14px "Inter", system-ui, sans-serif';
    ctx.fillText(state.focusRunning ? "Stay in flow" : "Twist dial: 1–60 min", CX, 294);

    // Start / Reset pills
    roundRect(CX - 105, 332, 98, 42, 21);
    ctx.fillStyle = COL.teal;
    ctx.fill();
    ctx.fillStyle = "#061418";
    ctx.font = '700 14px "Inter", system-ui, sans-serif';
    ctx.fillText(state.focusRunning ? "PAUSE" : "START", CX - 56, 354);

    roundRect(CX + 7, 332, 98, 42, 21);
    ctx.fillStyle = COL.surface;
    ctx.fill();
    ctx.lineWidth = 1;
    ctx.strokeStyle = COL.border;
    ctx.stroke();
    ctx.fillStyle = COL.text;
    ctx.fillText("RESET", CX + 56, 354);
  }

  function drawSettings() {
    ctx.fillStyle = COL.bg;
    ctx.fillRect(0, 0, SIZE, SIZE);
    drawNotchedArc(state.brightness, COL.text);
    drawTopBar(COL.text);

    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillStyle = COL.dim;
    ctx.font = '700 12px "Inter", system-ui, sans-serif';
    ctx.fillText("SETTINGS  •  DIAL = BRIGHTNESS", CX, 96);

    ctx.fillStyle = COL.text;
    ctx.font = '700 22px "Inter", system-ui, sans-serif';
    ctx.fillText(`☀  ${state.brightness}%`, CX, 130);

    const tiles = [
      { x: 108, y: 164, title: "Sleep Now", sub: "Fade out", on: false },
      { x: 244, y: 164, title: "Always On", sub: state.alwaysOn ? "ON" : "OFF", on: state.alwaysOn },
      { x: 108, y: 252, title: "Home Media", sub: state.homeNp ? "ON" : "OFF", on: state.homeNp },
      { x: 244, y: 252, title: "Web QR", sub: "192.168.1.19", on: false },
    ];
    tiles.forEach((t) => {
      roundRect(t.x, t.y, 128, 76, 18);
      ctx.fillStyle = t.on ? "rgba(56, 189, 248, 0.16)" : COL.surface;
      ctx.fill();
      ctx.lineWidth = 1.2;
      ctx.strokeStyle = t.on ? COL.cyan : COL.border;
      ctx.stroke();
      ctx.fillStyle = COL.text;
      ctx.font = '600 14px "Inter", system-ui, sans-serif';
      ctx.fillText(t.title, t.x + 64, t.y + 30);
      ctx.fillStyle = t.on ? COL.cyan : COL.dim;
      ctx.font = '600 12px "Inter", system-ui, sans-serif';
      ctx.fillText(t.sub, t.x + 64, t.y + 52);
    });

    roundRect(CX - 86, 352, 172, 36, 18);
    ctx.fillStyle = COL.surface;
    ctx.fill();
    ctx.lineWidth = 1;
    ctx.strokeStyle = COL.border;
    ctx.stroke();
    ctx.fillStyle = COL.dim;
    ctx.font = '600 12px "Inter", system-ui, sans-serif';
    ctx.fillText("WI-FI SETUP (2-TAP)", CX, 371);
  }

  function drawVolHud() {
    ctx.fillStyle = "rgba(7, 10, 16, 0.92)";
    ctx.fillRect(0, 0, SIZE, SIZE);
    drawNotchedArc(state.muted ? 0 : state.vol, state.muted ? COL.amber : COL.cyan);
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillStyle = COL.text;
    ctx.font = '700 84px "Inter", system-ui, sans-serif';
    ctx.fillText(state.muted ? "--" : `${state.vol}%`, CX, 226);
    ctx.fillStyle = state.muted ? COL.amber : COL.dim;
    ctx.font = '600 15px "Inter", system-ui, sans-serif';
    ctx.fillText(state.muted ? "MUTED" : "USB HID Audio", CX, 294);
  }

  function render(now) {
    ctx.clearRect(0, 0, SIZE, SIZE);
    if (state.booting) {
      drawBoot(now);
    } else {
      if (state.screen === 0) drawHome(now);
      else if (state.screen === 1) drawLight();
      else if (state.screen === 2) drawMedia(now);
      else if (state.screen === 3) drawFocus(now);
      else drawSettings();

      if (state.volHudUntil > now) {
        drawVolHud();
      }
      // Simulate Settings brightness dimming
      const dimAlpha = (100 - state.brightness) * 0.0065;
      if (dimAlpha > 0.01) {
        ctx.fillStyle = `rgba(0, 0, 0, ${dimAlpha.toFixed(3)})`;
        ctx.fillRect(0, 0, SIZE, SIZE);
      }
    }
    requestAnimationFrame(render);
  }

  syncChips();
  requestAnimationFrame(render);

  // Gallery lightbox
  const lightbox = document.getElementById("lightbox");
  const lbImg = document.getElementById("lightboxImg");
  const lbCap = document.getElementById("lightboxCap");
  const lbClose = document.getElementById("lightboxClose");

  document.querySelectorAll("[data-lightbox]").forEach((el) => {
    el.addEventListener("click", () => {
      const img = el.querySelector("img");
      if (!img || !lightbox || !lbImg || !lbCap) return;
      lbImg.src = img.src;
      lbImg.alt = img.alt;
      lbCap.textContent = el.getAttribute("data-caption") || img.alt;
      lightbox.classList.add("open");
    });
  });

  function closeLightbox() {
    if (lightbox) lightbox.classList.remove("open");
  }
  if (lbClose) lbClose.addEventListener("click", closeLightbox);
  if (lightbox) {
    lightbox.addEventListener("click", (e) => {
      if (e.target === lightbox) closeLightbox();
    });
  }
  document.addEventListener("keydown", (e) => {
    if (e.key === "Escape") closeLightbox();
  });

  // Copy buttons for code blocks
  document.querySelectorAll("[data-copy]").forEach((btn) => {
    btn.addEventListener("click", async () => {
      const targetId = btn.getAttribute("data-copy");
      const pre = targetId ? document.getElementById(targetId) : null;
      if (!pre) return;
      try {
        await navigator.clipboard.writeText(pre.textContent || "");
        const orig = btn.textContent;
        btn.textContent = "Copied!";
        setTimeout(() => (btn.textContent = orig), 1500);
      } catch {
        btn.textContent = "Select & Copy";
      }
    });
  });
})();
