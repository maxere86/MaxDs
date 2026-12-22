#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define VK_USE_PLATFORM_WIN32_KHR
#include "i18n.h"
#include "vulkan_bridge.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// ---- OpenGL: lo justo para importar memoria de Vulkan (GL_EXT_memory_object_win32)
typedef unsigned int GLuint;
typedef int GLint;
typedef unsigned int GLenum;
typedef int GLsizei;
typedef unsigned char GLubyte;
typedef unsigned long long GLuint64;

namespace {
constexpr GLenum kGL_TEXTURE_2D = 0x0DE1, kGL_RGBA8 = 0x8058, kGL_EXTENSIONS = 0x1F03, kGL_NUM_EXTENSIONS = 0x821D,
                 kGL_HANDLE_TYPE_OPAQUE_WIN32_EXT = 0x9587, kGL_DEDICATED_MEMORY_OBJECT_EXT = 0x9581,
                 kGL_DEVICE_UUID_EXT = 0x9597, kGL_NUM_DEVICE_UUIDS_EXT = 0x9596;
}

struct VulkanBridge::Fns {
    // OpenGL
    void (APIENTRY* GetIntegerv)(GLenum, GLint*) = nullptr;
    const GLubyte*(APIENTRY* GetStringi)(GLenum, GLuint) = nullptr;
    void (APIENTRY* GenTextures)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteTextures)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* BindTexture)(GLenum, GLuint) = nullptr;
    void (APIENTRY* Finish)() = nullptr;
    GLenum (APIENTRY* GetError)() = nullptr;
    void (APIENTRY* CreateMemoryObjectsEXT)(GLsizei, GLuint*) = nullptr;
    void (APIENTRY* DeleteMemoryObjectsEXT)(GLsizei, const GLuint*) = nullptr;
    void (APIENTRY* MemoryObjectParameterivEXT)(GLuint, GLenum, const GLint*) = nullptr;
    void (APIENTRY* ImportMemoryWin32HandleEXT)(GLuint, GLuint64, GLenum, void*) = nullptr;
    void (APIENTRY* TexStorageMem2DEXT)(GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLuint, GLuint64) = nullptr;
    void (APIENTRY* GetUnsignedBytei_vEXT)(GLenum, GLuint, GLubyte*) = nullptr;

    // Vulkan
    PFN_vkCreateInstance CreateInstance = nullptr;
    PFN_vkEnumerateInstanceVersion EnumerateInstanceVersion = nullptr;
    PFN_vkDestroyInstance DestroyInstance = nullptr;
    PFN_vkEnumeratePhysicalDevices EnumeratePhysicalDevices = nullptr;
    PFN_vkGetPhysicalDeviceProperties GetPhysicalDeviceProperties = nullptr;
    PFN_vkGetPhysicalDeviceProperties2 GetPhysicalDeviceProperties2 = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties = nullptr;
    PFN_vkGetDeviceProcAddr GetDeviceProcAddr = nullptr;
    PFN_vkDestroyDevice DestroyDevice = nullptr;
    PFN_vkDeviceWaitIdle DeviceWaitIdle = nullptr;
    PFN_vkCreateCommandPool CreateCommandPool = nullptr;
    PFN_vkDestroyCommandPool DestroyCommandPool = nullptr;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers = nullptr;
    PFN_vkFreeCommandBuffers FreeCommandBuffers = nullptr;
    PFN_vkCreateFence CreateFence = nullptr;
    PFN_vkDestroyFence DestroyFence = nullptr;
    PFN_vkWaitForFences WaitForFences = nullptr;
    PFN_vkResetFences ResetFences = nullptr;
    PFN_vkBeginCommandBuffer BeginCommandBuffer = nullptr;
    PFN_vkEndCommandBuffer EndCommandBuffer = nullptr;
    PFN_vkResetCommandBuffer ResetCommandBuffer = nullptr;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier = nullptr;
    PFN_vkCmdBlitImage CmdBlitImage = nullptr;
    PFN_vkCmdClearColorImage CmdClearColorImage = nullptr;
    PFN_vkQueueSubmit QueueSubmit = nullptr;
    PFN_vkCreateImage CreateImage = nullptr;
    PFN_vkDestroyImage DestroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements GetImageMemoryRequirements = nullptr;
    PFN_vkAllocateMemory AllocateMemory = nullptr;
    PFN_vkFreeMemory FreeMemory = nullptr;
    PFN_vkBindImageMemory BindImageMemory = nullptr;
    PFN_vkGetMemoryWin32HandleKHR GetMemoryWin32HandleKHR = nullptr;
};

