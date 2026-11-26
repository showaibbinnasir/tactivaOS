#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

// Dependency-free classic 12-key multi-tap editor for WPA2/WPA3 passphrases.
// * cycles lower/upper/123/symbols; # deletes; 0 provides space.
// Same-key presses within 850ms cycle the last character; different keys commit.
class NokiaKeypad {
public:
  enum Mode:uint8_t { LOWER=0, UPPER=1, NUMBERS=2, SYMBOLS=3 };
  void clear() {
    volatile char *p=buf_;
    for(size_t i=0; i<sizeof(buf_); ++i)p[i]=0;
    len_=0;lastKey_=-1;idx_=0;lastTime_=0;mode_=LOWER;
  }
  const char* value() const {return buf_;}
  size_t length() const {return len_;}
  Mode mode() const {return mode_;}
  void press(uint8_t key,uint32_t now) {
    if(key==10) {mode_=static_cast<Mode>((mode_+1)%4);lastKey_=-1;return;} // *
    if(key==11) {if(len_){--len_;buf_[len_]=0;}lastKey_=-1;return;} // #
    if(key>9)return;
    const char* chars=group(key);
    if(!chars||!chars[0])return;
    const size_t n=strlen(chars);
    if(lastKey_==(int)key && len_ && (uint32_t)(now-lastTime_)<=850u) {
      idx_=(idx_+1)%n;
      buf_[len_-1]=chars[idx_];
    } else {
      if(len_>=63) {lastKey_=-1;return;} // Wi-Fi passphrase max 63 ASCII chars
      idx_=0;
      buf_[len_++]=chars[0];
      buf_[len_]=0;
    }
    lastKey_=key;lastTime_=now;
  }
private:
  const char* group(uint8_t key) const {
    static const char* lower[]={" 0","1.,!?@","abc2","def3","ghi4","jkl5","mno6","pqrs7","tuv8","wxyz9"};
    static const char* upper[]={" 0","1.,!?@","ABC2","DEF3","GHI4","JKL5","MNO6","PQRS7","TUV8","WXYZ9"};
    static const char* numbers[]={"0","1","2","3","4","5","6","7","8","9"};
    static const char* symbols[]={" ","!@#$","%^&*","()_+","-=[]","{};:","'\"\\|",",.<>/","?`~","\\\\"};
    return (mode_==LOWER?lower:mode_==UPPER?upper:mode_==NUMBERS?numbers:symbols)[key];
  }
  char buf_[64]{};
  size_t len_=0;
  Mode mode_=LOWER;
  int8_t lastKey_=-1;
  size_t idx_=0;
  uint32_t lastTime_=0;
};
