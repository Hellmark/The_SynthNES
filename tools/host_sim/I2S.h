#pragma once
extern std::vector<int16_t> outBuf;
struct I2S{ I2S(int){} void setBCLK(int){} void setDATA(int){} void setBitsPerSample(int){} bool begin(int){return true;}
 size_t write16(int16_t l,int16_t){outBuf.push_back(l);return 4;} };
