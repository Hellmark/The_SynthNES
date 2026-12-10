#include "Arduino.h"
#include "I2S.h"
#include "MIDIUSB.h"
#include "USB.h"
std::deque<uint8_t> fakeUsbMidi; FakeMidiUSB MidiUSB; FakeUSB USB;
std::deque<uint8_t> fakeMidi; uint32_t fakeMs=0; FakeSerial Serial1; std::vector<int32_t> outBuf;
#include "../../firmware/The_SynthNES/The_SynthNES.ino"
#include <cstdio>
#include <cstring>
// peak of the output between two sample numbers, in 16-bit units
static double peak16(size_t a,size_t b){int64_t m=0; for(size_t i=a;i<b&&i<outBuf.size();i++){int64_t v=llabs((int64_t)outBuf[i]); if(v>m)m=v;} return m/65536.0;}
int main(int argc,char**argv){
 bool volTest=argc>1&&!strcmp(argv[1],"volume");
 setup(); setup1();
 // events: (sample, bytes)
 struct E{int s; std::vector<uint8_t> b;};
 std::vector<E> ev={{0,{0x92,45,100}},{40000,{0x82,45,0}},{48000,{0x93,40,127}},{60000,{0x83,40,0}},{62000,{0x93,60,127}},{74000,{0x83,60,0}},{76000,{0x90,72,100}},{76000,{0x92,48,100}},{76000,{0x93,38,90}}};
 // volume test: one held pulse note (sustain), then CC7 64 on its channel, CC7 0, CC7 127, master volume half, master full
 if(volTest) ev={{0,{0xB0,75,127}},{0,{0x90,69,127}},{20000,{0xB0,7,64}},{40000,{0xB0,7,0}},{60000,{0xB0,7,127}},
                 {80000,{0xF0,0x7F,0x7F,0x04,0x01,0x00,0x40,0xF7}},{100000,{0xF8,0xF0,0x7F,0x00,0x04,0x01,0x7F,0x7F,0xF7}}};
 size_t ei=0;
 int total=volTest?120000:110000;
 for(int n=0;n<total;n++){
   while(ei<ev.size()&&ev[ei].s<=n){for(auto b:ev[ei].b)fakeMidi.push_back(b);ei++;}
   if(n%48==0){fakeMs++; loop();}
   loop1();
 }
 double rms=0; for(auto s:outBuf){double v=s/65536.0; rms+=v*v;}
 printf("samples=%zu peak=%.0f rms=%.0f (16-bit units)\n",outBuf.size(),peak16(0,outBuf.size()),sqrt(rms/outBuf.size()));
 if(volTest) for(int k=0;k<6;k++) printf("  %6d-%6d peak=%.1f\n",k*20000+5000,k*20000+20000,peak16(k*20000+5000,k*20000+20000));
 printf("tri period A2=%d (exp %d) ",periodForPitch(45-69,32),(int)lrint(1789773/(32*110.0))-1);printf("period(C4)=%d expect %d\n",periodForPitch(60-69,16), (int)lrint(1789773/(16*261.6256))-1);
 FILE*f=fopen("out.wav","wb"); uint32_t ds=outBuf.size()*4, r=48000, br=192000; uint16_t one=1,bits=32,ba=4;
 fwrite("RIFF",1,4,f); uint32_t cs=36+ds; fwrite(&cs,4,1,f); fwrite("WAVEfmt ",1,8,f); uint32_t s16=16; fwrite(&s16,4,1,f);
 fwrite(&one,2,1,f);fwrite(&one,2,1,f);fwrite(&r,4,1,f);fwrite(&br,4,1,f);fwrite(&ba,2,1,f);fwrite(&bits,2,1,f);
 fwrite("data",1,4,f);fwrite(&ds,4,1,f);fwrite(outBuf.data(),4,outBuf.size(),f);fclose(f);
}