VulkanBridge::VulkanBridge() : fn_(new Fns) {}
VulkanBridge::~VulkanBridge() {
    shutdown();
    delete fn_;
}

bool VulkanBridge::load_gl(ProcLoader loader, std::string& error) {
    Fns& f = *fn_;
#define GL(name) f.name = reinterpret_cast<decltype(f.name)>(loader("gl" #name));
    GL(GetIntegerv) GL(GetStringi) GL(GenTextures) GL(DeleteTextures) GL(BindTexture) GL(Finish) GL(GetError)
    GL(CreateMemoryObjectsEXT) GL(DeleteMemoryObjectsEXT) GL(MemoryObjectParameterivEXT)
    GL(ImportMemoryWin32HandleEXT) GL(TexStorageMem2DEXT) GL(GetUnsignedBytei_vEXT)
#undef GL
    if (!f.CreateMemoryObjectsEXT || !f.ImportMemoryWin32HandleEXT || !f.TexStorageMem2DEXT || !f.GenTextures) {
        error = I18n::tr("el controlador de OpenGL no puede compartir imágenes con Vulkan (falta GL_EXT_memory_object_win32)");
        return false;
    }
    GLint count = 0;
    if (f.GetUnsignedBytei_vEXT) {
        f.GetIntegerv(kGL_NUM_DEVICE_UUIDS_EXT, &count);
        if (count > 0) {
            f.GetUnsignedBytei_vEXT(kGL_DEVICE_UUID_EXT, 0, gl_uuid_);
            have_gl_uuid_ = true;
        }
    }
    return true;
}

bool VulkanBridge::pick_gpu(std::string& error) {
    Fns& f = *fn_;
    uint32_t n = 0;
    f.EnumeratePhysicalDevices(instance_, &n, nullptr);
    std::vector<VkPhysicalDevice> gpus(n);
    if (n) f.EnumeratePhysicalDevices(instance_, &n, gpus.data());
    if (gpus.empty()) { error = I18n::tr("no hay ninguna GPU con Vulkan"); return false; }
    VkPhysicalDevice fallback = gpus[0];
    for (VkPhysicalDevice g : gpus) {
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
        f.GetPhysicalDeviceProperties2(g, &props);
        if (have_gl_uuid_ && std::memcmp(id.deviceUUID, gl_uuid_, 16) == 0) { gpu_ = g; break; }
        if (props.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) fallback = g;
    }
    if (!gpu_) gpu_ = fallback; // debería ser la misma: OpenGL elige la principal
    VkPhysicalDeviceProperties p{};
    f.GetPhysicalDeviceProperties(gpu_, &p);
    std::printf("Vulkan: %s (%s OpenGL)\n", p.deviceName, have_gl_uuid_ ? "misma GPU que" : "sin comprobar la GPU de");
    return true;
}

bool VulkanBridge::init(const retro_hw_render_context_negotiation_interface_vulkan* neg, ProcLoader gl_loader,
                        std::string& error) {
    shutdown();
    Fns& f = *fn_;
    if (!neg || neg->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN || !neg->create_device) {
        error = "el núcleo no indicó cómo crear el dispositivo Vulkan";
        return false;
    }
    if (!load_gl(gl_loader, error)) return false;

    library_ = LoadLibraryW(L"vulkan-1.dll");
    if (!library_) { error = I18n::tr("Vulkan no está instalado (falta vulkan-1.dll; actualiza el controlador de la tarjeta)"); return false; }
    get_instance_proc_ = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        GetProcAddress(static_cast<HMODULE>(library_), "vkGetInstanceProcAddr"));
    if (!get_instance_proc_) { error = "vulkan-1.dll no es válida"; shutdown(); return false; }

#define VKG(name) f.name = reinterpret_cast<PFN_vk##name>(get_instance_proc_(VK_NULL_HANDLE, "vk" #name));
    VKG(CreateInstance) VKG(EnumerateInstanceVersion)
#undef VKG
    uint32_t loader_version = VK_API_VERSION_1_0;
    if (f.EnumerateInstanceVersion) f.EnumerateInstanceVersion(&loader_version);
    if (loader_version < VK_API_VERSION_1_1) { error = I18n::tr("el controlador solo tiene Vulkan 1.0"); shutdown(); return false; }

    // ---- Instancia (con los datos que da el núcleo)
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    if (neg->get_application_info && neg->get_application_info()) app = *neg->get_application_info();
    if (!app.pApplicationName) app.pApplicationName = "larpDs+";
    app.apiVersion = std::min(std::max(app.apiVersion, uint32_t(VK_API_VERSION_1_1)), loader_version);
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &app;
    VkResult r = f.CreateInstance(&ici, nullptr, &instance_);
    if (r != VK_SUCCESS) { error = "no se pudo crear la instancia de Vulkan (" + std::to_string(r) + ")"; shutdown(); return false; }

