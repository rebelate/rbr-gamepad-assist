# RBR Steer Assist for CONTROLLER

Plugin for **Richard Burns Rally** smooth out steering input and car motion, computes an assist adjustment, and writes the result back to the game's steering hook.

## How the Assist Works

1. **Read input & car state**
   - Captures raw steering value from the active hook.
   - Reads car motion from the observed `ESI` pointer (such as speed, slip/slide, yaw, and validity flags) when available.
2. **Compute assist**
   - Passes the input and motion state into the assist calculation (`ComputeAssistSteer` / assist logic) to produce a target steering output.
   - Clamps/guards the output so invalid or out-of-range values don't lock steering.
3. **Write steering back**
   - Overwrites the hooked steering slot with the final value so the car and steering visuals follow the assist.
   - Leaves adjacent controller data (like pedals, buttons, and clutch) untouched.

## Hook Modes

* **Mode 1 (`RBRControls.dll` hook):** Hook the controller steering store directly (`ControllerDetourStub`) while using a read-only observer (`EsiObserverStub`) for car telemetry.
* **Mode 2 (Fallback `0x004E99E0`):** Hooks the fallback steering path (`FallbackDetourStub`) when Mode 1 isn't used or available.

## Runtime Modes

* **Bypass:** Passes raw steering straight through.
* **Passthrough (e.g., 90%):** Scales raw steering without assist (useful for sanity-checking the hook).
* **Assist:** Blends/applies computed counter-steer and stability assist.

## Building

* **Linux (cross-compile 32-bit MinGW):** Run `build.sh` script (`i686-w64-mingw32-g++`).
* **Windows:** Run `build.bat` to output `build\rbr_steer_assist.dll`.
\*Test build uses linux, windows build is untested*