# HaloDial v2.0 — "Clean Luminous Dial" UX Proposal, Boot Animation & Architect Review (Rev 3)

> **Status:** Updated with User Feedback (Rev 3: Neon Boot-Up Animation + Clean Non-Watch Halo + 5-Screen Ergonomics)  
> **Target Hardware:** Elecrow CrowPanel 2.1" Rotary Display (`480×480` IPS, ESP32-S3, 8 MB OPI PSRAM, 16 MB Flash, LVGL v8.3.11)  
> **Google-Docs-Ready Export:** [`HaloDial_v2_UX_Proposal_and_Architect_Review_Rev3.docx`](HaloDial_v2_UX_Proposal_and_Architect_Review_Rev3.docx) *(drag-and-drop into Google Drive → Open with Google Docs)*

---

## Executive Summary & Architect Verdict

All **14 UX upgrades** — including your signature **Neon Boot-Up Animation (`Halodial.`)**, **clean non-watch Home halo ring** (no ticks / no seconds line), **Home Dial = Master Volume**, dedicated **5th Settings & Quick Actions screen** (**Dial = Screen Brightness**, replacing the Home Setup button), and **Home Now Playing toggle** (default **ON**, synced across Settings & Web Dashboard) — are **100% feasible on HaloDial v1.0 hardware**:
- **4 Approved as-is** (`#3`, `#4`, `#8`, `#13`) and **10 Approved with concrete ESP32-S3 / LVGL v8.3 refinements**.
- **Estimated Total Footprint:** `~70–88 KB` flash (out of `2.50 MB` / `62.6%` free), `~10–14 KB` permanent internal DIRAM (boot splash frees 100% of its RAM upon exit; `213 KB` free), **`0 KB` extra PSRAM**.
- By pre-compositing the radial photo vignette in-place during JPEG decode, eliminating continuous watch-tick redraws, and adding a `label_set_if_changed()` guard, **v2.0 uses less Home screen PSRAM/DMA bandwidth than v1.0**.

![Before vs After Home Screen](images/00_before_after_home.png)

---

## 1. Five-Screen Rotary Dial Control Map

| Screen (Pill) | Rotate Dial Action | Tap / Center Action | Navigation |
|---|---|---|---|
| **1. Home** | **Master Volume** (`USB HID Vol±` + `1.2 s` Volume HUD) | Tap Now Playing pill → jump to Media | Swipe L/R, knob click, or top pills |
| **2. Light** | **WiZ Bulb Dimming** (`10–100%`, 5% steps) | Center orb = ON/OFF; color wheel / Kelvin slider; 1-tap scenes | Swipe L/R *(blocked on slider/wheel)* |
| **3. Media** | **Master Volume** (`USB HID Vol±` + `1.2 s` Volume HUD) | Center orb = Play/Pause; Prev / Mute / Next | Swipe L/R, knob click, or top pills |
| **4. Focus** | **Set Timer Duration** (`1–60 min` when idle/paused) | Tap center = Start/Pause; Reset pill | Swipe L/R, knob click, or top pills |
| **5. Settings & Quick Actions** | **Screen Brightness** (`5–100%` gamma LEDC + outer 270° arc) | `Sleep Now` · `Always On` · `Home Media` *(default ON)* · `Web QR` · `Wi-Fi Setup` | 5th pill **or** instant `900 ms` long-press from any screen |

---

## 2. Screen-by-Screen Visual Concept Showcase

### 2.0 Signature Neon Boot-Up Animation (`Halodial.`)
A sleek **2.4-second** startup animation that masks Core 0 Wi-Fi initialization with **zero added boot delay** — clean, minimalist, and intentionally **not a watch** (no tick marks, no seconds line):
1. **`0.0 – 0.45 s` (Halo Ignite):** Smooth gamma backlight ease-in as a clean thin **neon-cyan outer ring** sweeps 360° around the obsidian face, and a small glowing **neon-orange dot** ignites at 12 o'clock.
2. **`0.45 – 1.45 s` (Neon Write + 360° Orbit):** **`Halodial`** writes smoothly left-to-right across the center with a luminous **neon-blue/cyan beam effect**, while the glowing **neon-orange dot orbits a full 360°** around the perimeter ring with a subtle fading orange comet trail.
3. **`1.45 – 1.90 s` (Inward Glide):** Completing its 360° lap, the neon-orange dot peels gracefully inward along an eased curve toward the baseline right after the `l`.
4. **`1.90 – 2.40 s` (Signature Lockup → Home):** The orange dot lands cleanly as the signature period — **`Halodial.`** — gives one subtle warm pulse, then tears down (`lv_obj_del()` freeing 100% of boot RAM) straight into **Home**.