#define VKI(name) f.name = reinterpret_cast<PFN_vk##name>(get_instance_proc_(instance_, "vk" #name));
    VKI(DestroyInstance) VKI(EnumeratePhysicalDevices) VKI(GetPhysicalDeviceProperties)
    VKI(GetPhysicalDeviceProperties2) VKI(GetPhysicalDeviceMemoryProperties) VKI(GetDeviceProcAddr)
#undef VKI
    if (!pick_gpu(error)) { shutdown(); return false; }

    // ---- Dispositivo: lo crea el núcleo con las extensiones que necesitamos para compartir memoria
    const char* required[] = {VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME};
    retro_vulkan_context ctx{};
    if (!neg->create_device(&ctx, instance_, gpu_, VK_NULL_HANDLE, get_instance_proc_, required, 2, nullptr, 0,
                            nullptr) || !ctx.device) {
        error = I18n::tr("el núcleo no pudo crear el dispositivo Vulkan");
        shutdown();
        return false;
    }
    device_ = ctx.device;
    queue_ = ctx.queue;
    queue_family_ = ctx.queue_family_index;
    if (ctx.gpu) gpu_ = ctx.gpu;

#define VKD(name) f.name = reinterpret_cast<PFN_vk##name>(f.GetDeviceProcAddr(device_, "vk" #name));
    VKD(DestroyDevice) VKD(DeviceWaitIdle) VKD(CreateCommandPool) VKD(DestroyCommandPool)
    VKD(AllocateCommandBuffers) VKD(FreeCommandBuffers) VKD(CreateFence) VKD(DestroyFence) VKD(WaitForFences)
    VKD(ResetFences) VKD(BeginCommandBuffer) VKD(EndCommandBuffer) VKD(ResetCommandBuffer)
    VKD(CmdPipelineBarrier) VKD(CmdBlitImage) VKD(CmdClearColorImage) VKD(QueueSubmit) VKD(CreateImage) VKD(DestroyImage)
    VKD(GetImageMemoryRequirements) VKD(AllocateMemory) VKD(FreeMemory) VKD(BindImageMemory)
    VKD(GetMemoryWin32HandleKHR)
#undef VKD
    if (!f.GetMemoryWin32HandleKHR) { error = "el dispositivo Vulkan no puede compartir memoria"; shutdown(); return false; }

    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pci.queueFamilyIndex = queue_family_;
    if (f.CreateCommandPool(device_, &pci, nullptr, &pool_) != VK_SUCCESS) {
        error = "no se pudo preparar Vulkan (command pool)";
        shutdown();
        return false;
    }
    for (Shared& s : shared_) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = pool_;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        f.AllocateCommandBuffers(device_, &ai, &s.cmd);
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        f.CreateFence(device_, &fci, nullptr, &s.fence);
    }

    // ---- Interfaz para el núcleo
    iface_ = {};
    iface_.interface_type = RETRO_HW_RENDER_INTERFACE_VULKAN;
    iface_.interface_version = RETRO_HW_RENDER_INTERFACE_VULKAN_VERSION;
    iface_.handle = this;
    iface_.instance = instance_;
    iface_.gpu = gpu_;
    iface_.device = device_;
    iface_.get_device_proc_addr = f.GetDeviceProcAddr;
    iface_.get_instance_proc_addr = get_instance_proc_;
    iface_.queue = queue_;
    iface_.queue_index = queue_family_;
    iface_.set_image = &VulkanBridge::set_image;
    iface_.get_sync_index = &VulkanBridge::get_sync_index;
    iface_.get_sync_index_mask = &VulkanBridge::get_sync_index_mask;
    iface_.set_command_buffers = &VulkanBridge::set_command_buffers;
    iface_.wait_sync_index = &VulkanBridge::wait_sync_index;
    iface_.lock_queue = &VulkanBridge::lock_queue;
    iface_.unlock_queue = &VulkanBridge::unlock_queue;
    iface_.set_signal_semaphore = &VulkanBridge::set_signal_semaphore;
    return true;
}

