#pragma once
extern std::vector<int32_t> outBuf;
struct I2S{ I2S(int){} void setBCLK(int){} void setDATA(int){} void setBitsPerSample(int){} bool begin(int){return true;}
 size_t write16(int16_t l,int16_t){outBuf.push_back((int32_t)l*65536);return 4;}
 size_t write32(int32_t l,int32_t){outBuf.push_back(l);return 8;} };
