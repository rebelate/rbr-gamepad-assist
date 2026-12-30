# RBR Steer Assist for CONTROLLER

A lightweight steering assist plugin for **Richard Burns Rally (RBR)** made for controller players who want the car to feel alive instead of stiff and robotic.

## Why Use This Plugin?

By default, RBR reads controller input very raw—like a robot directly turning the wheels with no natural weight or self-centering. On a steering wheel, force feedback (FFB) constantly talks back to you and helps the tyres follow the slide. On a controller, you don't get that feel, so the car can feel twitchy, rough, and hard to catch smoothly.

This plugin brings an **FFB-like steering and tyre feel** to a controller:
- **Feels alive:** Your steering reacts to how the car is actually moving and sliding, not just your thumbstick position.
- **Smoother slides:** Helps naturally counter-steer and catch slides without fighting your input.
- **Stays under your control:** It only nudges and shapes the steering—you are still driving the car.

## How It Works

1. **Reads your input and the car's motion**  
   Takes your raw steering input along with live telemetry from the game (speed, yaw, and slip/slide).
2. **Calculates a natural nudge**  
   Computes a counter-steer adjustment based on how the car is sliding, mimicking how real tyres want to self-align.
3. **Blends and writes it back**  
   Combines your input with the assist, clamps it safely (`-1.0` to `1.0`), and writes it back to the game's steering hook—leaving your pedals, buttons, and clutch untouched.

## Modes

- **Bypass:** Leaves your steering completely untouched.
- **Passthrough 90%:** Scales your steering to 90% (handy for testing that the hook is working).
- **Assist:** Enables the live FFB-like slide correction.

## Building

- **Linux (32-bit MinGW cross-compile):** Run `./build.sh` (`i686-w64-mingw32-g++`).
- **Windows:** Run `build.bat` to generate `build\rbr_steer_assist.dll`.

\* *Test build uses linux, windows build is untested* *

# Steer Assist INI Settings Guide (steer_assist.ini)

This file controls how the **RBR Steer Assist** plugin behaves. Most tuning values range from **`1.0` to `100.0`** (with `0.0` disabling effects where applicable).

---

## `[mode]` — Plugin Mode & Toggle

| Setting | Default | Description |
| :--- | :--- | :--- |
| `mode` | `0` | Starting mode:<br>`0` = Assist enabled<br>`1` = 90% passthrough test (for checking the hook)<br>`2` = Bypass (steering untouched) |
| `toggle_vk` | `0x7B` | Windows virtual-key code used to cycle through modes in-game (`0x7B` = **F12**). |

---

## `[vehicle]` — Car & Activation Basics

| Setting | Default | Description |
| :--- | :--- | :--- |
| `wheelbase_m` | `2.50` | Car wheelbase in meters. The default (`2.50`) works well for most rally cars. |
| `min_assist_speed_ms` | `2.0` | Minimum speed (in **m/s**, roughly `7.2 km/h`) before the assist activates. Keeps low-speed parking/turnarounds natural. |

---

## `[assist]` — General Feel & Presets

| Setting | Default | Description |
| :--- | :--- | :--- |
| `profile` | `0` | Active tuning preset:<br>`0` = **Race** (balanced grip & stability)<br>`1` = **Drift** (stronger counter-steer for big slides) |
| `deadzone` | `1.0` | Small center deadzone to ignore tiny thumbstick drift. |
| `steering_gamma` | `65.0` | Steering response curve. Helps smooth out small inputs around center while still reaching full lock. |

---

## Race Preset (`profile=0`)

Designed for fast, clean rally driving where you want stability without the assist taking over too much.

| Setting | Default | Description |
| :--- | :--- | :--- |
| `race_normal_rate` | `20.0` | How quickly the steering responds when turning into a corner. |
| `race_return_rate` | `20.0` | How quickly the steering returns toward center when you let go. |
| `race_speed_sensitivity` | `50.0` | Reduces steering sensitivity at high speed so the car feels steadier on straights. |
| `race_countersteer_gain` | `50.0` | How strongly the assist reacts to a slide. |
| `race_countersteer_max` | `30.0` | Maximum amount of automatic counter-steer allowed. |
| `race_slide_input_reduction` | `0.0` | How much to soften your manual input while sliding (`0.0` = no reduction). |

---

## Drift Preset (`profile=1`)

Tuned for looser driving and holding wider angles smoothly on a controller.

| Setting | Default | Description |
| :--- | :--- | :--- |
| `drift_normal_rate` | `20.0` | How quickly the steering responds when turning in. |
| `drift_return_rate` | `25.0` | Slightly faster return-to-center rate for quicker transitions. |
| `drift_speed_sensitivity` | `10.0` | Light high-speed input reduction so you keep more authority during fast slides. |
| `drift_countersteer_gain` | `50.0` | How strongly the assist reacts to a slide. |
| `drift_countersteer_max` | `60.0` | Higher cap on automatic counter-steer to help catch and hold deep angles. |
| `drift_slide_input_reduction` | `50.0` | Softens your manual input during a slide so small thumbstick twitches don't spin you out. |