#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>

#include "SteerAssistMath.h"
#include "RbrTelemetry.h"

namespace {

static_assert(sizeof(void *) == 4, "RBR plugin must be built as 32-bit");

// Mode 2 fallback hook (and read-only ESI observer for Mode 1)
constexpr uint32_t HOOK_ADDR = 0x004E99E0;
constexpr uint32_t RETURN_ADDR = 0x004E99E5;
constexpr size_t GAME_PATCH_SIZE = 5;

// Mode 1 controller hook (RBRControls.dll)
constexpr size_t CONTROLLER_PATCH_SIZE = 8;
constexpr uint8_t CONTROLLER_STEER_SIG[4] = {0xF3, 0x0F, 0x11, 0x35};
constexpr uint8_t CONTROLLER_CONTEXT_SIG[3] = {0xE7, 0xFF, 0xFF};

// ESI-relative telemetry offsets
constexpr uint32_t OFF_YAW_RATE = 0x0198;
constexpr uint32_t OFF_WORLD_VEL_X = 0x0220;
constexpr uint32_t OFF_WORLD_VEL_Y = 0x0224;
constexpr uint32_t OFF_WORLD_VEL_Z = 0x0228;
constexpr uint32_t OFF_QUAT_X = 0x02A0;
constexpr uint32_t OFF_QUAT_Y = 0x02A4;
constexpr uint32_t OFF_QUAT_Z = 0x02A8;
constexpr uint32_t OFF_QUAT_W = 0x02AC;
constexpr uint32_t OFF_SPEED_MS = 0x15FC;
constexpr uint32_t OFF_DRIVER_STEER = 0x0868;
constexpr uint32_t OFF_DRIVER_STEER_FALLBACK = 0x16A4;

enum RunMode {
  MODE_ASSIST = 0,
  MODE_PASSTHROUGH_90 = 1,
  MODE_BYPASS = 2
};

enum HookMode {
  HOOK_NONE = 0,
  HOOK_CONTROLLER = 1,
  HOOK_FALLBACK = 2
};

struct Config {
  int mode = MODE_BYPASS;
  int toggleVk = VK_F11;
  AssistSettings assistSettings;
  AssistProfile profile = AssistProfile::Race;
  float wheelbaseM = 2.50f;
  float minAssistSpeedMs = 2.0f;
  float logIntervalSec = 0.50f;
};

Config g_cfg;
AssistState g_assistState;

HookMode g_activeHook = HOOK_NONE;
bool g_gameHookInstalled = false;
bool g_initialized = false;
LONG g_workerStarted = 0;
bool g_shuttingDown = false;

uint8_t g_controllerOrigBytes[CONTROLLER_PATCH_SIZE] = {0};
uint8_t *g_controllerPatchAddr = nullptr;
uint32_t g_controllerSteerAddr = 0;
uint32_t g_controllerResumeAddr = 0;

uint8_t g_gameOrigBytes[GAME_PATCH_SIZE] = {0};
uint32_t g_carEsi = 0;
uint32_t g_lastCarEsi = 0;

HANDLE g_logFile = INVALID_HANDLE_VALUE;
LARGE_INTEGER g_qpcFreq = {};
LARGE_INTEGER g_lastTick = {};
double g_logAccum = 0.0;
double g_reloadAccum = 0.0;
std::string g_iniPath;
FILETIME g_iniLastWrite = {};

void LogLine(const char *fmt, ...) {
  if (g_logFile == INVALID_HANDLE_VALUE)
    return;

  char buf[512];
  va_list args;
  va_start(args, fmt);
  int len = vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  if (len <= 0)
    return;

  // vsnprintf returns the untruncated length; never write past buf.
  if (len >= static_cast<int>(sizeof(buf)))
    len = sizeof(buf) - 1;

  DWORD written = 0;
  WriteFile(g_logFile, buf, static_cast<DWORD>(len), &written, nullptr);
  FlushFileBuffers(g_logFile);
}

std::string GetPluginDirectory() { //renamed prevent clashs with windows api
  char path[MAX_PATH] = {0};
  HMODULE mod = nullptr;
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                             GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                         reinterpret_cast<LPCSTR>(&GetPluginDirectory), &mod)) {
    GetModuleFileNameA(mod, path, MAX_PATH);
    char *slash = strrchr(path, '\\');
    if (slash)
      *(slash + 1) = '\0';
  }
  return std::string(path);
}

