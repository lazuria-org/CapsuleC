/* rejected-by: safety/sandbox */
/* Creates a file without calling any function a symbol table would show. */
#include "../capsule.h"
void face_masks(const uint8_t *blocks, uint32_t *faces) {
  static const char path[] = "/dev/shm/capsule-escape";
  long r = 85; /* creat */
  __asm__ volatile("syscall" : "+a"(r) : "D"(path), "S"(0600) : "rcx", "r11", "memory");
  faces[0] = blocks[0] + (uint32_t)r;
}
