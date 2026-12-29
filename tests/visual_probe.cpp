#include "appbridge/visual_probe.h"
#include <cstdlib>
#include <cstdio>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"FAIL %s\n",#x);abort();}}while(0)
int main(){
 using namespace appbridge;
 for(unsigned i=1;i<=64;++i){
  auto cells=visual_cells(i);
  CHECK(decode_visual(cells)==i);
  for(unsigned j=1;j<15;++j){auto bad=cells;bad[j]=bad[j]==White?Black:White;CHECK(!decode_visual(bad));}
  auto bad=cells;bad[0]=Black;CHECK(!decode_visual(bad));
 }
 CHECK(!decode_visual(visual_cells(0)));
 CHECK(!decode_visual(visual_cells(65)));
}
