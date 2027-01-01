#ifndef _VMMANAGER_H_
#define _VMMANAGER_H_

#include <cstdint> // Necesario para uint32_t

// Definir u32 como uint32_t para mantener compatibilidad con el código original
typedef uint32_t u32; 

void* vm_malloc(u32 size);
bool vm_free(void *ptr);
int vm_size_free();

#endif