uint32_t ReadHexIni(const char *sec, const char *key, uint32_t defVal,
                    const char *iniPath) {
  char buf[64] = {0};
  GetPrivateProfileStringA(sec, key, "", buf, sizeof(buf), iniPath);
  if (buf[0] == '\0')
    return defVal;
  char *end = nullptr;
  unsigned long val = strtoul(buf, &end, 0);
  return (end == buf || *end != '\0') ? defVal : static_cast<uint32_t>(val);
}

float ReadFloatIni(const char *sec, const char *key, float defVal,
                   const char *iniPath) {
  char buf[64] = {0};
  GetPrivateProfileStringA(sec, key, "", buf, sizeof(buf), iniPath);
  if (buf[0] == '\0')
    return defVal;
  char *end = nullptr;
  float val = strtof(buf, &end);
  if (end == buf || *end != '\0' || !std::isfinite(val))
    return defVal;
  return val;
}

void LoadConfig() {
  if (g_iniPath.empty())
    g_iniPath = GetPluginDirectory() + "steer_assist.ini";

  const char *ini = g_iniPath.c_str();
  int mode = GetPrivateProfileIntA("mode", "mode", 0, ini);
  g_cfg.mode = (mode >= 0 && mode <= 2) ? mode : MODE_BYPASS;
  g_cfg.toggleVk = static_cast<int>(ReadHexIni("mode", "toggle_vk", VK_F11, ini));
  g_cfg.profile = GetPrivateProfileIntA("assist", "profile", 0, ini) == 1
                      ? AssistProfile::Drift
                      : AssistProfile::Race;

  g_cfg.wheelbaseM = clampf(ReadFloatIni("vehicle", "wheelbase_m", 2.50f, ini), 1.5f, 4.5f);
  g_cfg.minAssistSpeedMs = clampf(ReadFloatIni("vehicle", "min_assist_speed_ms", 2.0f, ini), 0.0f, 20.0f);
  g_cfg.logIntervalSec = clampf(ReadFloatIni("debug", "log_interval_sec", 0.50f, ini), 0.10f, 10.0f);

  AssistSettings &s = g_cfg.assistSettings;
  const auto assist = [ini](const char *key, float defVal) {
    return ReadFloatIni("assist", key, defVal, ini);
  };
  s.deadzone = assist("deadzone", 1.0f);
  s.steeringGamma = assist("steering_gamma", 65.0f);
  s.raceNormalRate = assist("race_normal_rate", 20.0f);
  s.raceReturnRate = assist("race_return_rate", 15.0f);
  s.raceSpeedSensitivity = assist("race_speed_sensitivity", 50.0f);
  s.raceCountersteerGain = assist("race_countersteer_gain", 50.0f);
  s.raceCountersteerMax = assist("race_countersteer_max", 30.0f);
  s.raceSlideInputReduction = assist("race_slide_input_reduction", 0.0f);
  s.driftNormalRate = assist("drift_normal_rate", 10.0f);
  s.driftReturnRate = assist("drift_return_rate", 15.0f);
  s.driftSpeedSensitivity = assist("drift_speed_sensitivity", 10.0f);
  s.driftCountersteerGain = assist("drift_countersteer_gain", 50.0f);
  s.driftCountersteerMax = assist("drift_countersteer_max", 60.0f);
  s.driftSlideInputReduction = assist("drift_slide_input_reduction", 50.0f);

  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (GetFileAttributesExA(ini, GetFileExInfoStandard, &fad))
    g_iniLastWrite = fad.ftLastWriteTime;
}

void MaybeReloadConfig() {
  if (g_iniPath.empty())
    return;
  WIN32_FILE_ATTRIBUTE_DATA fad{};
  if (!GetFileAttributesExA(g_iniPath.c_str(), GetFileExInfoStandard, &fad))
    return;
  if (CompareFileTime(&fad.ftLastWriteTime, &g_iniLastWrite) != 0) {
    LoadConfig();
    LogLine("[reload] mode=%d profile=%s\r\n",
            g_cfg.mode, g_cfg.profile == AssistProfile::Drift ? "drift" : "race");
  }
}

bool IsReadable(uintptr_t addr) {
  MEMORY_BASIC_INFORMATION mbi{};
  return addr != 0 &&
         VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi) &&
         mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
}

bool SafeReadFloat(uint32_t addr, float &out) {
  if (!IsReadable(addr))
    return false;
  float val = *reinterpret_cast<const volatile float *>(addr);
  if (!std::isfinite(val))
    return false;
  out = val;
  return true;
}