void VulkanBridge::shutdown() {
    Fns& f = *fn_;
    if (device_) {
        f.DeviceWaitIdle(device_);
        for (Shared& s : shared_) {
            destroy_shared(s);
            if (s.fence) f.DestroyFence(device_, s.fence, nullptr);
            s.fence = VK_NULL_HANDLE;
            s.cmd = VK_NULL_HANDLE;
        }
        if (pool_) f.DestroyCommandPool(device_, pool_, nullptr);
        pool_ = VK_NULL_HANDLE;
        f.DestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (instance_ && f.DestroyInstance) f.DestroyInstance(instance_, nullptr);
    instance_ = VK_NULL_HANDLE;
    gpu_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
    has_image_ = false;
    pending_wait_ = VK_NULL_HANDLE;
    iface_ = {};
    if (library_) FreeLibrary(static_cast<HMODULE>(library_));
    library_ = nullptr;
    get_instance_proc_ = nullptr;
}

bool VulkanBridge::create_shared(Shared& s, unsigned w, unsigned h, std::string& error) {
    Fns& f = *fn_;
    destroy_shared(s);

    VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
    ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &ext};
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM; // = GL_RGBA8
    ii.extent = {w, h, 1};
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (f.CreateImage(device_, &ii, nullptr, &s.image) != VK_SUCCESS) { error = "no se pudo crear la imagen compartida"; return false; }

    VkMemoryRequirements req{};
    f.GetImageMemoryRequirements(device_, s.image, &req);
    VkPhysicalDeviceMemoryProperties mp{};
    f.GetPhysicalDeviceMemoryProperties(gpu_, &mp);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) { type = i; break; }
    if (type == UINT32_MAX) { error = I18n::tr("no hay memoria de vídeo compatible"); destroy_shared(s); return false; }

    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
    dedicated.image = s.image;
    VkExportMemoryAllocateInfo exp{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &dedicated};
    exp.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &exp};
    mai.allocationSize = req.size;
    mai.memoryTypeIndex = type;
    if (f.AllocateMemory(device_, &mai, nullptr, &s.memory) != VK_SUCCESS ||
        f.BindImageMemory(device_, s.image, s.memory, 0) != VK_SUCCESS) {
        error = "no se pudo reservar la memoria compartida";
        destroy_shared(s);
        return false;
    }
    VkMemoryGetWin32HandleInfoKHR hi{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR};
    hi.memory = s.memory;
    hi.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
    HANDLE handle = nullptr;
    if (f.GetMemoryWin32HandleKHR(device_, &hi, &handle) != VK_SUCCESS || !handle) {
        error = "no se pudo compartir la memoria con OpenGL";
        destroy_shared(s);
        return false;
    }

    // ---- Lado OpenGL
    auto gl_check = [&](const char* what) {
        if (!f.GetError) return;
        for (GLenum e; (e = f.GetError()) != 0;) std::fprintf(stderr, "Vulkan: OpenGL 0x%X en %s\n", e, what);
    };
    if (f.GetError) while (f.GetError()) {} // errores viejos de otros
    f.CreateMemoryObjectsEXT(1, &s.gl_memory);
    GLint yes = 1;
    if (f.MemoryObjectParameterivEXT) f.MemoryObjectParameterivEXT(s.gl_memory, kGL_DEDICATED_MEMORY_OBJECT_EXT, &yes);
    gl_check("memory object");
    f.ImportMemoryWin32HandleEXT(s.gl_memory, req.size, kGL_HANDLE_TYPE_OPAQUE_WIN32_EXT, handle);
    gl_check("import");
    CloseHandle(handle); // OpenGL guarda su propia referencia
    f.GenTextures(1, &s.gl_texture);
    f.BindTexture(kGL_TEXTURE_2D, s.gl_texture);
    f.TexStorageMem2DEXT(kGL_TEXTURE_2D, 1, kGL_RGBA8, GLsizei(w), GLsizei(h), s.gl_memory, 0);
    gl_check("tex storage");
    f.BindTexture(kGL_TEXTURE_2D, 0);
    s.w = w;
    s.h = h;
    std::printf("Vulkan: imagen compartida con OpenGL de %ux%u\n", w, h);
    return true;
}

void VulkanBridge::destroy_shared(Shared& s) {
    Fns& f = *fn_;
    if (s.gl_texture) { f.DeleteTextures(1, &s.gl_texture); s.gl_texture = 0; }
    if (s.gl_memory) { f.DeleteMemoryObjectsEXT(1, &s.gl_memory); s.gl_memory = 0; }
    if (device_) {
        if (s.image) f.DestroyImage(device_, s.image, nullptr);
        if (s.memory) f.FreeMemory(device_, s.memory, nullptr);
    }
    s.image = VK_NULL_HANDLE;
    s.memory = VK_NULL_HANDLE;
    s.w = s.h = 0;
}

