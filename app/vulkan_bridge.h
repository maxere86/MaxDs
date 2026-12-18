// Puente Vulkan -> OpenGL para núcleos que dibujan con Vulkan (Azahar).
//
// El programa crea la instancia de Vulkan y deja que el núcleo cree el dispositivo (en la
// misma GPU que nuestro contexto OpenGL). Cada fotograma, la imagen que entrega el núcleo se
// copia en la GPU a una imagen compartida con OpenGL (memoria externa de Windows), así que
// todo lo demás (filtros, capturas, pantallas separadas) sigue funcionando igual.
#pragma once

#include <mutex>
#include <string>

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include "libretro.h"
#include "libretro_vulkan.h"

class VulkanBridge {
public:
    using ProcLoader = void* (*)(const char*);

    VulkanBridge();
    ~VulkanBridge();

    // Con el contexto OpenGL activo. `negotiation` es lo que pasó el núcleo (puede ser null).
    bool init(const retro_hw_render_context_negotiation_interface_vulkan* negotiation, ProcLoader gl_loader,
              std::string& error);
    void shutdown();
    bool active() const { return device_ != VK_NULL_HANDLE; }
    const retro_hw_render_interface_vulkan* iface() const { return &iface_; }

    // Tras un fotograma del núcleo: copia su imagen a una textura OpenGL. Devuelve la textura
    // (0 si aún no hay imagen) y su tamaño real en `tex_w`/`tex_h`.
    unsigned copy_to_gl(unsigned width, unsigned height, unsigned& tex_w, unsigned& tex_h);

private:
    struct Shared {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        unsigned gl_memory = 0, gl_texture = 0;
        unsigned w = 0, h = 0;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
    };

    bool load_gl(ProcLoader loader, std::string& error);
    bool pick_gpu(std::string& error);
    bool create_shared(Shared& s, unsigned w, unsigned h, std::string& error);
    void destroy_shared(Shared& s);

    // Funciones que llama el núcleo (handle = this)
    static void set_image(void* handle, const retro_vulkan_image* image, uint32_t num_semaphores,
                                     const VkSemaphore* semaphores, uint32_t src_queue_family);
    static uint32_t get_sync_index(void* handle);
    static uint32_t get_sync_index_mask(void* handle);
    static void set_command_buffers(void* handle, uint32_t num, const VkCommandBuffer* cmd);
    static void wait_sync_index(void* handle);
    static void lock_queue(void* handle);
    static void unlock_queue(void* handle);
    static void set_signal_semaphore(void* handle, VkSemaphore semaphore);

    void* library_ = nullptr;
    PFN_vkGetInstanceProcAddr get_instance_proc_ = nullptr;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkPhysicalDevice gpu_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue queue_ = VK_NULL_HANDLE;
    uint32_t queue_family_ = 0;
    VkCommandPool pool_ = VK_NULL_HANDLE;
    retro_hw_render_interface_vulkan iface_{};
    std::recursive_mutex queue_mutex_;

    // Última imagen del núcleo
    bool has_image_ = false;
    retro_vulkan_image image_{};
    VkSemaphore pending_wait_ = VK_NULL_HANDLE; // el núcleo pidió esperar este semáforo

    Shared shared_[2];
    unsigned frame_ = 0;
    unsigned char gl_uuid_[16] = {};
    bool have_gl_uuid_ = false;

    struct Fns;
    Fns* fn_ = nullptr;
};