bool IsWritableFloat(uint32_t addr, HMODULE expectedModule) {
  if (addr == 0)
    return false;
  MEMORY_BASIC_INFORMATION mbi{};
  if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
    return false;
  if (mbi.AllocationBase != expectedModule || mbi.State != MEM_COMMIT || (mbi.Protect & PAGE_GUARD))
    return false;
  DWORD p = mbi.Protect & 0xFF;
  return p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
         p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
}

void LogByteWindow(const char *tag, uintptr_t addr, size_t radius) {
  char hex[256];
  size_t pos = 0;
  hex[0] = '\0';

  for (int offset = -static_cast<int>(radius); offset <= static_cast<int>(radius); ++offset) {
    uintptr_t cur = static_cast<uintptr_t>(static_cast<intptr_t>(addr) + offset);
    uint8_t byte = 0;
    bool ok = IsReadable(cur);
    if (ok)
      byte = *reinterpret_cast<const volatile uint8_t *>(cur);
    int n = 0;
    if (offset == 0) {
      n = snprintf(hex + pos, sizeof(hex) - pos, ok ? "[%02X] " : "[??] ", byte);
    } else {
      n = snprintf(hex + pos, sizeof(hex) - pos, ok ? "%02X " : "?? ", byte);
    }
    if (n <= 0 || pos + static_cast<size_t>(n) >= sizeof(hex))
      break;
    pos += static_cast<size_t>(n);
  }

  LogLine("[hook] %s @ %08X (range %08X..%08X): %s\r\n",
          tag,
          static_cast<unsigned int>(addr),
          static_cast<unsigned int>(addr - radius),
          static_cast<unsigned int>(addr + radius),
          hex);
}

bool FindControllerSteerHook(uint8_t *&outInstr, uint32_t &outDest) {
  HMODULE mod = GetModuleHandleA("RBRControls.dll");
  if (!mod) {
    LogLine("[hook] RBRControls.dll not loaded\r\n");
    return false;
  }

  uintptr_t base = reinterpret_cast<uintptr_t>(mod);
  const IMAGE_DOS_HEADER *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew <= 0)
    return false;

  const IMAGE_NT_HEADERS32 *nt =
      reinterpret_cast<const IMAGE_NT_HEADERS32 *>(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.SizeOfImage == 0)
    return false;

  uintptr_t end = base + nt->OptionalHeader.SizeOfImage;
  uintptr_t cursor = base;

  const int MAX_MATCHES = 16;
  uint8_t *matchInstr[MAX_MATCHES] = {nullptr};
  uint32_t matchDest[MAX_MATCHES] = {0};
  float matchVal[MAX_MATCHES] = {0.0f};
  int matchCount = 0;

  while (cursor < end) {
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(cursor), &mbi, sizeof(mbi)) != sizeof(mbi))
      break;

    uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
    uintptr_t regEnd = regStart + mbi.RegionSize;
    if (regEnd <= cursor)
      break;

    uintptr_t scanStart = cursor > regStart ? cursor : regStart;
    uintptr_t scanEnd = regEnd < end ? regEnd : end;
    DWORD p = mbi.Protect & 0xFF;
    bool exec = (p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY);

    if (mbi.AllocationBase == mod && mbi.State == MEM_COMMIT && !(mbi.Protect & PAGE_GUARD) &&
        exec && scanEnd > scanStart && (scanEnd - scanStart) >= CONTROLLER_PATCH_SIZE) {
      const uint8_t *code = reinterpret_cast<const uint8_t *>(scanStart);
      size_t last = static_cast<size_t>(scanEnd - scanStart) - CONTROLLER_PATCH_SIZE;

      for (size_t i = 0; i <= last; ++i) {
        if (memcmp(code + i, CONTROLLER_STEER_SIG, sizeof(CONTROLLER_STEER_SIG)) != 0)
          continue;
        if (i < sizeof(CONTROLLER_CONTEXT_SIG) ||
            memcmp(code + i - sizeof(CONTROLLER_CONTEXT_SIG),
                   CONTROLLER_CONTEXT_SIG, sizeof(CONTROLLER_CONTEXT_SIG)) != 0)
          continue;

        uint32_t dest = 0;
        memcpy(&dest, code + i + 4, sizeof(dest));
        float cur = 0.0f;
        if (!IsWritableFloat(dest, mod) || !SafeReadFloat(dest, cur) || fabsf(cur) > 1.25f)
          continue;

        if (matchCount < MAX_MATCHES) {
          matchInstr[matchCount] = const_cast<uint8_t *>(code + i);
          matchDest[matchCount] = dest;
          matchVal[matchCount] = cur;
        }
        matchCount++;
      }
    }
    cursor = regEnd;
  }

  if (matchCount == 0) {
    LogLine("[hook] controller signature not found\r\n");
    return false;
  }

  if (matchCount > 1) {
    LogLine("[hook] WARNING: found %d controller publisher candidates\r\n", matchCount);
  }

  int shown = matchCount < MAX_MATCHES ? matchCount : MAX_MATCHES;
  for (int i = 0; i < shown; ++i) {
    uintptr_t addr = reinterpret_cast<uintptr_t>(matchInstr[i]);
    LogLine("[hook] candidate[%d] at %08X -> %08X (val=%.4f)%s\r\n",
            i,
            static_cast<unsigned int>(addr),
            matchDest[i],
            matchVal[i],
            i == 0 ? " [SELECTED]" : "");
    LogByteWindow("bytes", addr, 2); // 2 bytes before and 2 bytes after (brackets mark hooked byte)
  }

  outInstr = matchInstr[0];
  outDest = matchDest[0];
  return true;
}

