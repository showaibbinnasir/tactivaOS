#include "RainbowTouch.h"
#include <Preferences.h>
namespace RainbowTouch {
Engine engine;
static constexpr const char *NVS_NAME = "rainbowtouch";
void begin() {
  Preferences prefs;
  uint8_t mode = NORMAL;
  uint8_t err = 0;
  if (prefs.begin(NVS_NAME, true)) {
    mode = prefs.getUChar("mode", NORMAL);
    err = prefs.getUChar("calErr", 0);
    prefs.end();
  }
  engine.restore(static_cast<Mode>(mode), err);
}
void chooseMode(Mode mode) {
  engine.setMode(mode);
  Preferences prefs;
  if (prefs.begin(NVS_NAME, false)) {
    prefs.putUChar("mode", static_cast<uint8_t>(engine.mode()));
    prefs.end();
  }
}
void finishCalibration(int averageErrorPx) {
  engine.setCalibrationError(averageErrorPx);
  Preferences prefs;
  if (prefs.begin(NVS_NAME, false)) {
    prefs.putUChar("calErr", static_cast<uint8_t>(engine.calibrationError()));
    prefs.end();
  }
}
void clearCalibration() {
  engine.resetCalibration();
  Preferences prefs;
  if (prefs.begin(NVS_NAME, false)) {
    prefs.remove("calErr");
    prefs.end();
  }
}
} // namespace RainbowTouch
