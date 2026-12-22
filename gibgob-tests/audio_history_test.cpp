#include "AudioProfile.h"
#include <cassert>
#include <cstdio>
using namespace audioprof;
int main(){
 init(600);
 const auto limit=blockCycles();
 for(int i=0;i<172*9+17;++i){
   blockStart();
   if(i%172==0)countShed(0);
   if(i==0)countShed(1);
   if(i==172*9+16)countShed(2);
   blockEnd(i%172==0?limit*104/100+1:limit*82/100);
 }
 enable(true);
 auto h=beforeHelp();
 assert(h.blocks==705 && h.skipped[0]==5 && h.skipped[1]==0 && h.skipped[2]==1 && h.late==5 && h.peak==104);
 for(int i=0;i<172;i++){blockStart();addCycles(kSynths, limit/2);if(i==150)countShed(1);blockEnd(limit+(i==5));}
 refresh();
 assert(shown().late==1 && shown().shed==1 && shown().peak[kSynths]==50);
 assert(beforeHelp().blocks==705);
 enable(false);
 blockStart();blockEnd(limit);
 enable(true);
 assert(beforeHelp().blocks==1 && !beforeHelp().late && !beforeHelp().skipped[0]);
 puts("History, live, reset and strict deadline passed");
}