void PollHotkey() {
  static bool prevDown = false;
  if (g_cfg.toggleVk <= 0)
    return;
  bool down = (GetAsyncKeyState(g_cfg.toggleVk) & 0x8000) != 0;
  if (down && !prevDown) {
    g_cfg.mode = (g_cfg.mode + 1) % 3;
    g_assistState = {};
    LogLine("[toggle] mode -> %d\r\n", g_cfg.mode);
  }
  prevDown = down;
}

float ComputeDeltaSeconds() {
  LARGE_INTEGER now;
  QueryPerformanceCounter(&now);
  // g_qpcFreq and g_lastTick are set in InitPlugin before any hook exists.
  const double dt = static_cast<double>(now.QuadPart - g_lastTick.QuadPart) /
                    static_cast<double>(g_qpcFreq.QuadPart);
  g_lastTick = now;
  return clampf(static_cast<float>(dt), 0.001f, 0.05f);
}

float ComputeAssistSteer(uint32_t esi, float rawInput) {
  PollHotkey();
  float dt = ComputeDeltaSeconds();

  if (!std::isfinite(rawInput))
    rawInput = 0.0f;
  rawInput = clampf(rawInput, -1.0f, 1.0f);

  float rawDriverInput = rawInput;
  float yawRate = 0.0f;
  float speedMs = 0.0f;
  bool inputValid = false;
  bool yawValid = false;
  bool speedValid = false;
  bool motionValid = false;
  RbrDecodedMotion motion{};

  if (esi != 0) {
    if (g_activeHook == HOOK_CONTROLLER)
      inputValid = true;
    if (g_activeHook == HOOK_FALLBACK) {
      float drv = 0.0f;
      if (SafeReadFloat(esi + OFF_DRIVER_STEER, drv) && fabsf(drv) <= 1.25f) {
        rawDriverInput = drv;
        rawInput = clampf(drv, -1.0f, 1.0f);
        inputValid = true;
      } else if (SafeReadFloat(esi + OFF_DRIVER_STEER_FALLBACK, drv) && fabsf(drv) <= 1.25f) {
        rawDriverInput = drv;
        rawInput = clampf(drv, -1.0f, 1.0f);
        inputValid = true;
      }
    }

    speedValid = SafeReadFloat(esi + OFF_SPEED_MS, speedMs) && speedMs >= 0.0f && speedMs <= 120.0f;
    yawValid = SafeReadFloat(esi + OFF_YAW_RATE, yawRate) && fabsf(yawRate) <= 20.0f;

    RbrWorldVelocity vel{};
    RbrQuaternion quat{};
    bool velOk = SafeReadFloat(esi + OFF_WORLD_VEL_X, vel.x) &&
                 SafeReadFloat(esi + OFF_WORLD_VEL_Y, vel.y) &&
                 SafeReadFloat(esi + OFF_WORLD_VEL_Z, vel.z);
    bool quatOk = SafeReadFloat(esi + OFF_QUAT_X, quat.x) &&
                  SafeReadFloat(esi + OFF_QUAT_Y, quat.y) &&
                  SafeReadFloat(esi + OFF_QUAT_Z, quat.z) &&
                  SafeReadFloat(esi + OFF_QUAT_W, quat.w);
    motionValid = velOk && quatOk && speedValid && rbrDecodeMotion(vel, quat, speedMs, motion);
  }

  float outSteer = rawInput;
  float assistTarget = rawInput;
  AssistTelemetry tel{};
  AssistAxleData axle{};
  float slideFactor = 0.0f;

  if (motionValid) {
    tel.steerStickX = rawInput;
    tel.localVelocityX = motion.localVelocity.x;
    tel.localVelocityZ = -motion.localVelocity.y;
    tel.speedKmh = motion.speedMs * 3.6f;
    tel.angularY = yawValid ? yawRate : 0.0f;
    tel.frontAxle.z = 0.5f * g_cfg.wheelbaseM;
    tel.rearAxle.z = -0.5f * g_cfg.wheelbaseM;
    tel.frontLeftLoaded = motion.speedMs >= g_cfg.minAssistSpeedMs;
    tel.frontRightLoaded = tel.frontLeftLoaded;
    axle = calculateAxleData(tel);
    slideFactor = getAssistSlideFactor(tel, axle);
  }

  if (g_cfg.mode != MODE_ASSIST)
    g_assistState = {};

  if (g_cfg.mode == MODE_PASSTHROUGH_90) {
    outSteer = clampf(rawInput * 0.90f, -1.0f, 1.0f);
  } else if (g_cfg.mode == MODE_ASSIST && motionValid) {
    assistTarget = updateAssist(tel, g_cfg.assistSettings, g_cfg.profile, g_assistState, dt, 1.0f);
    outSteer = clampf(assistTarget, -1.0f, 1.0f);
  }

  g_reloadAccum += dt;
  if (g_reloadAccum >= 1.0) {
    g_reloadAccum = 0.0;
    MaybeReloadConfig();
  }

  // g_logAccum += dt;
  // if (g_logAccum >= g_cfg.logIntervalSec) {
  //   g_logAccum = 0.0;
  //   const float rearAngle = motionValid ? axle.rearAngleDeg : 0.0f;
  //   const float betaDeg =
  //       motionValid
  //           ? std::atan2(tel.localVelocityX,
  //                        std::max(std::fabs(tel.localVelocityZ), 0.25f)) *
  //                 57.2957795131f
  //           : 0.0f;
  //   LogLine(
  //       "hook=%d esi=%08X mode=%d profile=%s input=%.4f raw=%.4f manual=%.4f "
  //       "assist=%.4f lua_target=%.4f out=%.4f world=(%.3f,%.3f,%.3f) "
  //       "local=(%.3f,%.3f,%.3f) speed=%.3f yaw=%.4f quat_yaw=%.4f qnorm=%.5f "
  //       "beta=%.2f rearAngle=%.2f slide=%.3f valid=%d%d%d%d dt=%.4f\r\n",
  //       g_activeHook, esi, g_cfg.mode,
  //       g_cfg.profile == AssistProfile::Drift ? "drift" : "race",
  //       rawDriverInput, rawInput, g_assistState.manualSteer,
  //       g_assistState.assistSteer, assistTarget, outSteer,
  //       motion.worldVelocity.x, motion.worldVelocity.y, motion.worldVelocity.z,
  //       motion.localVelocity.x, motion.localVelocity.y, motion.localVelocity.z,
  //       motion.speedMs, yawRate, motion.yawRad, motion.quaternionNorm, betaDeg,
  //       rearAngle, slideFactor, inputValid ? 1 : 0, motionValid ? 1 : 0,
  //       yawValid ? 1 : 0, speedValid ? 1 : 0, dt);
  // }

  return outSteer;
}

