#include "Arduino.h"
#include "I2S.h"
#include "Adafruit_TinyUSB.h"
#include "BluetoothAudio.h"
std::deque<uint8_t> fakeUsbMidi; FakeTinyUSBDevice TinyUSBDevice;
std::vector<std::array<uint8_t,6>> fakeLinkKeys; int fakeBootselReads=0; FakeBootsel BOOTSEL; A2DPSource *fakeA2dp=nullptr;
std::deque<uint8_t> fakeMidi; uint32_t fakeMs=0; FakeSerial Serial1; std::vector<int32_t> outBuf;
#include "../../firmware/The_SynthNES/The_SynthNES.ino"
#include "../../firmware/The_SynthNES/usb_audio.cpp"
#include "../../firmware/The_SynthNES/resample.h"
#include "../../firmware/The_SynthNES/ble_midi_packet.h"
#include <cstdio>
#include <cstring>
#include <algorithm>

// ---- USB stand-ins: the one packet queued on the audio endpoint, and the control replies
static std::vector<uint8_t> usbPending; static bool usbBusy=false; static int usbIsoAllocs=0, usbActivates=0, usbBusyXfers=0;
bool usbd_edpt_iso_alloc(uint8_t,uint8_t,uint16_t){usbIsoAllocs++;return true;}
bool usbd_edpt_iso_activate(uint8_t,tusb_desc_endpoint_t const*){usbActivates++;usbBusy=false;return true;}
bool usbd_edpt_xfer(uint8_t,uint8_t,uint8_t*b,uint16_t n,bool){if(usbBusy){usbBusyXfers++;return false;} usbPending.assign(b,b+n);usbBusy=true;return true;}
static std::vector<uint8_t> ctlData; static bool ctlStatus=false;
bool tud_control_status(uint8_t,tusb_control_request_t const*){ctlStatus=true;return true;}
bool tud_control_xfer(uint8_t,tusb_control_request_t const*r,void*b,uint16_t n){ctlData.assign((uint8_t*)b,(uint8_t*)b+std::min<uint16_t>(n,r->wLength));return true;}

static int fails=0;
static void check(bool ok,const char*what){printf("  %s %s\n",ok?"ok  ":"FAIL",what); if(!ok)fails++;}

// ---- BLE MIDI stand-ins: the test writes packets as a host would, and says when it disconnects
static BleMidiIn fakeBle; static bool fakeBleLost=false;
void bleMidiBegin(){}
int  bleMidiRead(){return fakeBle.read();}
bool bleMidiLost(){bool l=fakeBleLost; fakeBleLost=false; return l;}

static void setAltReq(usbd_class_driver_t const*drv,uint8_t alt){
 tusb_control_request_t rq{}; rq.bmRequestType_bit.type=TUSB_REQ_TYPE_STANDARD; rq.bmRequestType_bit.recipient=TUSB_REQ_RCPT_INTERFACE;
 rq.bRequest=TUSB_REQ_SET_INTERFACE; rq.wValue=alt; rq.wIndex=acItf+1; ctlStatus=false; drv->control_xfer_cb(0,CONTROL_STAGE_SETUP,&rq);
}

