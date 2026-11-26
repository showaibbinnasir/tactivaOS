#pragma once
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include "TouchStudyCore.h"

// Pilot study: volatile 50-trial session only. No NVS writes or HTTP requests.
class TouchStudyApp {
public:
  bool begin(Arduino_GFX* display, int top=48);
  void enter(uint8_t touchMode);
  void leave();
  void poll(const bool down[16], const int16_t x[16], const int16_t y[16],
            uint32_t now, bool enabled);
  void tick();
  void redraw();
private:
  enum Screen : uint8_t { INTRO, RUNNING, REVIEW, RESULTS };
  Arduino_GFX* d_=nullptr;
  int top_=48;
  Screen screen_=INTRO;
  TouchStudy::Recorder recorder_;
  uint16_t previousMask_=0;
  bool waitingForRelease_=false;
  uint32_t sessionStart_=0, targetShown_=0, releasedAt_=0;
  uint8_t currentMode_=0, lastCategory_=0;
  uint16_t lastX_=0, lastY_=0;
  void startSession(uint32_t now);
  void accept(uint8_t id,uint16_t x,uint16_t y,uint32_t now);
  void button(uint16_t x,uint16_t y,uint32_t now);
  void drawIntro();
  void drawTrial();
  void drawReview();
  void drawResults();
  void base(const char* title);
  void txt(int x,int y,int size,uint16_t color,const char* str);
  void exportCurrent();
};