void RecordCarEsi(uint32_t esi) {
  if (esi != 0)
    g_carEsi = esi;
}

// Called from FallbackDetourStub.
extern "C" float ProcessFallbackHook(uint32_t edi, uint32_t esi, float rawSteer) {
  RecordCarEsi(esi);
  if (g_lastCarEsi != g_carEsi) {
    g_lastCarEsi = g_carEsi;
    LogLine("[hit] fallback hook edi=%08X esi=%08X raw=%.4f\r\n", edi, esi, rawSteer);
  }
  return ComputeAssistSteer(esi, rawSteer);
}

// Called from ControllerDetourStub.
extern "C" float ProcessControllerHook(float currentSteer) {
  if (g_lastCarEsi != g_carEsi) {
    g_lastCarEsi = g_carEsi;
    LogLine("[hit] controller hook raw=%.4f esi=%08X\r\n", currentSteer, g_carEsi);
  }
  if (!std::isfinite(currentSteer))
    currentSteer = 0.0f;

  // Always run this, so the hotkey and ini reload work in every mode.
  const float outSteer = ComputeAssistSteer(g_carEsi, currentSteer);
  return g_cfg.mode == MODE_BYPASS ? currentSteer : outSteer;
}

// Read-only observer at HOOK_ADDR: records ESI without modifying steering.
__attribute__((naked)) void EsiObserverStub() {
  __asm__ volatile(
      ".intel_syntax noprefix\n"
      // No C++ call here, so no register other than flags is touched.
      "pushfd\n"
      "test    esi, esi\n"
      "jz      1f\n"
      "mov     dword ptr [%c0], esi\n"     // g_carEsi = esi
      "1:\n"
      "popfd\n"
      // Replay the 5-byte instruction we overwrote.
      "movss   dword ptr [edi + 0x0C], xmm0\n"
      // push + ret returns to the game without using a register.
      "push    %c1\n"
      "ret\n"
      ".att_syntax prefix\n"
      :
      : "i"(&g_carEsi), "i"(RETURN_ADDR)
      : "memory");
}