// Stream for `seconds` with the computer's clock `ppm` off from the synth's. Core 1 delivers samples in
// bursts of 64 (one I2S DMA buffer), each up to half a millisecond late. Every sample is a counter, so
// the received stream must count up without a gap.
static void streamRun(usbd_class_driver_t const*drv,double ppm,double seconds){
 static uint32_t counter=0;
 setAltReq(drv,1);
 const double burst=64/48000.0, frame=0.001*(1+ppm*1e-6);
 double tb=0,tf=frame; uint32_t seed=12345; int sizes[3]={0,0,0}, other=0, silentAfterStart=0, gaps=0, packets=0;
 bool started=false; uint32_t last=0; uint32_t minFill=~0u,maxFill=0;
 while(tf<seconds){
   seed=seed*1103515245+12345; double late=((seed>>16)&1023)/1023.0*0.0005;
   if(tb+late<tf){ for(int i=0;i<64;i++){usbAudioPush((int32_t)((counter&0xFFFFFF)<<8)); counter++;} tb+=burst; continue; }
   if(usbBusy){
     std::vector<uint8_t> p=usbPending; usbBusy=false; packets++;
     size_t n=p.size()/3; bool silent=std::all_of(p.begin(),p.end(),[](uint8_t b){return b==0;});
     if(started&&n){ uint32_t fill=ring.fill(); minFill=std::min(minFill,fill); maxFill=std::max(maxFill,fill); }
     if(n>=47&&n<=49) sizes[n-47]++; else other++;
     if(!silent){
       for(size_t i=0;i<n;i++){ uint32_t v=p[3*i]|p[3*i+1]<<8|p[3*i+2]<<16; if(started&&v!=((last+1)&0xFFFFFF))gaps++; last=v; started=true; }
     } else if(started) silentAfterStart++;
     drv->xfer_cb(0,epIn,XFER_RESULT_SUCCESS,(uint32_t)p.size());
   }
   tf+=frame;
 }
 printf("  clock %+5.0f ppm: %d packets (47/48/49 samples: %d/%d/%d, other %d), gaps %d, dropouts %d, buffer %u-%u samples\n",
        ppm,packets,sizes[0],sizes[1],sizes[2],other,gaps,silentAfterStart,minFill,maxFill);
 check(gaps==0&&silentAfterStart==0&&other==0,"  stream is continuous, no dropouts, packet sizes 47-49");
 setAltReq(drv,0);
}

static int usbTest(){
 printf("USB audio:\n");
 check(TinyUSBDevice.blocks.size()==2,"audio and MIDI both fit in the configuration");
 printf("  configuration %zu bytes\n",TinyUSBDevice.cfg.size());
 auto &bk=TinyUSBDevice.blocks[0]; const uint8_t*d=&TinyUSBDevice.cfg[bk.off];
 const uint8_t types[]={0x0B,4,0x24,0x24,0x24,4,4,0x24,0x24,5,0x25}; size_t sum=0; int k=0; bool typesOk=true;
 for(const uint8_t*p=d;p<d+bk.len&&p[0];p+=p[0],k++){ if(k>=11||p[1]!=types[k])typesOk=false; sum+=p[0]; }
 check(sum==bk.len&&k==11&&typesOk,"audio descriptor: 11 descriptors in the right order");
 uint8_t cnt; auto drv=usbd_app_driver_get_cb(&cnt);
 uint16_t took=drv->open(0,(tusb_desc_interface_t const*)(d+8),(uint16_t)(TinyUSBDevice.cfg.size()-bk.off-8));
 check(took==bk.len-8&&usbIsoAllocs==1,"driver claims the audio interfaces and allocates the endpoint");
 uint8_t midiItf[9]={9,4,(uint8_t)(acItf+2),0,0,1,1,0,0};
 check(drv->open(0,(tusb_desc_interface_t const*)midiItf,9)==0,"driver leaves the MIDI port's audio control interface alone");
 setAltReq(drv,1);
 check(ctlStatus&&usbActivates==1&&usbBusy,"recording starts: endpoint on, first packet queued");
 tusb_control_request_t rq{}; rq.bmRequestType_bit.type=TUSB_REQ_TYPE_STANDARD; rq.bmRequestType_bit.recipient=TUSB_REQ_RCPT_INTERFACE;
 rq.bRequest=TUSB_REQ_GET_INTERFACE; rq.wIndex=acItf+1; rq.wLength=1; drv->control_xfer_cb(0,CONTROL_STAGE_SETUP,&rq);
 check(ctlData.size()==1&&ctlData[0]==1,"host reads back alternate setting 1");
 tusb_control_request_t fr{}; fr.bmRequestType_bit.type=TUSB_REQ_TYPE_CLASS; fr.bmRequestType_bit.recipient=TUSB_REQ_RCPT_ENDPOINT;
 fr.bRequest=0x81; fr.wValue=0x0100; fr.wIndex=epIn; fr.wLength=3; drv->control_xfer_cb(0,CONTROL_STAGE_SETUP,&fr);
 check(ctlData.size()==3&&ctlData[0]==0x80&&ctlData[1]==0xBB&&ctlData[2]==0,"sample rate reads back as 48000");
 setAltReq(drv,0);
 check(ctlStatus&&!streaming,"recording stops");
 usbBusy=false;
 for(double ppm:{-300.0,0.0,300.0}) streamRun(drv,ppm,20.0);
 check(usbBusyXfers==0,"never queues a packet on a busy endpoint");
 printf(fails?"FAILED: %d\n":"all passed\n",fails);
 return fails?1:0;
}

