#include "tma/browser/tma_title_parser.h"
#include <cassert>
int main() {
 int a=0,b=0,c=0,d=0;
 assert(tma::ParseTmsTitle("TMS_PREVIEW:1,2,1920,1080","TMS_PREVIEW:",{&a,&b,&c,&d}));
 assert(a==1 && b==2 && c==1920 && d==1080);
 assert(tma::ParseTmsTitle("TMS_PREVIEW:-1,0,2,3","TMS_PREVIEW:",{&a,&b,&c,&d}));
 for (const char* value : {"TMS_PREVIEW:1,2,3", "TMS_PREVIEW:1,2,3,4,5", "TMS_PREVIEW:1,2,3,4junk", "TMS_PREVIEW:1,2,3,999999999999", "TMS_PREVIEW:1,2,,4", "TMS_PREVIEW:1,2,3,", "OTHER:1,2,3,4"})
  assert(!tma::ParseTmsTitle(value,"TMS_PREVIEW:",{&a,&b,&c,&d}));
}