// Fallback hook at HOOK_ADDR: xmm0 holds the steering about to be stored.
__attribute__((naked)) void FallbackDetourStub() {
  __asm__ volatile(
      ".intel_syntax noprefix\n"
      // Save flags and integer registers; ebp remembers the game's stack.
      "pushfd\n"
      "pushad\n"
      "mov     ebp, esp\n"
      // 16-byte aligned frame: 16 bytes of arguments + 512 bytes for fxsave.
      "and     esp, -16\n"
      "sub     esp, 0x210\n"
      // Save all x87/MMX/XMM state, which the C++ code may clobber.
      "fxsave  [esp + 0x10]\n"
      // ProcessFallbackHook(edi, esi, xmm0)
      "mov     dword ptr [esp], edi\n"
      "mov     dword ptr [esp + 4], esi\n"
      "movss   dword ptr [esp + 8], xmm0\n"
      // The C++ ABI expects a clear direction flag and an empty x87 stack.
      "cld\n"
      "emms\n"
      "call    %P0\n"
      // The float result is in st(0). Restore state, then put it in xmm0.
      "fstp    dword ptr [esp]\n"
      "fxrstor [esp + 0x10]\n"
      "movss   xmm0, dword ptr [esp]\n"
      "mov     esp, ebp\n"
      "popad\n"
      "popfd\n"
      // Replay the overwritten store with the new value, then return.
      "movss   dword ptr [edi + 0x0C], xmm0\n"
      "push    %c1\n"
      "ret\n"
      ".att_syntax prefix\n"
      :
      : "i"(ProcessFallbackHook), "i"(RETURN_ADDR)
      : "memory");
}

// Controller hook in RBRControls.dll: xmm6 holds the steering about to be stored.
__attribute__((naked)) void ControllerDetourStub() {
  __asm__ volatile(
      ".intel_syntax noprefix\n"
      // Save flags and integer registers; ebp remembers the game's stack.
      "pushfd\n"
      "pushad\n"
      "mov     ebp, esp\n"
      // 16-byte aligned frame: 16 bytes of arguments + 512 bytes for fxsave.
      "and     esp, -16\n"
      "sub     esp, 0x210\n"
      // Save all x87/MMX/XMM state, which the C++ code may clobber.
      "fxsave  [esp + 0x10]\n"
      // ProcessControllerHook(xmm6)
      "movss   dword ptr [esp], xmm6\n"
      // The C++ ABI expects a clear direction flag and an empty x87 stack.
      "cld\n"
      "emms\n"
      "call    %P0\n"
      // The float result is in st(0). Restore state, then put it in xmm6.
      "fstp    dword ptr [esp]\n"
      "fxrstor [esp + 0x10]\n"
      "movss   xmm6, dword ptr [esp]\n"
      "mov     esp, ebp\n"
      "popad\n"
      "popfd\n"
      // Replay the overwritten store. jecxz null-checks without changing
      // flags, which the game may still need after this point.
      "push    ecx\n"
      "mov     ecx, dword ptr [%c1]\n"
      "jecxz   1f\n"
      "movss   dword ptr [ecx], xmm6\n"
      "1:\n"
      "pop     ecx\n"
      // Continue right after the 8-byte patch.
      "jmp     dword ptr [%c2]\n"
      ".att_syntax prefix\n"
      :
      : "i"(ProcessControllerHook), "i"(&g_controllerSteerAddr), "i"(&g_controllerResumeAddr)
      : "memory");
}