![Signature Neon Boot-Up Animation Storyboard](images/06_boot_animation_sequence.png)

### 2.1 Home Screen — *Clean Luminous Dial* (Dial = Volume + Live Now Playing)
- Custom **92 px tabular numeral clock** (`0-9 : - % °` subset) legible across the desk.
- **Soft radial + bottom vignette** baked into the photo on decode (replaces flat 50% black scrim).
- **Clean luminous perimeter halo** (no watch ticks / no seconds line).
- **Weather-aware complication pill** (`20°C · Overcast · BLR`) with minimal WMO icons and semantic border tint.
- **No `Setup` button clutter** — rotating the dial directly controls **Master Volume**, and when **Home Media** is enabled (**default ON**) and a song is playing, a frosted **Now Playing pill** (`Lambi Judaai 2.0 · Shilpa Joshi` + 3-bar cyan EQ) appears along the lower arc (tapping jumps straight to Media).

![Home Screen Clean Luminous Dial](images/01_home_horology_photo.png)

### 2.2 Smart Light Control — *Ambient Aura & 1-Tap Presets*
- **Living concentric bulb aura** behind the central power orb tinted to the bulb's real color/kelvin temperature.
- **Live dimming `%` + `ON` dot moved inside the power orb**, freeing the lower arc.
- **Notched 270° brightness ring** + **4 curved 1-tap scene presets** (`Focus`, `Cozy`, `Sunset`, `Night`) adapting cleanly to both RGB and Tunable White WiZ bulbs.

![Light Control Ambient Aura](images/02_light_ambient_aura.png)

### 2.3 Media & Volume — *Turntable Pulse*
- **Dynamic Play / Pause orb** reflecting live host `mi.playing` state (falls back to dual Play/Pause icon in HID-only mode).
- Subtle fixed-size **breathing cyan halo** + tiny **3-bar equalizer glyph** while playing.
- Ticked 270° cyan volume ring with glowing tip.

![Media Turntable Pulse](images/03_media_vinyl_pulse.png)

### 2.4 Transient Full-Focus Volume HUD (Home & Media) & 4th Mode: Focus Timer
- **Transient Volume HUD:** Rotating the knob on **Home or Media** surfaces a distraction-free 92 px numeric readout + thick ticked cyan arc, auto-dismissing `1.2 s` after stopping.
- **4th Screen — Focus / Pomodoro Timer:** Twist knob (`1–60 min`) when idle/paused, tap center orb to Start/Pause, monotonic `esp_timer` countdown, wakes screen & pulses backlight 3× gently on completion.

![Transient Volume HUD and Focus Timer](images/04_kinetic_hud_and_focus.png)

### 2.5 5th Screen: Settings & Quick Actions (Dial = Brightness) + Web QR Popup
- **Dedicated Settings & Quick Actions screen** (5th pill, or instant `900 ms` long-press from any screen):
  - **Rotate dial = Screen Brightness (`5–100%`)** with live outer 270° brightness arc and center `80% BRIGHT` badge.
  - **4 Quick Action Tiles:** `Sleep Now` (with 400 ms finger-lift guard), `Always On` (NVS toggle), `Home Media` (`Now Playing: ON/OFF`, default ON, synced with Web Dashboard), and `Web QR` (opens scannable `http://<ip>/` QR popup).
  - **Bottom `WI-FI SETUP` pill** with 2-tap confirm safety.

![QR Setup Popup and Settings Quick Actions Screen](images/05_setup_qr_and_quick_menu.png)

---

## 3. Software Architect Review — Master Change List & Verdicts

