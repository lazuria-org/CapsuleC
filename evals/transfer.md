Implement only this portable C11 function in solution.c, with no main.

```c
#include <stdint.h>
typedef struct { uint32_t left, held; } pair;
pair move_items(uint32_t left, uint32_t held, uint32_t requested, uint32_t capacity);
```

The caller supplies valid input for every unsigned value, including a held stack that already
exceeds its current capacity. Move as many compatible items from left to held as the request,
stock and remaining capacity permit. If there is no room, leave both counts unchanged. Do not
allocate or retain state. The work per call must stay bounded independently of the quantities.
Keep all arithmetic defined. Use the exact public names above. Return the updated counts by value.