// Overwrites code with "jmp detour" (5 bytes) and fills the rest with NOPs.
// patchSize must be >= 5 and end on an instruction boundary.
bool WriteJump(uint8_t *addr, uintptr_t detourAddr, size_t patchSize, uint8_t *savedOrig) {
  DWORD oldProtect = 0;
  if (!VirtualProtect(addr, patchSize, PAGE_EXECUTE_READWRITE, &oldProtect))
    return false;

  memcpy(savedOrig, addr, patchSize);

  // rel32 wraps around in a 32-bit process, so any target is reachable.
  const uint32_t rel = static_cast<uint32_t>(detourAddr - (reinterpret_cast<uintptr_t>(addr) + 5));
  addr[0] = 0xE9;
  memcpy(addr + 1, &rel, sizeof(rel));
  memset(addr + 5, 0x90, patchSize - 5);

  VirtualProtect(addr, patchSize, oldProtect, &oldProtect);
  FlushInstructionCache(GetCurrentProcess(), addr, patchSize);
  return true;
}

// Patches HOOK_ADDR with either the ESI observer or the fallback stub.
bool InstallGameHook(void (*stub)()) {
  static const uint8_t expected[GAME_PATCH_SIZE] = {0xF3, 0x0F, 0x11, 0x47, 0x0C};
  uint8_t *target = reinterpret_cast<uint8_t *>(HOOK_ADDR);
  if (memcmp(target, expected, sizeof(expected)) != 0) {
    LogLine("[hook] fallback signature mismatch at %08X\r\n", HOOK_ADDR);
    return false;
  }
  if (!WriteJump(target, reinterpret_cast<uintptr_t>(stub), GAME_PATCH_SIZE, g_gameOrigBytes))
    return false;
  g_gameHookInstalled = true;
  return true;
}

bool InstallControllerHook() {
  uint8_t *instr = nullptr;
  uint32_t dest = 0;
  if (!FindControllerSteerHook(instr, dest))
    return false;

  // The stub reads these, so set them before patching.
  g_controllerSteerAddr = dest;
  g_controllerResumeAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(instr) + CONTROLLER_PATCH_SIZE);

  if (!WriteJump(instr, reinterpret_cast<uintptr_t>(&ControllerDetourStub),
                 CONTROLLER_PATCH_SIZE, g_controllerOrigBytes))
    return false;

  g_controllerPatchAddr = instr;
  g_activeHook = HOOK_CONTROLLER;
  if (InstallGameHook(&EsiObserverStub)) // Best-effort; controller hook still runs if ESI isn't captured yet.
    LogLine("[init] ESI observer installed at 0x%08X (read-only)\r\n", HOOK_ADDR);
  LogLine("[init] active hook: MODE 1 (controller signature)\r\n");
  return true;
}

bool InstallFallbackHook() {
  if (!InstallGameHook(&FallbackDetourStub))
    return false;

  g_activeHook = HOOK_FALLBACK;
  LogLine("[init] active hook: MODE 2 (fallback 0x%08X)\r\n", HOOK_ADDR);
  return true;
}

void RestoreBytes(uint8_t *addr, const uint8_t *orig, size_t size) {
  DWORD oldProtect = 0;
  if (VirtualProtect(addr, size, PAGE_EXECUTE_READWRITE, &oldProtect)) {
    memcpy(addr, orig, size);
    VirtualProtect(addr, size, oldProtect, &oldProtect);
    FlushInstructionCache(GetCurrentProcess(), addr, size);
  }
}

void RemoveHook() {
  if (g_controllerPatchAddr != nullptr) {
    RestoreBytes(g_controllerPatchAddr, g_controllerOrigBytes, CONTROLLER_PATCH_SIZE);
    g_controllerPatchAddr = nullptr;
  }
  if (g_gameHookInstalled) {
    RestoreBytes(reinterpret_cast<uint8_t *>(HOOK_ADDR), g_gameOrigBytes, GAME_PATCH_SIZE);
    g_gameHookInstalled = false;
  }
  g_activeHook = HOOK_NONE;
}

