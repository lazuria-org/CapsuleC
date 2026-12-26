/* Move at most request items from stock to a compatible stack. All three inputs are in 0..64. */
#ifndef STORAGE_TRANSFER_H
#define STORAGE_TRANSFER_H
#include "../allowance/capsule.h"
typedef struct { unsigned stock, held; } stacks;
stacks transfer(unsigned stock, unsigned held, unsigned request);
#endif
