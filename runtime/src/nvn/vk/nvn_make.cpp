// Making Vulkan objects: buffers and images with memory of their own, and compute passes (nvn_vk.h). A call that fails
// frees its memory, buffer or image and leaves its handles null.
#include "nvn/vk/nvn_vk.h"

namespace nx::nvn {

using namespace vk;

uint32_t host_memory(uint32_t bits) {
    return memory_type(bits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}

uint32_t device_memory(uint32_t bits) { return memory_type(bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); }

bool make_buffer(uint64_t size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory, uint8_t** mapped,
                 uint32_t (*pick_memory)(uint32_t bits)) {
    VkDevice d = vk_device();
    buffer = VK_NULL_HANDLE, memory = VK_NULL_HANDLE;
    if (mapped) *mapped = nullptr;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size, bi.usage = usage;
    if (p_vkCreateBuffer(d, &bi, nullptr, &buffer) != VK_SUCCESS) return buffer = VK_NULL_HANDLE, false;
    VkMemoryRequirements req{};
    p_vkGetBufferMemoryRequirements(d, buffer, &req);
    VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
    flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    if (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ai.pNext = &flags;
    ai.allocationSize = req.size, ai.memoryTypeIndex = pick_memory(req.memoryTypeBits);
    void* p = nullptr;
    if (p_vkAllocateMemory(d, &ai, nullptr, &memory) != VK_SUCCESS) memory = VK_NULL_HANDLE;
    if (!memory || p_vkBindBufferMemory(d, buffer, memory, 0) != VK_SUCCESS ||
        (mapped && p_vkMapMemory(d, memory, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS)) {
        p_vkDestroyBuffer(d, buffer, nullptr);
        if (memory) p_vkFreeMemory(d, memory, nullptr);
        buffer = VK_NULL_HANDLE, memory = VK_NULL_HANDLE;
        return false;
    }
    if (mapped) *mapped = static_cast<uint8_t*>(p);
    return true;
}

VkImageCreateInfo image_2d(VkFormat format, uint32_t width, uint32_t height, VkImageUsageFlags usage) {
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = format, ci.extent = {width, height, 1};
    ci.mipLevels = 1, ci.arrayLayers = 1, ci.samples = VK_SAMPLE_COUNT_1_BIT, ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    return ci;
}

bool make_image(const VkImageCreateInfo& ci, VkImage& image, VkDeviceMemory& memory) {
    VkDevice d = vk_device();
    memory = VK_NULL_HANDLE;
    if (p_vkCreateImage(d, &ci, nullptr, &image) != VK_SUCCESS) return image = VK_NULL_HANDLE, false;
    VkMemoryRequirements req{};
    p_vkGetImageMemoryRequirements(d, image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size, ai.memoryTypeIndex = device_memory(req.memoryTypeBits);
    if (p_vkAllocateMemory(d, &ai, nullptr, &memory) != VK_SUCCESS) memory = VK_NULL_HANDLE;
    if (!memory || p_vkBindImageMemory(d, image, memory, 0) != VK_SUCCESS) {
        p_vkDestroyImage(d, image, nullptr);
        if (memory) p_vkFreeMemory(d, memory, nullptr);
        image = VK_NULL_HANDLE, memory = VK_NULL_HANDLE;
        return false;
    }
    return true;
}

bool make_image(const VkImageCreateInfo& ci, GpuImage& img, VkImageAspectFlags aspect, VkImageViewType view_type) {
    if (!make_image(ci, img.image, img.memory)) return false;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img.image, vi.viewType = view_type, vi.format = ci.format;
    vi.subresourceRange = {aspect, 0, ci.mipLevels, 0, ci.arrayLayers};
    if (p_vkCreateImageView(vk_device(), &vi, nullptr, &img.view) != VK_SUCCESS) {
        img.view = VK_NULL_HANDLE;
        destroy_image(img);
        return false;
    }
    img.format = ci.format, img.aspect = aspect, img.layers = ci.arrayLayers;
    img.width = ci.extent.width, img.height = ci.extent.height;
    return true;
}

void destroy_image(GpuImage& img) {
    VkDevice d = vk_device();
    if (img.view) p_vkDestroyImageView(d, img.view, nullptr);
    if (img.image) p_vkDestroyImage(d, img.image, nullptr);
    if (img.memory) p_vkFreeMemory(d, img.memory, nullptr);
    img = GpuImage{};
}

VkSampler make_clamp_sampler(VkFilter filter) {
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = si.minFilter = filter;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler s = VK_NULL_HANDLE;
    return p_vkCreateSampler(vk_device(), &si, nullptr, &s) == VK_SUCCESS ? s : VK_NULL_HANDLE;
}

VkShaderModule make_shader_module(std::span<const uint32_t> code) {
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = code.size_bytes(), mi.pCode = code.data();
    VkShaderModule m = VK_NULL_HANDLE;
    return p_vkCreateShaderModule(vk_device(), &mi, nullptr, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

bool make_layouts(std::span<const VkDescriptorSetLayoutBinding> bindings, uint32_t push_bytes, VkDescriptorSetLayout& set,
                  VkPipelineLayout& layout, VkShaderStageFlags push_stage) {
    VkDevice d = vk_device();
    VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dli.bindingCount = uint32_t(bindings.size()), dli.pBindings = bindings.data();
    if (p_vkCreateDescriptorSetLayout(d, &dli, nullptr, &set) != VK_SUCCESS) return set = VK_NULL_HANDLE, false;
    const VkPushConstantRange push{push_stage, 0, push_bytes};
    VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pli.setLayoutCount = 1, pli.pSetLayouts = &set;
    if (push_bytes) pli.pushConstantRangeCount = 1, pli.pPushConstantRanges = &push;
    return p_vkCreatePipelineLayout(d, &pli, nullptr, &layout) == VK_SUCCESS || (layout = VK_NULL_HANDLE, false);
}

VkResult make_compute_pipeline(std::span<const uint32_t> code, VkPipelineLayout layout, VkPipeline& pipeline) {
    VkShaderModule m = make_shader_module(code);
    if (!m) return VK_ERROR_INITIALIZATION_FAILED;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT, ci.stage.module = m, ci.stage.pName = "main";
    ci.layout = layout;
    const VkResult r = p_vkCreateComputePipelines(vk_device(), pipeline_cache(), 1, &ci, nullptr, &pipeline);
    p_vkDestroyShaderModule(vk_device(), m, nullptr);
    if (r != VK_SUCCESS) pipeline = VK_NULL_HANDLE;
    return r;
}

}  // namespace nx::nvn
