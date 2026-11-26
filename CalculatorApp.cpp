#include "CalculatorApp.h"
#include <math.h>
#include <stdlib.h>

namespace {
const char *keys[20] = {
  "AC", "/", "*", "CE",
  "7", "8", "9", "-",
  "4", "5", "6", "+",
  "1", "2", "3", "=",
  "%", "0", ".", "="
};
constexpr uint16_t CALC_PINK = 0xF53F; // light pink
constexpr uint16_t CALC_PURPLE = 0x800F;
constexpr uint16_t CALC_INK = 0x3186;
constexpr uint16_t CALC_WHITE = 0xFFFF;
constexpr uint16_t CALC_DARK = 0x3186;
constexpr uint16_t CALC_SOFT = 0xDEFB;
}
uint16_t CalculatorApp::bg() const { return dark ? CALC_DARK : CALC_PINK; }
uint16_t CalculatorApp::text() const { return dark ? CALC_WHITE : 0x0000; }
uint16_t CalculatorApp::accent() const { return dark ? CALC_INK : CALC_PURPLE; }
uint16_t CalculatorApp::pad() const { return CALC_WHITE; }
int CalculatorApp::keypadTop() const { return top + (largeTargets ? 112 : 158); }
void CalculatorApp::begin(Arduino_GFX *d, int statusBarHeight) {
  gfx = d; top = constrain(statusBarHeight, 0, 90);
  if (gfx) gfx->setTextWrap(false);
}
void CalculatorApp::enter() { active = true; render(); }
void CalculatorApp::leave() { active = false; pressedIndex = -1; flashIndex = -1; }
void CalculatorApp::setDark(bool enabled) { dark = enabled; if (active) render(); }
void CalculatorApp::toggleTheme() { setDark(!dark); }
void CalculatorApp::setLargeTargets(bool enabled, bool redraw) {
  if (largeTargets == enabled) return;
  largeTargets = enabled;
  if (active && redraw) render();
}
bool CalculatorApp::compatibleRelease(int sx, int sy, int ex, int ey) const {
  const int start = keyAt(sx, sy);
  if (start < 0) return false;
  if (keyAt(ex, ey) == start) return true;
  // A tiny movement across a key boundary is plausible touchscreen jitter.
  // Never accept a full drag to a different key as a press.
  return abs(ex - sx) <= 12 && abs(ey - sy) <= 12;
}

