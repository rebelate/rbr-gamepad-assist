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