// ---- resampler: pure tones across the band; level, and everything that isn't the tone
static Resampler48to441 testRs;
static int resampleTest(){
 printf("48 -> 44.1 kHz resampler:\n");
 testRs.begin();
 for(double f: {100.,1000.,5000.,10000.,15000.,18000.,19000.,20000.,21000.,22000.}){
   testRs.reset(); std::vector<double> y; long n=0;
   while(y.size()<44100){ while(testRs.needed()>0){ testRs.put((float)(0.5*sin(2*M_PI*f*n/48000.0))); n++; } y.push_back(testRs.get()); }
   double ss=0,sc=0,cc=0,ys=0,yc=0; size_t a=4410;     // least-squares fit of the tone over the last 0.9 s
   for(size_t i=a;i<y.size();i++){double t=2*M_PI*f*i/44100.0,sn=sin(t),cs=cos(t); ss+=sn*sn; cc+=cs*cs; sc+=sn*cs; ys+=y[i]*sn; yc+=y[i]*cs;}
   double det=ss*cc-sc*sc, A=(ys*cc-yc*sc)/det, B=(yc*ss-ys*sc)/det, amp=hypot(A,B), res=0;
   for(size_t i=a;i<y.size();i++){double t=2*M_PI*f*i/44100.0, e=y[i]-A*sin(t)-B*cos(t); res+=e*e;}
   double level=20*log10(amp/0.5), clean=10*log10((amp*amp/2)/(res/(y.size()-a)));
   printf("  %6.0f Hz: level %+6.2f dB, everything else %5.1f dB below the tone\n",f,level,clean);
   if(f<=19000&&fabs(level)>0.1){printf("  FAIL passband\n");fails++;}
   if(f<=20000&&clean<80){printf("  FAIL images\n");fails++;}
 }
 printf(fails?"FAILED: %d\n":"all passed\n",fails);
 return fails?1:0;
}

