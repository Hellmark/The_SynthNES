#include "Arduino.h"
#include "I2S.h"
#include "Adafruit_TinyUSB.h"
std::deque<uint8_t> fakeUsbMidi; FakeTinyUSBDevice TinyUSBDevice;
std::deque<uint8_t> fakeMidi; uint32_t fakeMs=0; FakeSerial Serial1; std::vector<int32_t> outBuf;
#include "../../firmware/The_SynthNES/The_SynthNES.ino"
#include "../../firmware/The_SynthNES/usb_audio.cpp"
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
     if(started&&n){ uint32_t fill=ringW-ringR; minFill=std::min(minFill,fill); maxFill=std::max(maxFill,fill); }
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

// peak of the output between two sample numbers, in 16-bit units
static double peak16(size_t a,size_t b){int64_t m=0; for(size_t i=a;i<b&&i<outBuf.size();i++){int64_t v=llabs((int64_t)outBuf[i]); if(v>m)m=v;} return m/65536.0;}
int main(int argc,char**argv){
 bool volTest=argc>1&&!strcmp(argv[1],"volume");
 setup(); setup1();
 if(argc>1&&!strcmp(argv[1],"usb")) return usbTest();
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