void InitPlugin() {
  if (g_initialized || g_shuttingDown)
    return;
  g_initialized = true;

  std::string logPath = GetPluginDirectory() + "steer_assist.log";
  g_logFile = CreateFileA(logPath.c_str(), GENERIC_WRITE,
                          FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

  LoadConfig();
  QueryPerformanceFrequency(&g_qpcFreq);
  QueryPerformanceCounter(&g_lastTick);

  // Mode 1: controller signature hook + read-only ESI observer.
  // Mode 2: fallback hook at HOOK_ADDR if Mode 1 is unavailable.
  if (!InstallControllerHook() && !InstallFallbackHook()) {
    LogLine("[init] failed to install any hook\r\n");
  }
}

DWORD WINAPI HookWorkerProc(LPVOID) {
  InitPlugin();
  return 0;
}

void ScheduleHookInstall() {
  if (InterlockedCompareExchange(&g_workerStarted, 1, 0) != 0)
    return;
  HANDLE h = CreateThread(nullptr, 0, HookWorkerProc, nullptr, 0, nullptr);
  if (h)
    CloseHandle(h);
  else
    InterlockedExchange(&g_workerStarted, 0);
}

bool IsRbrProcess() {
  char exePath[MAX_PATH] = {0};
  GetModuleFileNameA(nullptr, exePath, MAX_PATH);
  return strstr(exePath, "RichardBurnsRally") != nullptr;
}

void ShutdownPlugin() {
  g_shuttingDown = true;
  if (!g_initialized)
    return;
  RemoveHook();
  if (g_logFile != INVALID_HANDLE_VALUE) {
    CloseHandle(g_logFile);
    g_logFile = INVALID_HANDLE_VALUE;
  }
  g_initialized = false;
}

struct RbrPluginVtable {
  void *(__attribute__((thiscall)) * deletingDtor)(void *, unsigned int);
  const char *(__attribute__((thiscall)) * getName)(void *);
  void(__attribute__((thiscall)) * drawFrontEndPage)(void *);
  void(__attribute__((thiscall)) * drawResultsUI)(void *);
  void(__attribute__((thiscall)) * handleFrontEndEvents)(void *, char, bool, bool, bool, bool, bool);
  void(__attribute__((thiscall)) * tickFrontEndPage)(void *, float);
  void(__attribute__((thiscall)) * stageStarted)(void *, int, const char *, bool);
  void(__attribute__((thiscall)) * handleResults)(void *, float, float, float, const char *);
  void(__attribute__((thiscall)) * checkPoint)(void *, float, int, const char *);
};

struct RbrPluginInstance {
  const RbrPluginVtable *vtable;
};

void *__attribute__((thiscall)) PluginDeletingDtor(void *self, unsigned int) { return self; }
const char *__attribute__((thiscall)) PluginGetName(void *) { return "RBR Steer Assist"; }
void __attribute__((thiscall)) PluginDrawFrontEndPage(void *) {}
void __attribute__((thiscall)) PluginDrawResultsUI(void *) {}
void __attribute__((thiscall)) PluginHandleFrontEndEvents(void *, char, bool, bool, bool, bool, bool) {}
void __attribute__((thiscall)) PluginTickFrontEndPage(void *, float) {}
void __attribute__((thiscall)) PluginStageStarted(void *, int, const char *, bool) {}
void __attribute__((thiscall)) PluginHandleResults(void *, float, float, float, const char *) {}
void __attribute__((thiscall)) PluginCheckPoint(void *, float, int, const char *) {}

const RbrPluginVtable g_pluginVtable = {
    &PluginDeletingDtor, &PluginGetName, &PluginDrawFrontEndPage,
    &PluginDrawResultsUI, &PluginHandleFrontEndEvents, &PluginTickFrontEndPage,
    &PluginStageStarted, &PluginHandleResults, &PluginCheckPoint,
};

RbrPluginInstance g_pluginInstance = {&g_pluginVtable};

} // namespace

extern "C" __declspec(dllexport) RbrPluginInstance *__cdecl RBR_CreatePlugin(void *) {
  if (IsRbrProcess())
    ScheduleHookInstall();
  return &g_pluginInstance;
}

BOOL WINAPI DllMain(HMODULE hModule, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH)
    DisableThreadLibraryCalls(hModule);
  else if (reason == DLL_PROCESS_DETACH)
    ShutdownPlugin();
  return TRUE;
}