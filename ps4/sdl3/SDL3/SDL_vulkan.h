#pragma once
#include "SDL.h"
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

const char *const *SDL_Vulkan_GetInstanceExtensions(Uint32 *count);
bool SDL_Vulkan_CreateSurface(SDL_Window *window, VkInstance instance,
                              const struct VkAllocationCallbacks *allocator,
                              VkSurfaceKHR *surface);

#ifdef __cplusplus
}
#endif
