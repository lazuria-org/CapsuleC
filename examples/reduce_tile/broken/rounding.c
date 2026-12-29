/* rejected-by: tasks/parallel */
#include "capsule.h"
void reduce_tile(const unsigned char *a, unsigned char *o, unsigned char *s) {
  (void)s;
  o[0] = (unsigned char)((a[0]+a[1]+a[4]+a[5]) >> 2);
  o[1] = (unsigned char)((a[2]+a[3]+a[6]+a[7]+2) >> 2);
  o[2] = (unsigned char)((a[8]+a[9]+a[12]+a[13]+2) >> 2);
  o[3] = (unsigned char)((a[10]+a[11]+a[14]+a[15]+2) >> 2);
}