// ---- Bluetooth: reconnect at power-on, the stream the headphones get, clock drift, pairing
static double btPullAcc=0;
static int64_t btK0=-1;
static bool btMark=false;
static void btRun(double ms,double ppm){
 A2DPSource &bt=*fakeA2dp;
 for(int i=0;i<(int)ms;i++){
   fakeMs++; loop();
   if(btMark){btK0=(int64_t)outBuf.size();btMark=false;}   // the first sample core 1 pushes after loop() saw the link
   for(int k=0;k<48;k++) loop1();
   if(bt.linked){ btPullAcc+=44.1*(1+ppm*1e-6); size_t n=(size_t)btPullAcc; btPullAcc-=n; bt.pull(n); }
 }
}
static int btTest(){
 printf("Bluetooth audio:\n");
 A2DPSource &bt=*fakeA2dp;
 for(uint8_t b: {0xB0,75,127,0x90,60,100,0x90,67,100,0x92,48,100}) fakeMidi.push_back(b);   // a held chord
 fakeLinkKeys.push_back({{1,2,3,4,5,6}});                                                   // paired before power-on
 btRun(2900,0); check(bt.connectsTo==0,"no reconnect before 3 s");
 btRun(200,0);  check(bt.connectsTo==1&&bt.lastConnectAddr==std::array<uint8_t,6>{{1,2,3,4,5,6}},"reconnects to the paired headphones at 3 s");
 bt.linked=true; btMark=true; bt.received.clear(); bt.underflows=0;
 btRun(20000,0);
 // what the headphones should get: 512 frames of silence, then the DAC's samples resampled
 static Resampler48to441 ref; ref.begin(); std::vector<int16_t> exp(512,0);
 for(size_t i=(size_t)btK0;i<outBuf.size();){
   while(ref.needed()>0&&i<outBuf.size()) ref.put(outBuf[i++]*(1.0f/2147483648.0f));
   if(ref.needed()>0) break;
   float y=ref.get()*32767.0f; exp.push_back((int16_t)(y>=32767.0f?32767:y<=-32768.0f?-32768:lrintf(y)));
 }
 size_t same=0; while(same<bt.received.size()&&same<exp.size()&&bt.received[same]==exp[same]) same++;
 int16_t pk=0; for(auto v:bt.received) pk=std::max<int16_t>(pk,(int16_t)abs(v));
 printf("  20 s: headphones took %zu frames (%.1f s), first %zu match the DAC resampled, peak %d, underflows %d\n",
        bt.received.size(),bt.received.size()/44100.0,same,pk,bt.underflows);
 check(same==bt.received.size()&&same>44100*19&&pk>1000,"  the headphones get exactly the DAC's sound, resampled (so nothing repeated or lost)");
 check(bt.underflows==0,"  no underflows");
 bt.linked=false; btRun(1000,0);
 check(bt.connectsTo==2,"link lost: tries to reconnect");
 for(double ppm:{300.0,-300.0}){
   bt.linked=true; bt.received.clear(); bt.underflows=0; btRun(60000,ppm);
   printf("  headphones' clock %+4.0f ppm, 60 s: took %zu frames, underflows %d, buffer now %zu frames\n",
          ppm,bt.received.size(),bt.underflows,bt.frames());
   check(bt.underflows==0,"  no underflows");
   bt.linked=false; btRun(100,0);
 }
 bt.linked=true; btRun(100,0);
 bool held=ctl[0].gate||ctl[1].gate;
 fakeBootselReads=3; btRun(100,0);
 bool anyGate=false; for(int v=0;v<NUM_VOICES;v++) anyGate|=ctl[v].gate;
 check(bt.pairScans==1&&fakeLinkKeys.size()==1&&fakeLinkKeys[0]==bt.pairWith,"BOOTSEL pairs with new headphones and forgets the old ones");
 check(held&&!anyGate,"after pairing, held notes are stopped");
 printf(fails?"FAILED: %d\n":"all passed\n",fails);
 return fails?1:0;
}

