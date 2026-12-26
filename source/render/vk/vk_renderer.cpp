/*
    iFap Image Viewer Example for MANGO
    Copyright 2013-2026 Twilight 3D Finland Oy. All rights reserved.
*/
#include "vk_renderer.hpp"
#include "assets.hpp"
#include "theme.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <vector>

#include <mango/filesystem/file.hpp>
#include <mango/vulkan/vulkan.hpp>
#include <mango/vulkan/compiler.hpp>
#include <mango/vulkan/allocator.hpp>
#include <mango/vulkan/render_target.hpp>

namespace ifap
{
    using namespace mango;
    using namespace mango::vulkan;

    namespace
    {
        struct ProcessingPushConstants
        {
            float transform[4];
            float texScale[2];
            int filterMode;
            int flags;
            float checkerSize;
            float opacity;
            float gain;
            float sharpen;
            float ceiling;
            float accent[3];
            float tile[4];
            float viewport[2];
            float headroom;

            bool operator==(const ProcessingPushConstants&) const = default;
        };

        struct SolidPushConstants
        {
            float transform[4];
            float color[4];
        };

        static_assert(offsetof(ProcessingPushConstants, texScale) == 16);
        static_assert(offsetof(ProcessingPushConstants, tile) == 64);
        static_assert(offsetof(ProcessingPushConstants, headroom) == 88);

        constexpr VkFormat kProcessingFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

        VkPipelineColorBlendAttachmentState makeBlendAttachment(bool blend)
        {
            VkPipelineColorBlendAttachmentState state =
            {
                .blendEnable = blend ? VK_TRUE : VK_FALSE,
                .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
                .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .colorBlendOp = VK_BLEND_OP_ADD,
                .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
                .alphaBlendOp = VK_BLEND_OP_ADD,
                .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
            };

            return state;
        }

        VkPipelineColorBlendAttachmentState makePremultipliedBlendAttachment(bool blend)
        {
            VkPipelineColorBlendAttachmentState state =
            {
                .blendEnable = blend ? VK_TRUE : VK_FALSE,
                .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .colorBlendOp = VK_BLEND_OP_ADD,
                .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
                .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .alphaBlendOp = VK_BLEND_OP_ADD,
                .colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
            };

            return state;
        }

        VkPipeline createGraphicsPipeline(VkDevice device, VkFormat colorFormat, VkPipelineLayout layout,
                                          VkShaderModule vertexShader, VkShaderModule fragmentShader,
                                          bool blend, bool premultiplied = false)
        {
            VkPipelineShaderStageCreateInfo stages[] =
            {
                {
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_VERTEX_BIT,
                    .module = vertexShader,
                    .pName = "main",
                },
                {
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                    .module = fragmentShader,
                    .pName = "main",
                },
            };

            VkVertexInputBindingDescription binding =
            {
                .binding = 0,
                .stride = sizeof(float) * 2,
                .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
            };

            VkVertexInputAttributeDescription attribute =
            {
                .location = 0,
                .binding = 0,
                .format = VK_FORMAT_R32G32_SFLOAT,
                .offset = 0,
            };

            VkPipelineVertexInputStateCreateInfo vertexInput =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .vertexBindingDescriptionCount = 1,
                .pVertexBindingDescriptions = &binding,
                .vertexAttributeDescriptionCount = 1,
                .pVertexAttributeDescriptions = &attribute,
            };

            VkPipelineInputAssemblyStateCreateInfo inputAssembly =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
            };