unsigned VulkanBridge::copy_to_gl(unsigned width, unsigned height, unsigned& tex_w, unsigned& tex_h) {
    if (!device_ || !has_image_ || !image_.create_info.image || width == 0 || height == 0) return 0;
    Fns& f = *fn_;
    Shared& s = shared_[frame_++ & 1];
    f.WaitForFences(device_, 1, &s.fence, VK_TRUE, UINT64_MAX);
    if (s.w < width || s.h < height) {
        f.DeviceWaitIdle(device_);
        if (f.Finish) f.Finish(); // OpenGL no debe estar leyendo la imagen vieja
        std::string error;
        if (!create_shared(s, std::max(width, s.w), std::max(height, s.h), error)) {
            std::fprintf(stderr, "Vulkan: %s\n", error.c_str());
            return 0;
        }
    }

    f.ResetCommandBuffer(s.cmd, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    f.BeginCommandBuffer(s.cmd, &bi);

    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageMemoryBarrier pre[2]{};
    pre[0] = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    pre[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    pre[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    pre[0].oldLayout = image_.image_layout;
    pre[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    pre[0].srcQueueFamilyIndex = pre[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    pre[0].image = image_.create_info.image;
    pre[0].subresourceRange = range;
    pre[1] = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    pre[1].srcAccessMask = 0;
    pre[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    pre[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; // se sobrescribe entera
    pre[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    pre[1].srcQueueFamilyIndex = pre[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    pre[1].image = s.image;
    pre[1].subresourceRange = range;
    f.CmdPipelineBarrier(s.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 2, pre);

    VkImageBlit blit{};
    blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    blit.srcOffsets[1] = {int32_t(width), int32_t(height), 1};
    blit.dstSubresource = blit.srcSubresource;
    blit.dstOffsets[1] = blit.srcOffsets[1];
    f.CmdBlitImage(s.cmd, image_.create_info.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s.image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);

    VkImageMemoryBarrier post[2] = {pre[0], pre[1]};
    post[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    post[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    post[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    post[0].newLayout = image_.image_layout; // se devuelve como nos la dio el núcleo
    post[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    post[1].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
    post[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    post[1].newLayout = VK_IMAGE_LAYOUT_GENERAL; // OpenGL la lee sin conocer el layout
    f.CmdPipelineBarrier(s.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                         nullptr, 2, post);
    f.EndCommandBuffer(s.cmd);

    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    if (pending_wait_) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &pending_wait_;
        si.pWaitDstStageMask = &wait_stage;
    }
    si.commandBufferCount = 1;
    si.pCommandBuffers = &s.cmd;
    f.ResetFences(device_, 1, &s.fence);
    {
        std::lock_guard<std::recursive_mutex> lock(queue_mutex_);
        f.QueueSubmit(queue_, 1, &si, s.fence);
    }
    pending_wait_ = VK_NULL_HANDLE;
    // Esperar a que la copia termine antes de que OpenGL la use (sin semáforos compartidos).
    f.WaitForFences(device_, 1, &s.fence, VK_TRUE, UINT64_MAX);

    tex_w = s.w;
    tex_h = s.h;
    return s.gl_texture;
}

// ---------------------------------------------------------------- Llamadas del núcleo

void VulkanBridge::set_image(void* handle, const retro_vulkan_image* image, uint32_t num_semaphores,
                                        const VkSemaphore* semaphores, uint32_t) {
    auto* self = static_cast<VulkanBridge*>(handle);
    if (!image) { self->has_image_ = false; return; }
    self->image_ = *image;
    self->has_image_ = true;
    self->pending_wait_ = num_semaphores > 0 && semaphores ? semaphores[0] : VK_NULL_HANDLE;
}

uint32_t VulkanBridge::get_sync_index(void*) { return 0; }
uint32_t VulkanBridge::get_sync_index_mask(void*) { return 1; } // un solo fotograma en vuelo
void VulkanBridge::wait_sync_index(void*) {}                     // copy_to_gl ya espera

void VulkanBridge::set_command_buffers(void* handle, uint32_t num, const VkCommandBuffer* cmd) {
    auto* self = static_cast<VulkanBridge*>(handle);
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = num;
    si.pCommandBuffers = cmd;
    std::lock_guard<std::recursive_mutex> lock(self->queue_mutex_);
    self->fn_->QueueSubmit(self->queue_, 1, &si, VK_NULL_HANDLE);
}

void VulkanBridge::lock_queue(void* handle) { static_cast<VulkanBridge*>(handle)->queue_mutex_.lock(); }
void VulkanBridge::unlock_queue(void* handle) { static_cast<VulkanBridge*>(handle)->queue_mutex_.unlock(); }
void VulkanBridge::set_signal_semaphore(void*, VkSemaphore) {}