void CalculatorApp::render() {
  if (!active || !gfx) return;
  // Absolutely no drawing above OS status bar.
  gfx->fillRect(0, top, 480, 480-top, bg());
  drawHeader(); drawPad();
}
void CalculatorApp::drawHeader() {
  gfx->setTextColor(dark ? 0xCE79 : CALC_PURPLE);
  gfx->setTextSize(2); gfx->setCursor(23, top+12); gfx->print("PULSE CALC");
  gfx->setTextSize(1); gfx->setCursor(382, top+18); gfx->print(dark ? "DARK" : "PINK");
  drawDisplay(false);
}
void CalculatorApp::drawDisplay(bool animated) {
  int y = top+48;
  gfx->fillRect(12, y, 456, largeTargets ? 64 : 105, bg());
  gfx->setTextColor(dark ? 0xC638 : 0x600C);
  gfx->setTextSize(2);
  // Small expression line, right aligned; truncates on the left.
  String expr = expression;
  if (expr.length() > 32) expr = expr.substring(expr.length()-32);
  gfx->setCursor(max(15, 464 - (int)expr.length()*12), y+4);
  gfx->print(expr);
  String shown = error ? "Error" : entry;
  if (shown.length() > 13) shown = shown.substring(0, 13);
  int scale = largeTargets ? 3 : (shown.length() > 10 ? 3 : (shown.length() > 7 ? 4 : 5));
  int width = shown.length()*6*scale;
  int shift = 0;
  if (animated && inputAnimating) {
    uint32_t elapsed = millis()-inputAt;
    if (elapsed < 150) shift = (int)(9 * (150-elapsed) / 150);
  }
  gfx->setTextColor(text()); gfx->setTextSize(scale);
  gfx->setCursor(max(12, 463-width), y+(largeTargets ? 30 : 43)+shift); gfx->print(shown);
}
void CalculatorApp::drawPad() {
  int p = keypadTop();
  gfx->fillRoundRect(0,p,480,480-p,36, pad());
  for (int i=0;i<20;i++) {
    if (i == 19) continue; // equals key is a two-row merged area
    if (i==15) continue;
    drawKey(i, false);
  }
  drawKey(15,false);
}
void CalculatorApp::drawKey(int index, bool pressed) {
  int row = index/4, col = index%4;
  int p = keypadTop();
  int available = 480-p;
  int h = available/5;
  int x = col*120 + 4, y = p + row*h + 2;
  int w = 112, hh = h-4;
  if (index==15) hh = 2*h-4;
  bool equal = index==15;
  if (equal) {
    gfx->fillRoundRect(x,y,w,hh,13, pressed ? (dark ? 0x5AEB : 0xA1F4) : accent());
  } else {
    gfx->fillRoundRect(x,y,w,hh,13, pressed ? (dark ? 0xD69A : CALC_SOFT) : CALC_WHITE);
  }
  String label = keys[index];
  uint16_t color = equal ? CALC_WHITE : ((index<4 || col==3) ? (dark ? CALC_INK : CALC_PURPLE) : 0x0000);
  if (index == 0) label="C";
  gfx->setTextColor(color);
  int scale = 3;
  int tx = x + (w-(int)label.length()*6*scale)/2;
  int ty = y + (hh-8*scale)/2;
  gfx->setTextSize(scale); gfx->setCursor(tx,ty); gfx->print(label);
}
int CalculatorApp::keyAt(int x, int y) const {
  if(x<0 || x>=480 || y<keypadTop() || y>=480) return -1;
  int h=(480-keypadTop())/5;
  int row=min(4, (y-keypadTop())/h);
  int col=x/120;
  if(col==3 && row>=3) return 15;
  return row*4+col;
}
void CalculatorApp::touchDown(int x,int y) {
  if(!active) return;
  if(y>=top && y<top+38 && x>365) { toggleTheme(); return; }
  int idx=keyAt(x,y);
  if(idx<0) return;
  pressedIndex=idx; pressAt=millis(); drawKey(idx,true);
}
void CalculatorApp::touchUp(int x,int y) {
  if(!active || pressedIndex<0) return;
  int was=pressedIndex; pressedIndex=-1;
  if(keyAt(x,y)==was) {
    apply(keys[was]);
    flashIndex=was; flashAt=millis(); drawKey(was,true);
  } else drawKey(was,false);
}
void CalculatorApp::touchCancel() { if(pressedIndex>=0) {int i=pressedIndex;pressedIndex=-1;drawKey(i,false);} }
void CalculatorApp::tick() {
  if(!active) return;
  if(flashIndex>=0 && millis()-flashAt>=115) {
    int old=flashIndex; flashIndex=-1; drawKey(old,false);
  }
  if(inputAnimating) {
    if(millis()-inputAt>=150) { inputAnimating=false; drawDisplay(false); }
    else drawDisplay(true);
  }
  if(pressedIndex>=0 && millis()-pressAt>500) {
    // Held touch still remains highlighted until release.
  }
}
String CalculatorApp::format(double v) {
  if(!isfinite(v) || fabs(v)>1e13) return "Error";
  if(fabs(v)<1e-10) v=0;
  char buf[40]; snprintf(buf,sizeof(buf),"%.8f",v);
  String s(buf);
  while(s.indexOf('.')>=0 && s.endsWith("0")) s.remove(s.length()-1);
  if(s.endsWith(".")) s.remove(s.length()-1);
  return s;
}
void CalculatorApp::apply(const String &key) {
  if(key=="AC") { entry="0"; expression=""; accumulator=0; pending=0; error=false; fresh=false; }
  else if(key=="CE") { entry="0"; error=false; fresh=false; }
  else if(key=="=" ) {
    if(!error && pending) {
      double b=entry.toDouble(), result=accumulator;
      if(pending=='+') result+=b;
      else if(pending=='-') result-=b;
      else if(pending=='*') result*=b;
      else if(pending=='/') result= b==0 ? NAN : result/b;
      expression += " " + entry + " =";
      entry=format(result); error=(entry=="Error"); pending=0; fresh=true;
    }
  }
  else if(key=="+"||key=="-"||key=="*"||key=="/") {
    if(!error) {
      if(pending && !fresh) {
        double b=entry.toDouble();
        double r=accumulator;
        if(pending=='+') r+=b; else if(pending=='-') r-=b;
        else if(pending=='*') r*=b; else if(pending=='/') r=b==0?NAN:r/b;
        entry=format(r); error=(entry=="Error");
      }
      if(!error) {accumulator=entry.toDouble(); pending=key[0]; expression=entry+" "+key; fresh=true;}
    }
  }
  else if(key=="%") { if(!error) { entry=format(entry.toDouble()/100.0); fresh=false;} }
  else if(key=="." || (key.length()==1 && key[0]>='0' && key[0]<='9')) {
    if(error) {entry="0"; expression=""; pending=0;error=false;fresh=false;}
    if(fresh) {entry="0";fresh=false; if(!pending) expression="";}
    if(key==".") {if(entry.indexOf('.')<0) entry+=".";}
    else if(entry.length()<13) {if(entry=="0")entry=key;else entry+=key;}
  }
  inputAt=millis(); inputAnimating=true; render();
  if(pressedIndex<0) { // brief visual feedback on serial invocation
  }
}
void CalculatorApp::press(const char *key) { if(active && key) apply(String(key)); }