            // Viewport and scissor are dynamic so a window resize never triggers a
            // pipeline rebuild; the live extent is set per command buffer instead.
            VkPipelineViewportStateCreateInfo viewportState =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                .viewportCount = 1,
                .scissorCount = 1,
            };

            VkDynamicState dynamicStates[] =
            {
                VK_DYNAMIC_STATE_VIEWPORT,
                VK_DYNAMIC_STATE_SCISSOR,
            };

            VkPipelineDynamicStateCreateInfo dynamicState =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .dynamicStateCount = 2,
                .pDynamicStates = dynamicStates,
            };

            VkPipelineRasterizationStateCreateInfo rasterizer =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                .polygonMode = VK_POLYGON_MODE_FILL,
                .cullMode = VK_CULL_MODE_NONE,
                .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
                .lineWidth = 1.0f,
            };

            VkPipelineMultisampleStateCreateInfo multisampling =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
            };

            VkPipelineColorBlendAttachmentState blendAttachment = premultiplied
                ? makePremultipliedBlendAttachment(blend)
                : makeBlendAttachment(blend);

            VkPipelineColorBlendStateCreateInfo colorBlending =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .attachmentCount = 1,
                .pAttachments = &blendAttachment,
            };

            VkPipelineRenderingCreateInfo renderingCreateInfo =
            {
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                .colorAttachmentCount = 1,
                .pColorAttachmentFormats = &colorFormat,
            };

            VkGraphicsPipelineCreateInfo pipelineInfo =
            {
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &renderingCreateInfo,
                .stageCount = 2,
                .pStages = stages,
                .pVertexInputState = &vertexInput,
                .pInputAssemblyState = &inputAssembly,
                .pViewportState = &viewportState,
                .pRasterizationState = &rasterizer,
                .pMultisampleState = &multisampling,
                .pColorBlendState = &colorBlending,
                .pDynamicState = &dynamicState,
                .layout = layout,
            };

            VkPipeline pipeline = VK_NULL_HANDLE;
            vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline);
            return pipeline;
        }

        void pixelRectToTransform(int x, int y, int w, int h, int win_w, int win_h, float out[4])
        {
            const float sx = float(w) / float(std::max(win_w, 1));
            const float sy = float(h) / float(std::max(win_h, 1));
            const float cx = 2.0f * (float(x) + float(w) * 0.5f) / float(std::max(win_w, 1)) - 1.0f;
            const float cy = 1.0f - 2.0f * (float(y) + float(h) * 0.5f) / float(std::max(win_h, 1));
            out[0] = cx / sx;
            out[1] = cy / sy;
            out[2] = sx;
            out[3] = sy;
        }

    } // namespace

    struct VKRenderer::Impl
    {
        VulkanWindow& m_window;

        VkPhysicalDevice m_physicalDevice = VK_NULL_HANDLE;
        VkDevice m_device = VK_NULL_HANDLE;
        std::unique_ptr<Allocator> m_allocator;
        VkQueue m_graphicsQueue = VK_NULL_HANDLE;
        uint32_t m_graphicsQueueFamilyIndex = 0;
        VkCommandPool m_transferCommandPool = VK_NULL_HANDLE;
        VkDeviceSize m_uploadBytesPerBatch = 8 * 1024 * 1024;
        VkShaderModule m_processingVertexShader = VK_NULL_HANDLE;
        VkShaderModule m_imageFragmentShader = VK_NULL_HANDLE;
        VkShaderModule m_histogramCompute = VK_NULL_HANDLE;
        VkShaderModule m_histogramFragment = VK_NULL_HANDLE;
        VkPipeline m_histogramBuild = VK_NULL_HANDLE;
        VkPipeline m_histogramDraw = VK_NULL_HANDLE;
        static constexpr VkDeviceSize plotBytes = (3 * 1024 + 3) * sizeof(u32);
        BufferAllocation m_bins;
        BufferAllocation m_meterReadback;
        uint64_t m_meterId = 0;
        u64 m_meterFrame = 0;
        struct HistogramKey
        {
            TextureHandle texture;
            u64 upload;
            ProcessingPushConstants image;
            bool operator==(const HistogramKey&) const = default;
        };
        HistogramKey m_histogramKey {};
        VkShaderModule m_thumbnailFragmentShader = VK_NULL_HANDLE;
        VkDescriptorSetLayout m_contentDescriptorSetLayout = VK_NULL_HANDLE;
        VkPipelineLayout m_processingPipelineLayout = VK_NULL_HANDLE;
        VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;

        // Content (processing-pass) descriptor sets are rewritten every frame with the
        // texture being drawn. A single set per texture is illegal: the previous frame's
        // command buffer is still pending and references it (VUID-vkUpdateDescriptorSets-
        // None-03047 -> device loss on MoltenVK). Instead we own a ring keyed to the
        // swapchain image index -- the same lifetime the swapchain already fences before
        // a command buffer is re-recorded, so the block for the acquired image is idle.
        // kContentDescriptorsPerImage allows several draws per frame (e.g. cross-fade).
        static constexpr u32 kContentDescriptorsPerImage = 16;
        std::vector<VkDescriptorSet> m_contentDescriptors;
        u32 m_contentDescriptorCursor = 0;
        VkPipeline m_imagePipeline = VK_NULL_HANDLE;
        VkPipeline m_overviewPipeline = VK_NULL_HANDLE;
        VkPipeline m_pipelineThumbnail = VK_NULL_HANDLE;
        VkShaderModule m_solidVertexShader = VK_NULL_HANDLE;
        VkShaderModule m_solidFragmentShader = VK_NULL_HANDLE;
        VkPipelineLayout m_solidPipelineLayout = VK_NULL_HANDLE;
        VkPipeline m_pipelineSolidBlend = VK_NULL_HANDLE;
        std::unique_ptr<RenderTarget> m_renderTarget;
        BufferAllocation m_vertexBuffer;
        VkSampler m_samplerNearest = VK_NULL_HANDLE;
        VkSampler m_samplerLinear = VK_NULL_HANDLE;

        // Renderer-global pool of in-flight upload/clear submissions, each tagged with
        // the timeline value its submit signals. A slot is idle once that value is
        // reached; idle slots are reclaimed and their staging reused. Replaces the old
        // per-texture fenced slots — staging is now bounded globally, not per texture.
        static constexpr int kUploadSlotCount = 8;

        struct UploadSlot
        {
            VkCommandBuffer command_buffer = VK_NULL_HANDLE;
            // Persistent, persistently-mapped staging buffer reused across uploads.
            // Backed by a VMA Upload allocation; write through staging.mapped. (Clears
            // acquire a slot but use no staging, so most slots never grow one.)
            BufferAllocation staging;
            VkDeviceSize staging_capacity = 0;
            // Timeline value this slot's last submission signals; 0 = never used. The
            // slot is idle (reclaimable) once the timeline has reached this value.
            u64 pending_value = 0;
        };

        UploadSlot m_uploadSlots[kUploadSlotCount];

        struct GpuTexture
        {
            VkImage image = VK_NULL_HANDLE;
            VmaAllocation allocation = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
            PixelFormat format = PixelFormat::RGBA8_UNORM;
            int width = 0;
            int height = 0;
            bool layout_ready = false;
            // Timeline value from the most recent upload/clear submit. The OnDemand loop
            // polls this (via isTextureUploadComplete) so a one-shot decode cannot go idle
            // before the GPU copy is visible; recordDraw does not skip — progressive
            // uploads keep showing the last good partial image.
            u64 last_upload_value = 0;
            // Highest timeline value of any submission (upload, clear, or frame draw)
            // that referenced this texture's image/view/descriptor. Destruction is
            // gated until the timeline reaches it (see tryDestroyTexture); 0 means
            // nothing has ever referenced it.
            u64 last_used_value = 0;
        };

        std::vector<std::unique_ptr<GpuTexture>> m_textures;
        Swapchain::Frame m_frame;
        bool m_frame_active = false;
        bool m_command_buffer_recording = false;
        bool m_processing_rendering_active = false;
        bool m_content_drawn = false;
        int m_max_texture_dimension = 0;
        float m_clear_color[4] = { theme::background, theme::background, theme::background, 1.0f };
        bool m_content_needs_tonemap = false;

        // The unified GPU clock. Every queue submission (upload, clear, frame) signals
        // ++m_timelineValue; resources record the value of their last use and are
        // reclaimed once vkGetSemaphoreCounterValue() passes it. m_frame_value is the
        // value the in-flight frame will signal, reserved in beginFrame() and stamped
        // onto every texture sampled in recordDraw().
        VkSemaphore m_timeline = VK_NULL_HANDLE;
        u64 m_timelineValue = 0;
        u64 m_frame_value = 0;

        void createContentDescriptors();
        void ensureContentDescriptors();
        Swapchain& swapchain() { return m_window.swapchain(); }
        const Swapchain& swapchain() const { return m_window.swapchain(); }
        VkCommandBuffer frameCommandBuffer(u32 imageIndex) const { return m_window.commandBuffer(imageIndex); }

        void createPipelines();
        void destroyPipelines();
        void createShaders();
        void createGeometry();
        void createSamplers();
        void createDescriptorResources();
        void createRenderTarget();
        void destroyRenderTarget();
        void ensureRenderTarget();
        void beginCommandBufferRecording();
        void beginProcessingRendering();
        void endProcessingRendering();
        void setDynamicViewportScissor(VkCommandBuffer commandBuffer) const;
        std::unique_ptr<iris::Widgets> widgets;
        void recordResolve(TextureHandle atlas, int x, int y, const Overlay& overlay);
        GpuTexture* getTexture(TextureHandle handle);
        const GpuTexture* getTexture(TextureHandle handle) const;
        static VkFormat toVkFormat(PixelFormat format);
        static size_t bytesPerPixel(PixelFormat format);
        ImageAllocation createImage(int width, int height, VkFormat format, VkImageUsageFlags usage) const;
        void createImageView(VkImage image, VkFormat format, VkImageView& view) const;
        void destroyUploadSlotStaging(UploadSlot& slot);
        void ensureStagingCapacity(UploadSlot& slot, VkDeviceSize size);
        u64 timelineCompleted() const;
        void waitTimeline(u64 value) const;
        u64 submitTimelined(VkCommandBuffer commandBuffer);
        UploadSlot* acquireUploadSlot();
        size_t submitUploadRegions(GpuTexture& texture, const TextureRegionUpload* regions, size_t count);
        void clearTexture(GpuTexture& texture);
        VkSampler selectSampler(TextureFilter filter) const;
        void recordHistogram(VkCommandBuffer cmd, VkDescriptorSet set, ProcessingPushConstants push);
        bool recordDraw(const ImageDrawRequest& request, GpuTexture* atlas = nullptr);
        void recordSolidRect(int x, int y, int width, int height, float r, float g, float b, float a);
        void ensureProcessingRendering();
        bool isTextureUploadComplete(TextureHandle handle) const;
        bool isTextureLayoutReady(TextureHandle handle) const;
        TextureHandle adoptTexture(const ImageAllocation& image, const TextureInfo& info);
        static PixelFormat toPixelFormat(VkFormat format);

        Impl(VulkanWindow& window);
        ~Impl();

        void initialize();
        void resize(int width, int height);
        bool beginFrame(float clear_r, float clear_g, float clear_b, float clear_a);
        void drawImage(const ImageDrawRequest& request);
        void drawSolidRect(int x, int y, int width, int height, float r, float g, float b, float a);
        void endFrame(TextureHandle atlas, int x, int y, const Overlay& overlay);
        TextureHandle createTexture(int width, int height, PixelFormat format, const void* initial_data);
        void uploadTextureRegion(TextureHandle handle, PixelFormat format,
                                 int x, int y, int width, int height, const void* pixels);
        size_t uploadTextureRegions(TextureHandle handle, PixelFormat format,
                                    const TextureRegionUpload* regions, size_t count);
        void destroyTexture(TextureHandle handle);
        bool tryDestroyTexture(TextureHandle handle);
        void releaseUploadStaging(TextureHandle handle);
        void setUploadBytesPerFrame(size_t bytes);
        void freeTextureResources(GpuTexture& texture, TextureHandle handle);
        int getMaxTextureDimension() const;
        int swapchainWidth() const;
        int swapchainHeight() const;
    };

    VKRenderer::Impl::Impl(VulkanWindow& window)
        : m_window(window)
        , m_physicalDevice(window.physicalDevice())
        , m_device(window.device())
        , m_graphicsQueue(window.graphicsQueue())
        , m_graphicsQueueFamilyIndex(window.graphicsQueueFamilyIndex())
    {
        VkPhysicalDeviceProperties deviceProperties;
        vkGetPhysicalDeviceProperties(m_physicalDevice, &deviceProperties);
        m_max_texture_dimension = int(deviceProperties.limits.maxImageDimension2D);

        m_allocator = std::make_unique<Allocator>(window.instance(), m_physicalDevice, m_device, VK_API_VERSION_1_3);

        createShaders();

        VkSemaphoreTypeCreateInfo timelineType =
        {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
            .initialValue = 0,
        };

        VkSemaphoreCreateInfo timelineInfo =
        {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
            .pNext = &timelineType,
        };

        vkCreateSemaphore(m_device, &timelineInfo, nullptr, &m_timeline);

        VkCommandPoolCreateInfo poolInfo =
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
            .queueFamilyIndex = m_graphicsQueueFamilyIndex,
        };

        vkCreateCommandPool(m_device, &poolInfo, nullptr, &m_transferCommandPool);

        createSamplers();
        createDescriptorResources();
        createGeometry();
        createPipelines();
        createContentDescriptors();
        createRenderTarget();
    }

    VKRenderer::Impl::~Impl()
    {
        if (m_device != VK_NULL_HANDLE)
        {
            vkDeviceWaitIdle(m_device);
            widgets.reset();

            for (size_t i = 0; i < m_textures.size(); ++i)
            {
                if (m_textures[i])
                {
                    destroyTexture(TextureHandle(i + 1));
                }
            }
            m_textures.clear();

            destroyRenderTarget();
            destroyPipelines();

            if (m_descriptorPool)
            {
                vkDestroyDescriptorPool(m_device, m_descriptorPool, nullptr);
            }

            if (m_contentDescriptorSetLayout)
            {
                vkDestroyDescriptorSetLayout(m_device, m_contentDescriptorSetLayout, nullptr);
            }

            if (m_processingPipelineLayout)
            {
                vkDestroyPipelineLayout(m_device, m_processingPipelineLayout, nullptr);
            }

            if (m_processingVertexShader)
            {
                vkDestroyShaderModule(m_device, m_processingVertexShader, nullptr);
            }

            if (m_imageFragmentShader)
                vkDestroyShaderModule(m_device, m_imageFragmentShader, nullptr);
            if (m_thumbnailFragmentShader)
            {
                vkDestroyShaderModule(m_device, m_thumbnailFragmentShader, nullptr);
            }

            if (m_solidVertexShader)
            {
                vkDestroyShaderModule(m_device, m_solidVertexShader, nullptr);
            }

            if (m_solidFragmentShader)
            {
                vkDestroyShaderModule(m_device, m_solidFragmentShader, nullptr);
            }

            if (m_solidPipelineLayout)
            {
                vkDestroyPipelineLayout(m_device, m_solidPipelineLayout, nullptr);
            }

            m_allocator->destroyBuffer(m_meterReadback);
            m_allocator->destroyBuffer(m_bins);
            vkDestroyShaderModule(m_device, m_histogramCompute, nullptr);
            vkDestroyShaderModule(m_device, m_histogramFragment, nullptr);
            m_allocator->destroyBuffer(m_vertexBuffer);
            m_vertexBuffer = {};

            if (m_samplerNearest)
            {
                vkDestroySampler(m_device, m_samplerNearest, nullptr);
            }

            if (m_samplerLinear)
            {
                vkDestroySampler(m_device, m_samplerLinear, nullptr);
            }

            // vkDeviceWaitIdle above guarantees every timelined submission has retired,
            // so the upload ring's command buffers and staging can be freed outright.
            for (UploadSlot& slot : m_uploadSlots)
            {
                if (slot.command_buffer != VK_NULL_HANDLE)
                {
                    vkFreeCommandBuffers(m_device, m_transferCommandPool, 1, &slot.command_buffer);
                    slot.command_buffer = VK_NULL_HANDLE;
                }

                destroyUploadSlotStaging(slot);
            }

            if (m_timeline != VK_NULL_HANDLE)
            {
                vkDestroySemaphore(m_device, m_timeline, nullptr);
                m_timeline = VK_NULL_HANDLE;
            }

            vkDestroyCommandPool(m_device, m_transferCommandPool, nullptr);

            m_allocator.reset();
        }
    }

    void VKRenderer::Impl::initialize()
    {
    }

    int VKRenderer::Impl::getMaxTextureDimension() const
    {
        return m_max_texture_dimension;
    }

    int VKRenderer::Impl::swapchainWidth() const
    {
        return int(swapchain().getExtent().width);
    }

    int VKRenderer::Impl::swapchainHeight() const
    {
        return int(swapchain().getExtent().height);
    }

    void VKRenderer::Impl::resize(int width, int height)
    {
        MANGO_UNREFERENCED(width);
        MANGO_UNREFERENCED(height);

        if (!m_window.isDeviceReady())
        {
            return;
        }

        vkDeviceWaitIdle(m_device);

        if (m_descriptorPool)
        {
            vkResetDescriptorPool(m_device, m_descriptorPool, 0);
        }

        createContentDescriptors();
        createRenderTarget();
    }

    VkFormat VKRenderer::Impl::toVkFormat(PixelFormat format)
    {
        switch (format)
        {
            case PixelFormat::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
            case PixelFormat::RGBA8_SRGB:  return VK_FORMAT_R8G8B8A8_SRGB;
            case PixelFormat::RGBA16F:     return VK_FORMAT_R16G16B16A16_SFLOAT;
            case PixelFormat::RGBA32F:     return VK_FORMAT_R32G32B32A32_SFLOAT;
        }

        return VK_FORMAT_R8G8B8A8_UNORM;
    }

    size_t VKRenderer::Impl::bytesPerPixel(PixelFormat format)
    {
        switch (format)
        {
            case PixelFormat::RGBA8_UNORM:
            case PixelFormat::RGBA8_SRGB:
                return 4;

            case PixelFormat::RGBA16F:
                return 8;

            case PixelFormat::RGBA32F:
                return 16;
        }

        return 4;
    }

    ImageAllocation VKRenderer::Impl::createImage(int width, int height, VkFormat format, VkImageUsageFlags usage) const
    {
        VkImageCreateInfo imageInfo =
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = format,
            .extent = { u32(width), u32(height), 1 },
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = usage,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };

        return m_allocator->createImage(imageInfo, MemoryUsage::GpuOnly);
    }

    void VKRenderer::Impl::createImageView(VkImage image, VkFormat format, VkImageView& view) const
    {
        VkImageViewCreateInfo viewInfo =
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = image,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = format,
            .subresourceRange =
            {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = 1,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };

        vkCreateImageView(m_device, &viewInfo, nullptr, &view);
    }

    VKRenderer::Impl::GpuTexture* VKRenderer::Impl::getTexture(TextureHandle handle)
    {
        if (handle == 0 || handle > m_textures.size())
        {
            return nullptr;
        }

        return m_textures[handle - 1].get();
    }

    const VKRenderer::Impl::GpuTexture* VKRenderer::Impl::getTexture(TextureHandle handle) const
    {
        if (handle == 0 || handle > m_textures.size())
        {
            return nullptr;
        }

        return m_textures[handle - 1].get();
    }

    u64 VKRenderer::Impl::timelineCompleted() const
    {
        u64 value = 0;
        vkGetSemaphoreCounterValue(m_device, m_timeline, &value);
        return value;
    }

    void VKRenderer::Impl::waitTimeline(u64 value) const
    {
        if (value == 0)
        {
            return;
        }

        VkSemaphoreWaitInfo waitInfo =
        {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
            .semaphoreCount = 1,
            .pSemaphores = &m_timeline,
            .pValues = &value,
        };

        vkWaitSemaphores(m_device, &waitInfo, UINT64_MAX);
    }

    u64 VKRenderer::Impl::submitTimelined(VkCommandBuffer commandBuffer)
    {
        // One submission point for all upload/clear work: signals the next timeline
        // value (no fence needed — reclamation reads the timeline). Same queue as the
        // frame, so submission order + the command buffer's own image barriers give the
        // upload→sample dependency without an explicit wait.
        const u64 value = ++m_timelineValue;

        VkTimelineSemaphoreSubmitInfo timelineInfo =
        {
            .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
            .signalSemaphoreValueCount = 1,
            .pSignalSemaphoreValues = &value,
        };

        VkSubmitInfo submitInfo =
        {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .pNext = &timelineInfo,
            .commandBufferCount = 1,
            .pCommandBuffers = &commandBuffer,
            .signalSemaphoreCount = 1,
            .pSignalSemaphores = &m_timeline,
        };

        vkQueueSubmit(m_graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
        return value;
    }

    void VKRenderer::Impl::destroyUploadSlotStaging(UploadSlot& slot)
    {
        // Persistently mapped: VMA unmaps as part of destroying the allocation.
        m_allocator->destroyBuffer(slot.staging);
        slot.staging = {};
        slot.staging_capacity = 0;
    }

    void VKRenderer::Impl::ensureStagingCapacity(UploadSlot& slot, VkDeviceSize size)
    {
        if (slot.staging.buffer != VK_NULL_HANDLE && slot.staging_capacity >= size)
        {
            return;
        }

        // Round up so repeated similar-sized batches don't reallocate (a full-image
        // slot settles at the 8 MB batch size; a 1x1 placeholder stays at 1 MB).
        static constexpr VkDeviceSize kGranularity = 1 * 1024 * 1024;
        VkDeviceSize capacity = ((size + (kGranularity - 1)) / kGranularity) * kGranularity;
        if (capacity == 0)
        {
            capacity = kGranularity;
        }

        // The caller only ever grows an idle slot (acquireUploadSlot returns slots
        // whose fence has signalled), so replacing the buffer here is safe.
        destroyUploadSlotStaging(slot);

        slot.staging = m_allocator->createBuffer(capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                                 MemoryUsage::Upload, true);
        slot.staging_capacity = capacity;
    }

    VKRenderer::Impl::UploadSlot* VKRenderer::Impl::acquireUploadSlot()
    {
        // A slot is idle once the timeline has passed the value its last submission
        // signalled (pending_value == 0 means never used). Reclaim that submission's
        // command buffer and hand the slot back; its staging is kept for reuse. If all
        // slots are still in flight, return null — the caller simply retries next frame
        // (the pipeline stays non-blocking).
        const u64 completed = timelineCompleted();

        for (UploadSlot& slot : m_uploadSlots)
        {
            if (slot.pending_value <= completed)
            {
                if (slot.command_buffer != VK_NULL_HANDLE)
                {
                    vkFreeCommandBuffers(m_device, m_transferCommandPool, 1, &slot.command_buffer);
                    slot.command_buffer = VK_NULL_HANDLE;
                }

                return &slot;
            }
        }

        return nullptr;
    }

    size_t VKRenderer::Impl::submitUploadRegions(GpuTexture& texture, const TextureRegionUpload* regions, size_t count)
    {
        if (!regions || count == 0)
        {
            return 0;
        }

        UploadSlot* slot = acquireUploadSlot();
        if (!slot)
        {
            return 0;
        }

        const VkDeviceSize maxUploadBytesPerBatch = m_uploadBytesPerBatch;
        // Buffer copy offsets must be a multiple of the texel block size and of 4;
        // 16 satisfies RGBA8 (4), RGBA16F (8) and RGBA32F (16).
        static constexpr VkDeviceSize kBufferOffsetAlign = 16;

        const VkDeviceSize bpp = bytesPerPixel(texture.format);

        struct BatchEntry
        {
            size_t index;
            VkDeviceSize offset;
            VkDeviceSize size;
        };

        std::vector<BatchEntry> batch;
        batch.reserve(count);

        VkDeviceSize cursor = 0;
        size_t consumed = 0;

        // Select a contiguous run of regions and pack them into one staging buffer.
        for (size_t i = 0; i < count; ++i)
        {
            const TextureRegionUpload& region = regions[i];

            if (!region.pixels || region.width <= 0 || region.height <= 0)
            {
                consumed = i + 1;
                continue;
            }

            if (region.x < 0 || region.y < 0 ||
                region.x + region.width > texture.width ||
                region.y + region.height > texture.height)
            {
                printLine(Print::Error, "VKRenderer: upload rect out of bounds ({}x{} at {},{} in {}x{})",
                    region.width, region.height, region.x, region.y, texture.width, texture.height);
                consumed = i + 1;
                continue;
            }

            const VkDeviceSize rowBytes = VkDeviceSize(region.width) * bpp;
            const VkDeviceSize imageSize = rowBytes * VkDeviceSize(region.height);
            const VkDeviceSize offset = (cursor + (kBufferOffsetAlign - 1)) & ~(kBufferOffsetAlign - 1);

            // Always accept the first region (even if it exceeds the budget); stop
            // once adding another would push the batch past the per-frame budget.
            if (!batch.empty() && offset + imageSize > maxUploadBytesPerBatch)
            {
                break;
            }

            batch.push_back({ i, offset, imageSize });
            cursor = offset + imageSize;
            consumed = i + 1;
        }

        if (batch.empty())
        {
            return consumed;
        }

        // Reuse the slot's persistent staging buffer; grow only if a batch ever needs
        // more (then it stays at that size). No per-region allocation.
        ensureStagingCapacity(*slot, cursor);

        u8* base = reinterpret_cast<u8*>(slot->staging.mapped);
        for (const BatchEntry& entry : batch)
        {
            std::memcpy(base + entry.offset, regions[entry.index].pixels, size_t(entry.size));
        }

        // VMA Upload memory may be non-coherent; make the writes visible to the GPU
        // before the copy. A no-op on coherent (incl. ReBAR) allocations.
        m_allocator->flush(slot->staging.allocation, 0, VK_WHOLE_SIZE);

        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;

        VkCommandBufferAllocateInfo allocInfo =
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = m_transferCommandPool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };

        vkAllocateCommandBuffers(m_device, &allocInfo, &commandBuffer);

        VkCommandBufferBeginInfo beginInfo =
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };

        vkBeginCommandBuffer(commandBuffer, &beginInfo);

        const VkPipelineStageFlags srcStage = texture.layout_ready
            ? (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT)
            : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

        VkImageMemoryBarrier toTransfer =
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = texture.layout_ready
                ? static_cast<VkAccessFlags>(VK_ACCESS_SHADER_READ_BIT)
                : VkAccessFlags(0),
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = texture.layout_ready ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = texture.image,
            .subresourceRange =
            {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };

        vkCmdPipelineBarrier(commandBuffer,
            srcStage,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &toTransfer);

        for (const BatchEntry& entry : batch)
        {
            const TextureRegionUpload& region = regions[entry.index];

            VkBufferImageCopy copyRegion =
            {
                .bufferOffset = entry.offset,
                .bufferRowLength = 0,
                .bufferImageHeight = 0,
                .imageSubresource =
                {
                    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                    .mipLevel = 0,
                    .baseArrayLayer = 0,
                    .layerCount = 1,
                },
                .imageOffset = { region.x, region.y, 0 },
                .imageExtent = { u32(region.width), u32(region.height), 1 },
            };

            vkCmdCopyBufferToImage(commandBuffer, slot->staging.buffer, texture.image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);
        }

        VkImageMemoryBarrier toShader =
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = texture.image,
            .subresourceRange =
            {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .levelCount = 1,
                .layerCount = 1,
            },
        };

        vkCmdPipelineBarrier(commandBuffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
            0, 0, nullptr, 0, nullptr, 1, &toShader);

        vkEndCommandBuffer(commandBuffer);

        const u64 value = submitTimelined(commandBuffer);
        slot->command_buffer = commandBuffer;
        slot->pending_value = value;
        texture.layout_ready = true;
        texture.last_upload_value = value;
        texture.last_used_value = std::max(texture.last_used_value, value);

        return consumed;
    }

    bool VKRenderer::Impl::isTextureUploadComplete(TextureHandle handle) const
    {
        const GpuTexture* texture = getTexture(handle);
        if (!texture || texture->last_upload_value == 0)
        {
            return true;
        }

        return timelineCompleted() >= texture->last_upload_value;
    }

    bool VKRenderer::Impl::isTextureLayoutReady(TextureHandle handle) const
    {
        const GpuTexture* texture = getTexture(handle);
        return texture && texture->layout_ready;
    }

    void VKRenderer::Impl::clearTexture(GpuTexture& texture)
    {
        // Fill freshly created images with a defined neutral grey before any region
        // upload arrives. The image backing a full-resolution texture is created with
        // uninitialised device memory and streamed in tile-by-tile; once the first tile
        // lands, layout_ready flips and the whole image is sampled — including the
        // not-yet-uploaded area. Desktop drivers tend to hand back zeroed (dark) memory,
        // but MoltenVK does not, so that area samples garbage and reads as magenta/pink.
        // Clearing guarantees a defined placeholder colour on every platform. Submitted
        // through the same async upload-slot path as a copy so it never blocks the caller.
        UploadSlot* slot = acquireUploadSlot();
        if (!slot)
        {
            return;
        }

        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;

        VkCommandBufferAllocateInfo allocInfo =
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = m_transferCommandPool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };

        vkAllocateCommandBuffers(m_device, &allocInfo, &commandBuffer);

        VkCommandBufferBeginInfo beginInfo =
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };

        vkBeginCommandBuffer(commandBuffer, &beginInfo);

        const VkImageSubresourceRange range =
        {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = 1,
        };

        VkImageMemoryBarrier toTransfer =
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = texture.image,
            .subresourceRange = range,
        };

        vkCmdPipelineBarrier(commandBuffer,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, nullptr, 0, nullptr, 1, &toTransfer);

        VkClearColorValue clearColor {};
        clearColor.float32[0] = 0.125f;
        clearColor.float32[1] = 0.125f;
        clearColor.float32[2] = 0.125f;
        clearColor.float32[3] = 1.0f;

        vkCmdClearColorImage(commandBuffer, texture.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearColor, 1, &range);

        VkImageMemoryBarrier toShader =
        {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = texture.image,
            .subresourceRange = range,
        };

        vkCmdPipelineBarrier(commandBuffer,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            (VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT),
            0, 0, nullptr, 0, nullptr, 1, &toShader);

        vkEndCommandBuffer(commandBuffer);

        const u64 value = submitTimelined(commandBuffer);
        slot->command_buffer = commandBuffer;
        slot->pending_value = value;
        texture.layout_ready = true;
        texture.last_upload_value = value;
        texture.last_used_value = std::max(texture.last_used_value, value);
    }

    TextureHandle VKRenderer::Impl::createTexture(int width, int height, PixelFormat format, const void* initial_data)
    {
        const VkFormat vkFormat = toVkFormat(format);
        ImageAllocation image = createImage(width, height, vkFormat,
                    VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                    (vkFormat == kProcessingFormat ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0));

        if (image.image == VK_NULL_HANDLE)
        {
            // Allocation failed (typically VRAM exhaustion for very large images). Never
            // build an image view / descriptor on a null image: that produces an invalid
            // descriptor and crashes the GPU at draw time. Return 0 so the caller keeps
            // its placeholder and can retry once other textures have been freed.
            printLine(Print::Error, "VKRenderer: createTexture {}x{} failed (out of GPU memory)", width, height);
            return 0;
        }

        auto texture = std::make_unique<GpuTexture>();
        texture->width = width;
        texture->height = height;
        texture->format = format;
        texture->image = image.image;
        texture->allocation = image.allocation;
        createImageView(texture->image, vkFormat, texture->view);

        // The processing-pass (content) descriptor set is not owned per texture: it is
        // bound from a per-image ring and written with this texture's view at draw time
        // (see recordDraw). Only the image + view are owned here.

        m_textures.push_back(std::move(texture));
        TextureHandle handle = TextureHandle(m_textures.size());

        GpuTexture& gpu = *m_textures.back();

        if (initial_data)
        {
            TextureRegionUpload region =
            {
                .x = 0,
                .y = 0,
                .width = width,
                .height = height,
                .pixels = initial_data,
            };

            submitUploadRegions(gpu, &region, 1);
        }
        else
        {
            // No initial pixels: the image streams in tile-by-tile, so clear it to a
            // defined placeholder colour first (otherwise the not-yet-uploaded area
            // samples uninitialised memory — pink on MoltenVK).
            clearTexture(gpu);
        }

        if (!gpu.layout_ready)
        {
            freeTextureResources(gpu, handle);
            m_textures.pop_back();
            return 0;
        }

        return handle;
    }

    PixelFormat VKRenderer::Impl::toPixelFormat(VkFormat format)
    {
        switch (format)
        {
            case VK_FORMAT_R8G8B8A8_SRGB:       return PixelFormat::RGBA8_SRGB;
            case VK_FORMAT_R16G16B16A16_SFLOAT: return PixelFormat::RGBA16F;
            case VK_FORMAT_R32G32B32A32_SFLOAT: return PixelFormat::RGBA32F;
            default:                            return PixelFormat::RGBA8_UNORM;
        }
    }

    TextureHandle VKRenderer::Impl::adoptTexture(const ImageAllocation& image, const TextureInfo& info)
    {
        if (image.image == VK_NULL_HANDLE)
        {
            return 0;
        }

        VkImageView view = createTextureView(m_device, image, info);
        if (view == VK_NULL_HANDLE)
        {
            m_allocator->destroyImage(image);
            return 0;
        }

        auto texture = std::make_unique<GpuTexture>();
        texture->width = int(info.width);
        texture->height = int(info.height);
        texture->format = toPixelFormat(info.format);
        texture->image = image.image;
        texture->allocation = image.allocation;
        texture->view = view;
        texture->layout_ready = true;

        m_textures.push_back(std::move(texture));
        return TextureHandle(m_textures.size());
    }

    void VKRenderer::Impl::uploadTextureRegion(TextureHandle handle, PixelFormat format,
                                         int x, int y, int width, int height, const void* pixels)
    {
        TextureRegionUpload region =
        {
            .x = x,
            .y = y,
            .width = width,
            .height = height,
            .pixels = pixels,
        };

        uploadTextureRegions(handle, format, &region, 1);
    }

    size_t VKRenderer::Impl::uploadTextureRegions(TextureHandle handle, PixelFormat format,
                                            const TextureRegionUpload* regions, size_t count)
    {
        GpuTexture* texture = getTexture(handle);
        if (!texture)
        {
            return 0;
        }

        MANGO_UNREFERENCED(format);
        return submitUploadRegions(*texture, regions, count);
    }

    void VKRenderer::Impl::freeTextureResources(GpuTexture& texture, TextureHandle handle)
    {
        if (m_histogramKey.texture == handle)
            m_histogramKey = {};
        if (texture.view)
        {
            vkDestroyImageView(m_device, texture.view, nullptr);
        }

        if (texture.image)
        {
            m_allocator->destroyImage({ texture.image, texture.allocation });
            texture.image = VK_NULL_HANDLE;
            texture.allocation = VK_NULL_HANDLE;
        }

        // No per-texture upload state to free: staging/command buffers live in the
        // renderer-global upload ring, reclaimed by timeline value.
        m_textures[handle - 1].reset();
    }

    void VKRenderer::Impl::destroyTexture(TextureHandle handle)
    {
        GpuTexture* texture = getTexture(handle);
        if (!texture)
        {
            return;
        }

        // Blocking variant: used at teardown where waiting out in-flight GPU work is
        // acceptable and guarantees the GPU no longer references the image/memory.
        waitTimeline(texture->last_used_value);
        freeTextureResources(*texture, handle);
    }

    bool VKRenderer::Impl::tryDestroyTexture(TextureHandle handle)
    {
        GpuTexture* texture = getTexture(handle);
        if (!texture)
        {
            return true;
        }

        // The image/view/descriptor may still be referenced by an in-flight upload,
        // clear, or render frame — every such submission stamped its signalled timeline
        // value into last_used_value. Freeing before the timeline reaches that value is
        // a use-after-free that faults the GPU (VK_ERROR_DEVICE_LOST). One rule covers
        // uploads and frames alike; last_used_value == 0 means nothing referenced it.
        if (texture->last_used_value > timelineCompleted())
        {
            return false;
        }

        freeTextureResources(*texture, handle);
        return true;
    }

    void VKRenderer::Impl::setUploadBytesPerFrame(size_t bytes)
    {
        m_uploadBytesPerBatch = bytes ? VkDeviceSize(bytes) : VkDeviceSize(1);
    }

    void VKRenderer::Impl::releaseUploadStaging(TextureHandle handle)
    {
        GpuTexture* texture = getTexture(handle);
        if (!texture)
        {
            return;
        }

        // No-op now: staging lives in the renderer-global upload ring (bounded by
        // kUploadSlotCount), not per texture, so there is nothing texture-specific to
        // reclaim here. Kept so the cache can still signal "fully uploaded" intent.
        MANGO_UNREFERENCED(texture);
    }

    void VKRenderer::Impl::createPipelines()
    {
        destroyPipelines();

        VkComputePipelineCreateInfo build { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        build.layout = m_processingPipelineLayout;
        build.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        build.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        build.stage.module = m_histogramCompute;
        build.stage.pName = "main";
        if (vkCreateComputePipelines(m_device, VK_NULL_HANDLE, 1, &build, nullptr, &m_histogramBuild) != VK_SUCCESS)
            MANGO_EXCEPTION("Cannot create histogram compute pipeline.");
        m_histogramDraw = createGraphicsPipeline(m_device, kProcessingFormat, m_processingPipelineLayout,
            m_processingVertexShader, m_histogramFragment, false);
        m_imagePipeline = createGraphicsPipeline(m_device, kProcessingFormat, m_processingPipelineLayout,
            m_processingVertexShader, m_imageFragmentShader, false);
        m_overviewPipeline = createGraphicsPipeline(m_device, kProcessingFormat, m_processingPipelineLayout,
            m_processingVertexShader, m_imageFragmentShader, true);
        m_pipelineThumbnail = createGraphicsPipeline(m_device, kProcessingFormat, m_processingPipelineLayout,
            m_processingVertexShader, m_thumbnailFragmentShader, false);

        m_pipelineSolidBlend = createGraphicsPipeline(m_device, kProcessingFormat, m_solidPipelineLayout,
            m_solidVertexShader, m_solidFragmentShader, true, true);
    }

    void VKRenderer::Impl::destroyRenderTarget()
    {
        m_renderTarget.reset();
    }

    void VKRenderer::Impl::createRenderTarget()
    {
        destroyRenderTarget();

        if (!m_window.isDeviceReady())
        {
            return;
        }

        const VkExtent2D extent = swapchain().getExtent();
        if (extent.width == 0 || extent.height == 0)
        {
            return;
        }

        m_renderTarget = std::make_unique<RenderTarget>(RenderTarget::CreateInfo
        {
            .device = m_device,
            .allocator = m_allocator.get(),
            .queue = m_graphicsQueue,
            .queueFamily = m_graphicsQueueFamilyIndex,
            .format = RenderTargetFormat::Float16,
            .extent = extent,
        });
    }

    void VKRenderer::Impl::ensureRenderTarget()
    {
        if (!m_window.isDeviceReady())
        {
            return;
        }

        const VkExtent2D extent = swapchain().getExtent();
        if (extent.width == 0 || extent.height == 0)
        {
            return;
        }

        if (m_renderTarget && *m_renderTarget &&
            extent.width == m_renderTarget->extent().width &&
            extent.height == m_renderTarget->extent().height)
        {
            return;
        }

        vkDeviceWaitIdle(m_device);

        if (m_renderTarget && *m_renderTarget)
        {
            m_renderTarget->resize(extent);
            return;
        }

        createRenderTarget();
    }

    void VKRenderer::Impl::createContentDescriptors()
    {
        const u32 imageCount = swapchain().getImageCount();
        const u32 contentDescriptorCount = imageCount * kContentDescriptorsPerImage;
        m_contentDescriptors.assign(contentDescriptorCount, VK_NULL_HANDLE);

        if (!m_descriptorPool || !m_contentDescriptorSetLayout || contentDescriptorCount == 0)
        {
            return;
        }

        std::vector<VkDescriptorSetLayout> layouts(contentDescriptorCount, m_contentDescriptorSetLayout);

        VkDescriptorSetAllocateInfo contentAllocInfo =
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = m_descriptorPool,
            .descriptorSetCount = contentDescriptorCount,
            .pSetLayouts = layouts.data(),
        };

        VkResult result = vkAllocateDescriptorSets(m_device, &contentAllocInfo, m_contentDescriptors.data());
        if (result != VK_SUCCESS)
        {
            printLine(Print::Error, "VKRenderer: failed to allocate content descriptor sets.");
        }
    }

    void VKRenderer::Impl::ensureContentDescriptors()
    {
        const u32 imageCount = swapchain().getImageCount();
        const u32 expected = imageCount * kContentDescriptorsPerImage;

        if (m_contentDescriptors.size() != expected)
        {
            if (m_descriptorPool)
            {
                vkResetDescriptorPool(m_device, m_descriptorPool, 0);
            }

            createContentDescriptors();
        }
    }

    void VKRenderer::Impl::createShaders()
    {
        Compiler compiler;

        auto readShader = [](const char* name)
        {
            const std::string filename = std::string("shaders/") + name;
            filesystem::File file(assets::data(), filename);
            if (!file.size())
                MANGO_EXCEPTION("Empty shader file: {}", filename);
            return std::string(reinterpret_cast<const char*>(file.data()), size_t(file.size()));
        };
        const auto imageSampling = readShader("image.glsl");
        auto compile = [&](const char* name, ShaderStage stage)
        {
            auto source = readShader(name);
            constexpr std::string_view include = "#include \"image.glsl\"";
            if (auto pos = source.find(include); pos != std::string::npos)
                source.replace(pos, include.size(), imageSampling);
            if (std::string_view(name).starts_with("histogram."))
            {
                // Use the resolve's shoulder but keep the graph in linear
                // BT.709 until it chooses its own sRGB or EV axis.
                OutputTransformOptions options;
                options.tonemap = TonemapMode::Photographic;
                source += getOutputTransformGLSL({kProcessingFormat, VK_COLOR_SPACE_BT709_LINEAR_EXT}, options);
            }
            Shader shader = compiler.compile(source, stage);
            if (!shader)
                MANGO_EXCEPTION("Failed to compile {}: {}", name, shader.log);
            return shader;
        };

        Shader processingVertexShader = compile("image.vert", ShaderStage::Vertex);
        Shader image = compile("image.frag", ShaderStage::Fragment);
        Shader compute = compile("histogram.comp", ShaderStage::Compute);
        Shader graph = compile("histogram.frag", ShaderStage::Fragment);
        Shader thumbnail = compile("thumbnail.frag", ShaderStage::Fragment);
        Shader solidVertexShader = compile("solid.vert", ShaderStage::Vertex);
        Shader solidFragmentShader = compile("solid.frag", ShaderStage::Fragment);

        m_histogramCompute = Compiler::createShaderModule(m_device, compute);
        m_histogramFragment = Compiler::createShaderModule(m_device, graph);
        m_processingVertexShader = Compiler::createShaderModule(m_device, processingVertexShader);
        m_imageFragmentShader = Compiler::createShaderModule(m_device, image);
        m_thumbnailFragmentShader = Compiler::createShaderModule(m_device, thumbnail);
        m_solidVertexShader = Compiler::createShaderModule(m_device, solidVertexShader);
        m_solidFragmentShader = Compiler::createShaderModule(m_device, solidFragmentShader);
    }

    void VKRenderer::Impl::createSamplers()
    {
        VkSamplerCreateInfo samplerInfo =
        {
            .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_NEAREST,
            .minFilter = VK_FILTER_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
        };

        vkCreateSampler(m_device, &samplerInfo, nullptr, &m_samplerNearest);

        samplerInfo.magFilter = VK_FILTER_LINEAR;
        samplerInfo.minFilter = VK_FILTER_LINEAR;
        vkCreateSampler(m_device, &samplerInfo, nullptr, &m_samplerLinear);
    }

    void VKRenderer::Impl::createDescriptorResources()
    {
        m_bins = m_allocator->createBuffer(plotBytes + sizeof(float),
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, MemoryUsage::GpuOnly);
        m_meterReadback = m_allocator->createBuffer(sizeof(float), VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                   MemoryUsage::Readback, true);
        if (!m_meterReadback || !m_meterReadback.mapped)
            MANGO_EXCEPTION("Cannot allocate exposure readback");
        constexpr VkShaderStageFlags stages = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
        VkDescriptorSetLayoutBinding bindings[] = {
            {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, stages, nullptr},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, stages, nullptr},
        };
        VkDescriptorSetLayoutCreateInfo contentLayoutInfo =
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 2,
            .pBindings = bindings,
        };

        vkCreateDescriptorSetLayout(m_device, &contentLayoutInfo, nullptr, &m_contentDescriptorSetLayout);

        VkPushConstantRange processingPushRange =
        {
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | stages,
            .offset = 0,
            .size = sizeof(ProcessingPushConstants),
        };

        VkPipelineLayoutCreateInfo processingLayoutInfo =
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &m_contentDescriptorSetLayout,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &processingPushRange,
        };

        vkCreatePipelineLayout(m_device, &processingLayoutInfo, nullptr, &m_processingPipelineLayout);

        VkPushConstantRange solidPushRange =
        {
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            .offset = 0,
            .size = sizeof(SolidPushConstants),
        };

        VkPipelineLayoutCreateInfo solidLayoutInfo =
        {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &solidPushRange,
        };

        vkCreatePipelineLayout(m_device, &solidLayoutInfo, nullptr, &m_solidPipelineLayout);

        // Sets drawn from this pool: the per-image content ring (image count *
        // kContentDescriptorsPerImage). Textures no longer own a set (the content set
        // is bound from the ring at draw time), so this is small; size generously anyway
        // since descriptor sets are cheap.
        const u32 kMaxDescriptorSets = u32(texture_cache_size) * 8 + 32;

        VkDescriptorPoolSize sizes[] = {
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxDescriptorSets },
            { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kMaxDescriptorSets },
        };

        VkDescriptorPoolCreateInfo poolInfo =
        {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
            .maxSets = kMaxDescriptorSets,
            .poolSizeCount = 2,
            .pPoolSizes = sizes,
        };

        vkCreateDescriptorPool(m_device, &poolInfo, nullptr, &m_descriptorPool);
    }

    void VKRenderer::Impl::createGeometry()
    {
        const float vertices[] =
        {
            -1.0f, -1.0f,
             1.0f, -1.0f,
            -1.0f,  1.0f,
             1.0f,  1.0f,
        };

        // Static 4-vertex quad: a persistently-mapped Upload buffer written once. Flush
        // covers the non-coherent case (no-op otherwise); the GPU only reads it later.
        m_vertexBuffer = m_allocator->createBuffer(sizeof(vertices), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                                                   MemoryUsage::Upload, true);
        std::memcpy(m_vertexBuffer.mapped, vertices, sizeof(vertices));
        m_allocator->flush(m_vertexBuffer.allocation, 0, VK_WHOLE_SIZE);
    }

    void VKRenderer::Impl::destroyPipelines()
    {
        auto destroy = [this] (VkPipeline& pipeline)
        {
            if (pipeline)
            {
                vkDestroyPipeline(m_device, pipeline, nullptr);
                pipeline = VK_NULL_HANDLE;
            }
        };

        destroy(m_histogramBuild);
        destroy(m_histogramDraw);
        destroy(m_imagePipeline);
        destroy(m_overviewPipeline);
        destroy(m_pipelineThumbnail);
        destroy(m_pipelineSolidBlend);
    }

    VkSampler VKRenderer::Impl::selectSampler(TextureFilter filter) const
    {
        return filter == TextureFilter::NEAREST ? m_samplerNearest : m_samplerLinear;
    }

    bool VKRenderer::Impl::beginFrame(float clear_r, float clear_g, float clear_b, float clear_a)
    {
        m_clear_color[0] = clear_r;
        m_clear_color[1] = clear_g;
        m_clear_color[2] = clear_b;
        m_clear_color[3] = clear_a;
        m_command_buffer_recording = false;
        m_processing_rendering_active = false;
        m_content_drawn = false;
        m_content_needs_tonemap = false;

        // beginFrame() owns the swapchain recreate + suboptimal retry, so it always
        // hands back a correctly-sized image (or an empty frame to drop). We then sync
        // the only extent-sized resource we own — the float16 render target — to the
        // now final extent; it rebuilds only when the size actually changed.
        m_frame = m_window.beginDraw();
        if (m_frame)
        {
            ensureContentDescriptors();
            ensureRenderTarget();

            // The acquired image's prior submission has retired (the swapchain fenced it
            // before handing the frame back), so its content-descriptor block is idle and
            // safe to rewrite. Restart at the block's first slot.
            m_contentDescriptorCursor = 0;

            // Reserve the timeline value this frame's submit will signal. All upload /
            // clear work for this tick already ran (in the cache update before render),
            // so this value is strictly greater than theirs; recordDraw stamps it onto
            // every sampled texture. An aborted frame simply leaves the value unsignalled
            // (a harmless gap — nothing waits on exactly it).
            m_frame_value = ++m_timelineValue;
        }

        m_frame_active = bool(m_frame);
        return m_frame_active;
    }

    void VKRenderer::Impl::beginCommandBufferRecording()
    {
        if (!m_frame_active || m_command_buffer_recording)
        {
            return;
        }

        const u32 imageIndex = m_frame.imageIndex();
        VkCommandBuffer commandBuffer = frameCommandBuffer(imageIndex);

        vkResetCommandBuffer(commandBuffer, 0);

        VkCommandBufferBeginInfo beginInfo =
        {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        };

        vkBeginCommandBuffer(commandBuffer, &beginInfo);
        m_command_buffer_recording = true;
    }

    void VKRenderer::Impl::beginProcessingRendering()
    {
        if (!m_frame_active || m_processing_rendering_active || !m_renderTarget || !*m_renderTarget)
        {
            return;
        }

        beginCommandBufferRecording();

        const u32 imageIndex = m_frame.imageIndex();
        VkCommandBuffer commandBuffer = frameCommandBuffer(imageIndex);

        m_renderTarget->beginRendering(commandBuffer);

        VkRenderingAttachmentInfo colorAttachment =
        {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = m_renderTarget->view(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = { .color = { { m_clear_color[0], m_clear_color[1], m_clear_color[2], m_clear_color[3] } } },
        };

        VkRenderingInfo renderingInfo =
        {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { .extent = swapchain().getExtent() },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &colorAttachment,
        };

        vkCmdBeginRendering(commandBuffer, &renderingInfo);
        setDynamicViewportScissor(commandBuffer);
        m_processing_rendering_active = true;
    }

    void VKRenderer::Impl::endProcessingRendering()
    {
        if (!m_frame_active || !m_processing_rendering_active)
        {
            return;
        }

        const u32 imageIndex = m_frame.imageIndex();
        VkCommandBuffer commandBuffer = frameCommandBuffer(imageIndex);

        vkCmdEndRendering(commandBuffer);
        m_processing_rendering_active = false;

        m_renderTarget->endRendering(commandBuffer);
    }

    void VKRenderer::Impl::setDynamicViewportScissor(VkCommandBuffer commandBuffer) const
    {
        const VkExtent2D extent = swapchain().getExtent();

        VkViewport viewport =
        {
            .x = 0.0f,
            .y = 0.0f,
            .width = float(extent.width),
            .height = float(extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };

        VkRect2D scissor =
        {
            .offset = { 0, 0 },
            .extent = extent,
        };

        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
    }

    void VKRenderer::Impl::recordResolve(TextureHandle atlas, int x, int y, const Overlay& overlay)
    {
        if (!m_frame_active || !m_renderTarget || !*m_renderTarget)
        {
            return;
        }

        beginCommandBufferRecording();

        const u32 imageIndex = m_frame.imageIndex();
        VkCommandBuffer commandBuffer = frameCommandBuffer(imageIndex);

        RenderTarget* output = m_renderTarget.get();
        // A monitor change can replace the surface format without resizing.
        auto options = defaultOutputOptions(swapchain().getSurfaceFormat());
        options.tonemap = (atlas || m_content_needs_tonemap)
            ? TonemapMode::Photographic : TonemapMode::None;
        if (overlay)
        {
            if (!widgets)
            {
                iris::Device device { m_physicalDevice, m_device, m_graphicsQueue,
                                      m_graphicsQueueFamilyIndex, *m_allocator };
                widgets = std::make_unique<iris::Widgets>(device, assets::data(), theme::fontFile, theme::iconFiles);
            }
            const auto extent = swapchain().getExtent();
            const bool hdr = isHDR(swapchain().getSurfaceFormat());
            auto* texture = atlas ? getTexture(atlas) : nullptr;
            if (texture)
                texture->last_used_value = std::max(texture->last_used_value, m_frame_value);

            // The scene normally feeds a fragment resolve. Iris samples it in compute.
            VkMemoryBarrier read { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
            read.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            read.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &read, 0, nullptr, 0, nullptr);
            widgets->begin(commandBuffer, extent, output->view(), texture ? texture->view : VK_NULL_HANDLE,
                           m_window.getContentScale(), hdr, x, y);
            theme::apply(widgets->colors);
            overlay(*widgets, extent);
            output = &widgets->end(commandBuffer, extent, swapchain().frameIndex());
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 0, nullptr);
        }
        output->resolve(commandBuffer, swapchain(), imageIndex, &options);
    }

    void VKRenderer::Impl::recordHistogram(VkCommandBuffer cmd, VkDescriptorSet set, ProcessingPushConstants push)
    {
        // Bins stay on the graphics queue. Retire the preceding graph read
        // before clearing, then publish the compute writes to the graph draw.
        auto sync = [&](VkPipelineStageFlags src, VkAccessFlags from, VkPipelineStageFlags dst, VkAccessFlags to)
        {
            VkBufferMemoryBarrier barrier { VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
            barrier.srcAccessMask = from;
            barrier.dstAccessMask = to;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.buffer = m_bins.buffer;
            barrier.size = VK_WHOLE_SIZE;
            vkCmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 1, &barrier, 0, nullptr);
        };
        sync(VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
             VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        vkCmdFillBuffer(cmd, m_bins.buffer, 0, plotBytes, 0);
        sync(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_histogramBuild);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_processingPipelineLayout,
                                0, 1, &set, 0, nullptr);
        int width = int(push.viewport[0]);
        int height = int(push.viewport[1]);
        vkCmdDispatch(cmd, (std::min(width, 1024) + 63) / 64, (std::min(height, 1024) + 31) / 32, 1);
        if (!(push.flags & (1 | 32)) && push.gain > 1.0f)
        {
            // Filter the SDR graph once per histogram update, one group per channel.
            sync(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
            push.flags |= 4096;
            constexpr auto stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
            vkCmdPushConstants(cmd, m_processingPipelineLayout, stages, 0, sizeof(push), &push);
            vkCmdDispatch(cmd, 3, 1, 1);
        }
        sync(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
             VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    }

    bool VKRenderer::Impl::recordDraw(const ImageDrawRequest& request, GpuTexture* atlas)
    {
        GpuTexture* texture = getTexture(request.texture);
        if (!texture || !texture->layout_ready || !m_frame_active)
            return false;

        if (!atlas)
            m_content_needs_tonemap = !request.showAlpha &&
                (request.needs_tonemap || request.adjustments.exposure > 0);

        // Reserve the final descriptor for the main image. Never overwrite a
        // descriptor already referenced by another tile in this frame.
        const u32 imageIndex = m_frame.imageIndex();
        if (m_contentDescriptorCursor >= kContentDescriptorsPerImage - (atlas ? 1u : 0u))
            return false;
        const u32 slot = imageIndex * kContentDescriptorsPerImage + m_contentDescriptorCursor++;
        if (slot >= m_contentDescriptors.size())
            return false;
        VkDescriptorSet descriptor = m_contentDescriptors[slot];
        VkSampler sampler = selectSampler(request.tile.extent.width ? TextureFilter::BILINEAR : request.filter);

        VkDescriptorImageInfo imageInfo =
        {
            .sampler = sampler,
            .imageView = texture->view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };

        VkWriteDescriptorSet descriptorWrite =
        {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = descriptor,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .pImageInfo = &imageInfo,
        };

        VkDescriptorBufferInfo bins {m_bins.buffer, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet writes[] = {descriptorWrite, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
        writes[1].dstSet = descriptor;
        writes[1].dstBinding = 1;
        writes[1].descriptorCount = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].pBufferInfo = &bins;
        vkUpdateDescriptorSets(m_device, 2, writes, 0, nullptr);

        // The in-flight frame's command buffer now references this texture's
        // image/view; stamp the value that frame will signal so tryDestroyTexture
        // won't free the texture until that frame has retired.
        texture->last_used_value = std::max(texture->last_used_value, m_frame_value);

        ProcessingPushConstants push {};
        push.transform[0] = request.translate.x;
        push.transform[1] = request.translate.y;
        push.transform[2] = request.scale.x;
        push.transform[3] = request.scale.y;
        push.texScale[0] = 1.0f / float(std::max(1, request.width));
        push.texScale[1] = 1.0f / float(std::max(1, request.height));
        if (request.orientation.transpose)
            std::swap(push.texScale[0], push.texScale[1]);
        push.filterMode = int(request.filter);
        push.flags = (request.showAlpha ? 1 : 0) | (request.checker ? 2 : 0) |
                     (request.premultiplied ? 4 : 0) | (request.hasAlpha ? 8 : 0);
        push.checkerSize = std::max(1.0f, std::round(12.0f * m_window.getContentScale()));
        push.flags |= (request.orientation.transpose ? 64 : 0) |
                      (request.orientation.flipX ? 128 : 0) | (request.orientation.flipY ? 256 : 0);
        push.opacity = request.opacity;
        push.gain = std::exp2(request.adjustments.exposure);
        push.sharpen = request.adjustments.sharpen;
        if (request.tile.extent.width)
        {
            push.tile[0] = float(request.tile.offset.x);
            push.tile[1] = float(request.tile.offset.y);
            push.tile[2] = float(request.tile.extent.width);
            push.tile[3] = float(request.tile.extent.height);
            push.sharpen = 0;
        }
        push.ceiling = std::exp2(request.adjustments.headroom);
        if (request.adjustments.clipping)
            push.flags |= 16;
        // Keep the histogram axis tied to the source as exposure crosses zero.
        if (request.needs_tonemap)
            push.flags |= 32;

        VkCommandBuffer commandBuffer = frameCommandBuffer(imageIndex);

        constexpr auto stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
        const bool histogram = !atlas && request.histogram.width > 0 && request.histogram.height > 0;
        if (!atlas)
        {
            push.viewport[0] = request.viewport.width;
            push.viewport[1] = request.viewport.height;
            if (m_content_needs_tonemap)
                push.headroom = isHDR(swapchain().getSurfaceFormat())
                    ? swapchain().getDisplayInfo().currentHeadroom : 1.0f;

            if (request.meterId)
            {
                // Use the GPU result immediately to avoid a white first frame.
                // Only the UI needs a CPU copy, after the frame retires.
                push.flags |= 8192;
                if (request.meterId != m_meterId)
                {
                    beginCommandBufferRecording();
                    auto sync = [&](VkPipelineStageFlags src, VkAccessFlags from,
                                    VkPipelineStageFlags dst, VkAccessFlags to)
                    {
                        VkMemoryBarrier b { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
                        b.srcAccessMask = from;
                        b.dstAccessMask = to;
                        vkCmdPipelineBarrier(commandBuffer, src, dst, 0, 1, &b, 0, nullptr, 0, nullptr);
                    };
                    constexpr auto shaders = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
                    sync(shaders | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
                    auto meter = push;
                    meter.flags |= 32768;
                    if (request.forceMeter) meter.flags |= 16384;
                    vkCmdPushConstants(commandBuffer, m_processingPipelineLayout, stages, 0, sizeof(meter), &meter);
                    vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_histogramBuild);
                    vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, m_processingPipelineLayout,
                                            0, 1, &descriptor, 0, nullptr);
                    vkCmdDispatch(commandBuffer, 1, 1, 1);
                    sync(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                         shaders | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT);
                    VkBufferCopy copy {plotBytes, 0, sizeof(float)};
                    vkCmdCopyBuffer(commandBuffer, m_bins.buffer, m_meterReadback.buffer, 1, &copy);
                    sync(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
                    m_meterId = request.meterId;
                    m_meterFrame = m_frame_value;
                    m_histogramKey = {};
                }
            }

            // Include the complete image transform, filter and display headroom.
            HistogramKey key {request.texture, texture->last_upload_value, push};
            if (histogram && key != m_histogramKey)
            {
                beginCommandBufferRecording();
                vkCmdPushConstants(commandBuffer, m_processingPipelineLayout, stages, 0, sizeof(push), &push);
                recordHistogram(commandBuffer, descriptor, push);
                m_histogramKey = key;
            }
            beginProcessingRendering();
            if (!m_processing_rendering_active)
                return false;
            m_content_drawn = true;
        }

        VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        if (atlas)
        {
            // Render just this tile, using the decoded image's sampling view
            // (including sRGB conversion) and the existing linear FP16 pipeline.
            beginCommandBufferRecording();
            atlas->last_used_value = m_frame_value;
            barrier.image = atlas->image;
            barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
            VkRenderingAttachmentInfo color { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
            color.imageView = atlas->view;
            color.imageLayout = barrier.newLayout;
            color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            const auto& v = request.viewport;
            VkRenderingInfo rendering { VK_STRUCTURE_TYPE_RENDERING_INFO };
            rendering.renderArea = { { int(v.x), int(v.y) }, { u32(v.width), u32(v.height) } };
            rendering.layerCount = 1;
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachments = &color;
            vkCmdBeginRendering(commandBuffer, &rendering);
            vkCmdSetScissor(commandBuffer, 0, 1, &rendering.renderArea);
        }

        vkCmdSetViewport(commandBuffer, 0, 1, &request.viewport);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                          atlas ? m_pipelineThumbnail : (request.opacity < 1.0f ? m_overviewPipeline : m_imagePipeline));
        vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_processingPipelineLayout,
            0, 1, &descriptor, 0, nullptr);
        vkCmdPushConstants(commandBuffer, m_processingPipelineLayout,
            stages, 0, sizeof(push), &push);

        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, &m_vertexBuffer.buffer, &offset);
        vkCmdDraw(commandBuffer, 4, 1, 0, 0);
        if (histogram)
        {
            push.flags &= ~(64 | 128 | 256); // Histogram uses the same vertex shader.
            if (request.histogramMode == HistogramMode::Log)
                push.flags |= 512;
            if (request.histogramMode == HistogramMode::Auto)
                push.flags |= 1024;
            push.accent[0] = theme::accent.x;
            push.accent[1] = theme::accent.y;
            push.accent[2] = theme::accent.z;
            push.transform[0] = push.transform[1] = 0;
            push.transform[2] = push.transform[3] = 1;
            vkCmdPushConstants(commandBuffer, m_processingPipelineLayout, stages, 0, sizeof(push), &push);
            vkCmdSetViewport(commandBuffer, 0, 1, &request.histogram);
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_histogramDraw);
            vkCmdDraw(commandBuffer, 4, 1, 0, 0);

            if (request.histogramMode == HistogramMode::Auto)
            {
                // Iris samples these two hidden scene pixels into the scale
                // button. The mode stays on the GPU and matches this frame.
                VkViewport lights {request.histogram.x, request.histogram.y - 1, 2, 1, 0, 1};
                push.flags |= 2048;
                push.accent[0] = theme::green.x;
                push.accent[1] = theme::green.y;
                push.accent[2] = theme::green.z;
                vkCmdPushConstants(commandBuffer, m_processingPipelineLayout, stages, 0, sizeof(push), &push);
                vkCmdSetViewport(commandBuffer, 0, 1, &lights);
                vkCmdDraw(commandBuffer, 4, 1, 0, 0);
            }
        }
        if (atlas)
        {
            vkCmdEndRendering(commandBuffer);
            std::swap(barrier.oldLayout, barrier.newLayout);
            barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                0, 0, nullptr, 0, nullptr, 1, &barrier);
        }
        else
            setDynamicViewportScissor(commandBuffer);
        return true;
    }

    // Iris binds one atlas. Exchange equal-sized slots entirely on the graphics
    // queue before drawing the visible page. No readback or host-side fence.
    void VKRenderer::swapTiles(TextureHandle front, iris::Rect a, TextureHandle back, iris::Rect b, TextureHandle scratch)
    {
        m_impl->beginCommandBufferRecording();
        auto cmd = m_impl->frameCommandBuffer(m_impl->m_frame.imageIndex());
        auto transition = [&](TextureHandle handle, VkImageLayout from, VkImageLayout to)
        {
            auto* texture = m_impl->getTexture(handle);
            texture->last_used_value = m_impl->m_frame_value;
            VkImageMemoryBarrier barrier { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            barrier.image = texture->image;
            barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.oldLayout = from;
            barrier.newLayout = to;
            barrier.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 0, 0, nullptr, 0, nullptr, 1, &barrier);
            return texture->image;
        };
        constexpr auto read = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        constexpr auto src = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        constexpr auto dst = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        auto copy = [&](VkImage source, iris::Rect r, VkImage target, iris::Rect t)
        {
            VkImageCopy region {};
            region.srcSubresource = region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.srcOffset = { r.x, r.y, 0 };
            region.dstOffset = { t.x, t.y, 0 };
            region.extent = { u32(a.w), u32(a.h), 1 };
            vkCmdCopyImage(cmd, source, src, target, dst, 1, &region);
        };
        auto temp = transition(scratch, read, dst);
        auto visible = transition(front, read, src);
        copy(visible, a, temp, {});
        transition(front, src, dst);
        auto other = transition(back, read, src);
        copy(other, b, visible, a);
        transition(back, src, dst);
        transition(scratch, dst, src);
        copy(temp, {}, other, b);
        transition(front, dst, read);
        transition(back, dst, read);
        transition(scratch, src, read);
    }

    bool VKRenderer::drawThumbnail(TextureHandle atlas, TextureHandle source, iris::Rect region, bool premultiplied, Orientation orientation)
    {
        auto* target = m_impl->getTexture(atlas);
        if (!target || target->format != PixelFormat::RGBA16F || m_impl->m_processing_rendering_active)
            return false;
        ImageDrawRequest request;
        request.texture = source;
        request.orientation = orientation;
        request.premultiplied = premultiplied;
        request.scale = float32x2(1.0f);
        request.translate = float32x2(0.0f);
        request.viewport = {float(region.x), float(region.y), float(region.w), float(region.h), 0, 1};
        return m_impl->recordDraw(request, target);
    }

    void VKRenderer::Impl::ensureProcessingRendering()
    {
        if (!m_processing_rendering_active)
        {
            beginProcessingRendering();
        }
    }

    void VKRenderer::Impl::recordSolidRect(int x, int y, int width, int height,
                                           float r, float g, float b, float a)
    {
        if (!m_frame_active || !m_pipelineSolidBlend || width <= 0 || height <= 0)
        {
            return;
        }

        ensureProcessingRendering();
        if (!m_processing_rendering_active)
        {
            return;
        }

        const VkExtent2D extent = swapchain().getExtent();
        if (!extent.width || !extent.height)
        {
            return;
        }

        SolidPushConstants push {};
        pixelRectToTransform(x, y, width, height, int(extent.width), int(extent.height), push.transform);
        push.color[0] = r;
        push.color[1] = g;
        push.color[2] = b;
        push.color[3] = a;

        const u32 imageIndex = m_frame.imageIndex();
        VkCommandBuffer commandBuffer = frameCommandBuffer(imageIndex);

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineSolidBlend);
        vkCmdPushConstants(commandBuffer, m_solidPipelineLayout,
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SolidPushConstants), &push);

        VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commandBuffer, 0, 1, &m_vertexBuffer.buffer, &offset);
        vkCmdDraw(commandBuffer, 4, 1, 0, 0);
    }

    void VKRenderer::Impl::drawImage(const ImageDrawRequest& request)
    {
        recordDraw(request);
    }

    void VKRenderer::Impl::drawSolidRect(int x, int y, int width, int height,
                                         float r, float g, float b, float a)
    {
        recordSolidRect(x, y, width, height, r, g, b, a);
    }

    void VKRenderer::Impl::endFrame(TextureHandle atlas, int x, int y, const Overlay& overlay)
    {
        if (!m_frame_active)
        {
            return;
        }

        if (m_processing_rendering_active)
        {
            endProcessingRendering();
        }
        else if (!m_content_drawn)
        {
            // Scene-linear clear must go through resolve so empty-window background
            // matches the encoded grey used when an image is shown.
            beginProcessingRendering();
            if (m_processing_rendering_active)
            {
                endProcessingRendering();
            }
        }

        recordResolve(atlas, x, y, overlay);

        // beginDraw() acquired an image; we must always submit (even an empty buffer)
        // so renderFinished is signalled and present() can retire it. Skipping submit
        // after acquire eventually exhausts the swapchain and faults the process.
        if (!m_command_buffer_recording)
        {
            beginCommandBufferRecording();
        }

        if (!m_command_buffer_recording)
        {
            m_frame_active = false;
            return;
        }

        const u32 imageIndex = m_frame.imageIndex();
        VkCommandBuffer commandBuffer = frameCommandBuffer(imageIndex);

        vkEndCommandBuffer(commandBuffer);
        m_command_buffer_recording = false;

        // Additionally signal the unified timeline at the value reserved in beginFrame,
        // so reclamation can retire textures this frame sampled once it completes. The
        // swapchain's own binary semaphores + fence still drive present/acquire as before.
        m_frame.submitAndPresent(m_graphicsQueue, commandBuffer, m_timeline, m_frame_value);
        m_frame_active = false;
    }

    VKRenderer::VKRenderer(VulkanWindow& window)
        : m_impl(std::make_unique<Impl>(window))
    {
    }

    VKRenderer::~VKRenderer() = default;

    void VKRenderer::initialize() { m_impl->initialize(); }
    void VKRenderer::resize(int width, int height) { m_impl->resize(width, height); }
    bool VKRenderer::beginFrame(float clear_r, float clear_g, float clear_b, float clear_a) { return m_impl->beginFrame(clear_r, clear_g, clear_b, clear_a); }
    bool VKRenderer::readExposure(uint64_t id, float& ev)
    {
        if (id != m_impl->m_meterId || m_impl->timelineCompleted() < m_impl->m_meterFrame)
            return false;
        auto& buffer = m_impl->m_meterReadback;
        m_impl->m_allocator->invalidate(buffer.allocation, 0, VK_WHOLE_SIZE);
        std::memcpy(&ev, buffer.mapped, sizeof(ev));
        return true;
    }

    void VKRenderer::drawImage(const ImageDrawRequest& request) { m_impl->drawImage(request); }
    void VKRenderer::drawSolidRect(int x, int y, int width, int height, float r, float g, float b, float a)
    {
        m_impl->drawSolidRect(x, y, width, height, r, g, b, a);
    }
    void VKRenderer::endFrame(TextureHandle atlas, int x, int y, const Overlay& overlay)
    {
        m_impl->endFrame(atlas, x, y, overlay);
    }
    u64 VKRenderer::localHeapBytes() const
    {
        VkPhysicalDeviceMemoryProperties memory;
        vkGetPhysicalDeviceMemoryProperties(m_impl->m_physicalDevice, &memory);
        u64 largest = 0;
        for (u32 i = 0; i < memory.memoryHeapCount; ++i)
            if (memory.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)
                largest = std::max<u64>(largest, memory.memoryHeaps[i].size);
        return largest;
    }

    int VKRenderer::getMaxTextureDimension() const { return m_impl->getMaxTextureDimension(); }
    int VKRenderer::swapchainWidth() const { return m_impl->swapchainWidth(); }
    int VKRenderer::swapchainHeight() const { return m_impl->swapchainHeight(); }
    TextureHandle VKRenderer::createTexture(int width, int height, PixelFormat format, const void* initial_data) { return m_impl->createTexture(width, height, format, initial_data); }
    void VKRenderer::uploadTextureRegion(TextureHandle handle, PixelFormat format, int x, int y, int width, int height, const void* pixels) { m_impl->uploadTextureRegion(handle, format, x, y, width, height, pixels); }
    size_t VKRenderer::uploadTextureRegions(TextureHandle handle, PixelFormat format, const TextureRegionUpload* regions, size_t count) { return m_impl->uploadTextureRegions(handle, format, regions, count); }
    void VKRenderer::destroyTexture(TextureHandle handle) { m_impl->destroyTexture(handle); }
    bool VKRenderer::tryDestroyTexture(TextureHandle handle) { return m_impl->tryDestroyTexture(handle); }
    void VKRenderer::releaseUploadStaging(TextureHandle handle) { m_impl->releaseUploadStaging(handle); }
    void VKRenderer::setUploadBytesPerFrame(size_t bytes) { m_impl->setUploadBytesPerFrame(bytes); }
    bool VKRenderer::isTextureUploadComplete(TextureHandle handle) const { return m_impl->isTextureUploadComplete(handle); }
    bool VKRenderer::isTextureLayoutReady(TextureHandle handle) const { return m_impl->isTextureLayoutReady(handle); }

    std::unique_ptr<TextureDecoder> VKRenderer::createTextureDecoder(const TextureDecoderConfig& config)
    {
        return std::make_unique<TextureDecoder>(m_impl->m_physicalDevice, m_impl->m_device,
            m_impl->m_graphicsQueue, m_impl->m_graphicsQueueFamilyIndex, *m_impl->m_allocator, config);
    }

    TextureHandle VKRenderer::adoptTexture(const ImageAllocation& image, const TextureInfo& info)
    {
        return m_impl->adoptTexture(image, info);
    }

    void VKRenderer::destroyImage(const ImageAllocation& image)
    {
        if (image.image != VK_NULL_HANDLE)
        {
            m_impl->m_allocator->destroyImage(image);
        }
    }

} // namespace ifap
