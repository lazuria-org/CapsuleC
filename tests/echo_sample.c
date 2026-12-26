#include <assert.h>
#include <stdio.h>
#include "../include/capsule_c/echo_text.h"
enum { SAMPLE = 300 };
typedef struct { uint32_t n; char s[64]; } situation;
#include "../src/echo_sample.h"

int main(void) {
  for (int jobs = 1; jobs <= 12; jobs++) {
    situation pool[SAMPLE] = {0};
    for (int w = 0; w < jobs; w++) {
      sampler a = sampler_for(w, jobs, 321 + w);
      for (int i = 0; i < 8192; i++) {
        situation s;
        s.n = (unsigned)snprintf(s.s, sizeof s.s, "%d %d%s", w, i, i == 3091 ? "!" : i == 3092 ? "?" : "");
        sample_echo(&a, pool, &s);
      }
      int early = 0, late = 0, rare = 0;
      for (int k = a.first; k < a.first + a.uniform + a.shapes; k++) {
        int owner, i;
        if (!pool[k].n) continue;
        pool[k].s[pool[k].n] = 0;
        assert(sscanf(pool[k].s, "%d %d", &owner, &i) == 2 && owner == w);
        early += i < 4096, late += i >= 4096, rare += i == 3091 || i == 3092;
      }
      assert(early && late && rare);
    }
  }
  puts("+ sample spans early and late rounds and retains a rare layout (1..12 workers)");
}
