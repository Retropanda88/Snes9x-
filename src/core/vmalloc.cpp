#include "vmalloc.h"
#include <stdlib.h>
void* vm_malloc(u32 size) { return malloc(size); }
bool vm_free(void *ptr) { free(ptr); return true; }
