#include "Arduino.h"
#include "I2S.h"
#include "MIDIUSB.h"
#include "USB.h"
std::deque<uint8_t> fakeUsbMidi; FakeMidiUSB MidiUSB; FakeUSB USB;
std::deque<uint8_t> fakeMidi; uint32_t fakeMs=0; FakeSerial Serial1; std::vector<int16_t> outBuf;
#include "../../firmware/The_SynthNES/The_SynthNES.ino"
#include <cstdio>
int main(){
 setup(); setup1();
 // events: (sample, bytes)
 struct E{int s; std::vector<uint8_t> b;};
 std::vector<E> ev={{0,{0x92,45,100}},{40000,{0x82,45,0}},{48000,{0x93,40,127}},{60000,{0x83,40,0}},{62000,{0x93,60,127}},{74000,{0x83,60,0}},{76000,{0x90,72,100}},{76000,{0x92,48,100}},{76000,{0x93,38,90}}};
 size_t ei=0;
 for(int n=0;n<110000;n++){
   while(ei<ev.size()&&ev[ei].s<=n){for(auto b:ev[ei].b)fakeMidi.push_back(b);ei++;}
   if(n%48==0){fakeMs++; loop();}
   loop1();
 }
 int16_t mx=0; double rms=0; for(auto s:outBuf){if(abs(s)>mx)mx=abs(s); rms+=double(s)*s;}
 printf("samples=%zu peak=%d rms=%.0f\n",outBuf.size(),mx,sqrt(rms/outBuf.size()));
 printf("tri period A2=%d (exp %d) ",periodForPitch(45-69,32),(int)lrint(1789773/(32*110.0))-1);printf("period(C4)=%d expect %d\n",periodForPitch(60-69,16), (int)lrint(1789773/(16*261.6256))-1);
 FILE*f=fopen("out.wav","wb"); uint32_t ds=outBuf.size()*2, r=48000, br=96000; uint16_t one=1,bits=16,ba=2;
 fwrite("RIFF",1,4,f); uint32_t cs=36+ds; fwrite(&cs,4,1,f); fwrite("WAVEfmt ",1,8,f); uint32_t s16=16; fwrite(&s16,4,1,f);
 fwrite(&one,2,1,f);fwrite(&one,2,1,f);fwrite(&r,4,1,f);fwrite(&br,4,1,f);fwrite(&ba,2,1,f);fwrite(&bits,2,1,f);
 fwrite("data",1,4,f);fwrite(&ds,4,1,f);fwrite(outBuf.data(),2,outBuf.size(),f);fclose(f);
}