### Verified Hardware Guardrails
1. **Single-FB 12 MHz RGB DMA (`hal_board.c:453`):** `num_fbs=1`, 10-line SRAM bounce buffer, ~21.8 MB/s PSRAM read → avoid full-screen slide animations (`lv_tileview`) and live full-screen alpha overlays.
2. **DIRAM Allocator Threshold (`sdkconfig.defaults:6`):** Allocations `<16 KB` go to internal DIRAM (`213 KB` free); keep widgets lean, allocate QR canvas lazily, and `lv_obj_del()` the boot splash completely on finish.
3. **Uncached LVGL Shadows:** `CONFIG_LV_SHADOW_CACHE_SIZE=0` → never use `shadow_width` blur for glows; use 2-layer concentric transparent rings or tiny pre-baked glow bitmaps.
4. **Hidden v1.0 Redraw Bug (`halodial_ui.c:790`):** `lv_label_set_text()` invalidates unconditionally every 250 ms → must add `label_set_if_changed()` before enlarging clock typography.

### Item-by-Item Architect Matrix

| # | Change | Verdict | Est. Cost | Architect Guidance & Critical Traps Caught |
|---|---|---|---:|---|
| 1 | **92 px Tabular Clock + Tracked Micro-Labels** | **APPROVE WITH MODIFICATIONS** | `~24 KB` flash, `0 B` RAM | Subset numeric glyphs (`0-9 : - % °`) from a tabular font (Roboto/Inter `tnum`); enable Montserrat 12 px (`letter_space=2`); reuse across HUD (#8) & Focus (#9); add `label_set_if_changed()`. |
| 2 | **Soft Radial Photo Vignette** | **APPROVE WITH MODIFICATIONS** | `~256 B` flash, **`0 B` PSRAM** | **Reject** live 480×480 alpha mask. Pre-composite vignette in-place into `s_rgb_buf` after `esp_jpeg_decode()` via 256-entry integer LUT (`~8 ms` once per photo); delete `s_bg_scrim`. |
| 3 | **Clean Luminous Home Perimeter Halo (No Watch Ticks)** | **APPROVE** | `0 B` flash, `0 B` RAM | Per user direction (*not a watch, no seconds line*), replace 60-tick bezel & seconds dot with a static subtle luminous cyan top-arc perimeter halo (zero continuous Home redraws). |
| 4 | **Weather-Aware Complication Pill** | **APPROVE** | `~2 KB` flash, `<0.5 KB` DIRAM | Replace 4 widgets with 1 pill (`max_width=340`, `LONG_DOT`) + 8 tiny `20×20` `ALPHA_4BIT` WMO weather icons (`~1.6 KB`) + semantic 1 px border tint. |
| 5 | **Light "Ambient Aura" + `%` in Orb + Notched Arc** | **APPROVE WITH MODIFICATIONS** | `~1 KB` flash, `<1 KB` DIRAM | Keep 2 non-clickable concentric aura rings `<=152 px` so they fit inside RGB colorwheel's `168 px` hole; draw clip-culled radial `COL_BG` notches in `LV_EVENT_DRAW_POST` on native `lv_arc`. |
| 6 | **1-Tap WiZ Scene Presets** | **APPROVE WITH MODIFICATIONS** | `~1.5 KB` flash, `<1 KB` DIRAM | Add `halodial_wiz_set_scene()` and relax `temp_k` min clamp to `2200 K` in `halodial_wiz.c`; map Sunset to `sceneId=3` (RGB) / `2200 K` (TW); stagger 4 curved pills with `ext_click_area=6`. |
| 7 | **Media Dynamic Play/Pause Orb + Pulse + Mini EQ** | **APPROVE WITH MODIFICATIONS** | `~1 KB` flash, `<1 KB` DIRAM | Dynamic single icon when `mi.valid`; fixed-size `134×134` `border_opa` pulse (~12 Hz, off when paused/asleep); 3 × `4 px` EQ bars stepped at 6–8 Hz (`720 B` dirty rect). |
| 8 | **Home & Media Dial = Volume + Transient HUD** | **APPROVE** | `0 B` flash, `~1 KB` DIRAM | Map rotary knob on **both Home and Media** to Master Volume (`HID Vol±` + 350 ms Windows settle guard); opaque `380×380` HUD reuses 92 px font, cuts fast-spin redraws, auto-dismisses after `1.2 s`. |
| 9 | **4th Screen: Focus / Pomodoro Timer** | **APPROVE WITH MODIFICATIONS** | `~3 KB` flash, `~2.5 KB` DIRAM | Keep physical knob short-press = cycle all 5 screens (`s_pills[5]`); twist sets `1–60 min` when idle/paused; tap center orb = Start/Pause; monotonic `esp_timer`; wake & pulse LEDC backlight 3× on done. |
| 10 | **250 ms Gamma Backlight Ease Fade** | **APPROVE WITH MODIFICATIONS** | `~0.5 KB` flash, `<64 B` RAM | Avoid hardware `ledc_set_fade` (linear + ISR race). Step 101-entry gamma-2.2 LUT (`duty>=4` floor) every 10 ms in `hal_sleep_tick()` under spinlock; optionally swallow first wake tap. |
| 11 | **Swipe Left / Right Touch Gestures** | **APPROVE WITH MODIFICATIONS** | `~0.5 KB` flash, `0 B` RAM | Attach `LV_EVENT_GESTURE` on `lv_scr_act()` across all 5 screens; **clear `LV_OBJ_FLAG_GESTURE_BUBBLE`** on `s_light_tw_slider` & `s_light_colorwheel`; ignore during popups; `gesture_limit=60`. |
| 12 | **5th Screen: Settings / Quick Actions (Dial = Brightness) + QR** | **APPROVE WITH MODIFICATIONS** | `~12 KB` flash, `~3 KB` DIRAM | Remove Home `Setup` button; make Settings & Quick Actions the 5th screen (also reachable via `900 ms` long-press). Rotate dial = Screen Brightness (`5–100%` gamma LEDC + outer 270° arc + center `%`). Enable `CONFIG_LV_USE_QRCODE=y` (`2.8 KB` lazy DIRAM, `10 px` white quiet zone); 2-tap confirm on Wi-Fi Setup; `hal_sleep_now()` with `400 ms` wake-ignore guard. |
| 13 | **Home Now Playing Strip + Settings & Web Toggle (Default ON)** | **APPROVE** | `~1.5 KB` flash, `~0.8 KB` DIRAM | Persist `home_np` (`uint8`, default `1` = ON) in NVS (`halodial`). Show frosted scrolling title + artist + 3-bar EQ pill at bottom of Home **only when `home_np == 1 && mi.valid && mi.playing`** (tap jumps to Media); hide cleanly when paused/idle. Sync toggle live across Settings screen (`Home Media`) and Web Dashboard Display card (`/api/status` + `POST /display/settings`). |
| 14 | **Signature Neon Boot-Up Animation (`Halodial.`)** | **APPROVE WITH MODIFICATIONS** | `~6–8 KB` flash, **`0 B` perm RAM** | Runs `~2.4 s` in parallel with Core 0 Wi-Fi/USB init (zero added wait!). Clean 2-layer neon-cyan `lv_arc` ring (no ticks/seconds line) + clip-container left-to-right write-on of subsetted `Halodial` glyphs (`7` chars, `~4 KB`) with leading cyan spark + 2-layer `22×22` neon-orange dot (`0` shadow blur, `968 B` dirty rect @ 30 FPS) orbiting 360° with 2 tiny ghost trail dots and gliding smoothly inward to stop after `l` (`Halodial.`); `lv_obj_del()` frees 100% of boot DIRAM before showing Home. |

---

## 4. Recommended 3-Phase Implementation Plan

| Phase | Scope | Verification Gate |
|---|---|---|
| **Phase 1 — Visual & Hardware Foundation** | `label_set_if_changed()`, `#1`, `#2`, `#4`, `#8` *(Home & Media Dial = Volume + HUD)*, `#10`, `#13` *(Home Now Playing pill + NVS/Web toggle, default ON)* | Zero RGB DMA tearing with Wi-Fi + photo slideshow; Home dial adjusts PC volume cleanly; Home Now Playing displays only when playing & enabled. |
| **Phase 2 — Settings Screen, Interactive Depth & Navigation** | `#12` *(5th Settings screen with Dial = Brightness, remove Home Setup button, QR code, 900 ms long-press, `hal_sleep_now`)*, `#11`, `#5`, `#6` | Dial on Settings dims backlight smoothly; slider/colorwheel drags never trigger swipes; QR scans on iOS/Android; "Sleep Now" stays asleep on finger lift; RGB & TW bulbs handle all 4 presets. |
| **Phase 3 — Signature Neon Boot, Media Polish & Focus Timer** | `#14` *(2.4 s neon `Halodial.` boot animation)*, `#3` *(clean luminous Home halo)*, `#7`, `#9` | Silky 30 FPS boot orbit with zero DMA tearing, 100% boot DIRAM freed on Home entry, and `>=190 KB` internal DIRAM free under full simultaneous load. |