// the MIDI bytes one packet decodes to
static std::vector<uint8_t> bleDecode(BleMidiIn&in,std::vector<uint8_t> p){
 in.packet(p.data(),(uint16_t)p.size()); std::vector<uint8_t> o; int b; while((b=in.read())>=0) o.push_back((uint8_t)b); return o;
}
static void blePacket(std::vector<uint8_t> p){fakeBle.packet(p.data(),(uint16_t)p.size()); fakeMs++; loop();}
static bool pulsePlays(uint8_t note){return (ctl[V_PULSE1].gate&&ctl[V_PULSE1].note==note)||(ctl[V_PULSE2].gate&&ctl[V_PULSE2].note==note);}
static int bleTest(){
 printf("BLE MIDI packets:\n");
 static BleMidiIn in;
 typedef std::vector<uint8_t> V;
 check(bleDecode(in,{0x80,0x80,0x90,60,100})==V({0x90,60,100}),"header, timestamp, note on");
 check(bleDecode(in,{0x80,0x81,0x90,64,100,67,100,0x82,0x92,48,90})==V({0x90,64,100,67,100,0x92,48,90}),"several messages, running status without a timestamp");
 check(bleDecode(in,{0x80,0x83,62,100})==V({62,100}),"running status after a timestamp");
 check(bleDecode(in,{0x80,0x80,0x80,60,0})==V({0x80,60,0}),"a note-off status straight after a timestamp of the same value");
 check(bleDecode(in,{0x80,0x80,0xF0,0x7F,0x7F,0x81,0xF8,0x04,0x01})==V({0xF0,0x7F,0x7F,0xF8,0x04,0x01}),"sysex with a clock byte inside it");
 check(bleDecode(in,{0x80,0x00,0x20,0x85,0xF7})==V({0x00,0x20,0xF7}),"sysex carried on in the next packet, ended after a timestamp");
 check(bleDecode(in,{0x00,0x80,0x90,1,2}).empty()&&bleDecode(in,{0xC0,0x80,0x90,1,2}).empty()&&bleDecode(in,{0x80}).empty(),"not BLE MIDI: ignored");
 int taken=0; for(int k=0;k<400;k++){uint8_t p[5]={0x80,0x80,0x90,(uint8_t)(k&127),100}; uint32_t w0=in.w; in.packet(p,5); if(in.w!=w0) taken++;}
 std::vector<uint8_t> all; int b; while((b=in.read())>=0) all.push_back((uint8_t)b);
 bool whole=all.size()==(size_t)taken*3; for(size_t i=0;whole&&i<all.size();i+=3) whole=all[i]==0x90&&all[i+1]==((i/3)&127)&&all[i+2]==100;
 printf("  400 packets unread: took %d (%zu bytes)\n",taken,all.size());
 check(taken>300&&taken<400&&whole,"  a full ring drops whole packets, never part of one");
 printf("BLE MIDI through loop():\n");
 blePacket({0x80,0x80,0x90,60,100}); check(pulsePlays(60),"note on plays");
 blePacket({0x80,0x80,0xF0,0x7F,0x7F,0x81,0xF8,0x04,0x01}); blePacket({0x80,0x00,0x20,0x85,0xF7});
 check(masterVolume==(0x20<<7),"master volume sysex split over two packets");
 masterVolume=16383;
 fakeMidi.push_back(0x92); fakeMidi.push_back(48); fakeMidi.push_back(100); fakeMs++; loop();
 blePacket({0x80,0x80,0x90,64,100});
 fakeMidi.push_back(50); fakeMidi.push_back(100); fakeMs++; loop();
 check(ctl[V_TRI].gate&&ctl[V_TRI].note==50&&pulsePlays(64),"the jack's running status isn't changed by BLE (separate parsers)");
 blePacket({0x80,0x80,0x90,67}); fakeBleLost=true; fakeMs++; loop();
 blePacket({0x80,0x80,100});
 bool anyGate=false; for(int v=0;v<NUM_VOICES;v++) anyGate|=ctl[v].gate;
 check(!anyGate,"host disconnects: notes stop, and its half-sent message is forgotten");
 printf(fails?"FAILED: %d\n":"all passed\n",fails);
 return fails?1:0;
}

// peak of the output between two sample numbers, in 16-bit units
static double peak16(size_t a,size_t b){int64_t m=0; for(size_t i=a;i<b&&i<outBuf.size();i++){int64_t v=llabs((int64_t)outBuf[i]); if(v>m)m=v;} return m/65536.0;}
int main(int argc,char**argv){
 bool volTest=argc>1&&!strcmp(argv[1],"volume");
 setup(); setup1();
 if(argc>1&&!strcmp(argv[1],"usb")) return usbTest();
 if(argc>1&&!strcmp(argv[1],"resample")) return resampleTest();
 if(argc>1&&!strcmp(argv[1],"bt")) return btTest();
 if(argc>1&&!strcmp(argv[1],"ble")) return bleTest();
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
