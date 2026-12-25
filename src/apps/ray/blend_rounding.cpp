// How the card rounds half floats when it blends. Vulkan leaves it open, and
// splat_share.glsl has to know: one draw into a single pixel tells.
#include "ray_renderer.h"

#include <QVulkanDeviceFunctions>

#include <cstdio>
#include <cstring>

bool RayRenderer::blendsTowardZero(VkPipelineLayout layout) {
    static int known = -1; // a card keeps its way
    if (known >= 0) return known;
    if (const auto told = qEnvironmentVariable("RAY_BLEND_ROUNDING"); !told.isEmpty()) { // to try the other way
        if (told != "zero" && told != "nearest") qFatal("RAY_BLEND_ROUNDING is zero or nearest");
        return known = told == "zero";
    }
    const auto vk = m_devFuncs;
    const auto dev = m_window->device();
    const auto check = [](VkResult r) { if (r != VK_SUCCESS) qFatal("Cannot test how the card blends"); };
    constexpr auto format = VK_FORMAT_R16G16B16A16_SFLOAT;
    VkImage image[2];
    VkDeviceMemory memory[2], readMemory;
    VkImageView view[2];
    for (int i = 0; i < 2; ++i) {
        createImage(1, 1, format, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, image[i], memory[i]);
        view[i] = createImageView(image[i], format);
    }
    VkBuffer read;
    createBuffer(8, VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, read, readMemory);
    VkAttachmentDescription targets[2]{};
    VkAttachmentReference refs[2]{};
    for (uint32_t i = 0; i < 2; ++i) {
        targets[i].format = format;
        targets[i].samples = VK_SAMPLE_COUNT_1_BIT;
        targets[i].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        targets[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        targets[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        targets[i].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        targets[i].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        refs[i] = {i, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    }
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 2;
    sub.pColorAttachments = refs;
    const VkSubpassDependency copy{0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                   VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, 0};
    VkRenderPassCreateInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount = 2;
    rp.pAttachments = targets;
    rp.subpassCount = rp.dependencyCount = 1;
    rp.pSubpasses = &sub;
    rp.pDependencies = &copy;
    VkRenderPass pass;
    check(vk->vkCreateRenderPass(dev, &rp, nullptr, &pass));
    VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fb.renderPass = pass;
    fb.attachmentCount = 2;
    fb.pAttachments = view;
    fb.width = fb.height = fb.layers = 1;
    VkFramebuffer target;
    check(vk->vkCreateFramebuffer(dev, &fb, nullptr, &target));
    const auto pipeline = graphicsPipeline(pass, layout, "present_vertex", "blend_probe_color", Draws::Splats);

    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = m_window->graphicsCommandPool();
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    VkCommandBuffer cmd;
    check(vk->vkAllocateCommandBuffers(dev, &allocate, &cmd));
    VkCommandBufferBeginInfo once{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    once.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vk->vkBeginCommandBuffer(cmd, &once));
    // Seven eighths of these lie at three quarters between two half floats.
    constexpr float before[] = {1 + 1 / 1024.f, 1 + 5 / 1024.f, 1 + 9 / 1024.f, 1 + 13 / 1024.f};
    VkClearValue clear[2]{};
    for (auto& c : clear) std::memcpy(c.color.float32, before, sizeof before);
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = pass;
    begin.framebuffer = target;
    begin.renderArea.extent = {1, 1};
    begin.clearValueCount = 2;
    begin.pClearValues = clear;
    vk->vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport viewport{0, 0, 1, 1, 0, 1};
    vk->vkCmdSetViewport(cmd, 0, 1, &viewport);
    vk->vkCmdSetScissor(cmd, 0, 1, &begin.renderArea);
    vk->vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vk->vkCmdDraw(cmd, 3, 1, 0, 0);
    vk->vkCmdEndRenderPass(cmd);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {1, 1, 1};
    vk->vkCmdCopyImageToBuffer(cmd, image[0], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, read, 1, &region);
    VkMemoryBarrier copied{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    copied.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    copied.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vk->vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &copied, 0, nullptr, 0, nullptr);
    check(vk->vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    check(vk->vkQueueSubmit(m_window->graphicsQueue(), 1, &submit, VK_NULL_HANDLE));
    check(vk->vkQueueWaitIdle(m_window->graphicsQueue()));

    uint16_t after[4];
    void* mapped;
    check(vk->vkMapMemory(dev, readMemory, 0, sizeof after, 0, &mapped));
    std::memcpy(after, mapped, sizeof after);
    vk->vkUnmapMemory(dev, readMemory);
    // From .5 to 1 the bits of a half float count steps of 1/2048.
    int down = 0;
    for (int i = 0; i < 4; ++i) down += after[i] == 0x3800 + uint32_t(before[i] * .875f * 2048) - 1024;
    known = down == 4;
    printf("Blending: this card rounds half floats %s\n", known ? "toward zero" : "to the nearest"), fflush(stdout);

    vk->vkFreeCommandBuffers(dev, m_window->graphicsCommandPool(), 1, &cmd);
    vk->vkDestroyPipeline(dev, pipeline, nullptr);
    vk->vkDestroyFramebuffer(dev, target, nullptr);
    vk->vkDestroyRenderPass(dev, pass, nullptr);
    vk->vkDestroyBuffer(dev, read, nullptr);
    vk->vkFreeMemory(dev, readMemory, nullptr);
    for (int i = 0; i < 2; ++i) {
        vk->vkDestroyImageView(dev, view[i], nullptr);
        vk->vkDestroyImage(dev, image[i], nullptr);
        vk->vkFreeMemory(dev, memory[i], nullptr);
    }
    return known;
}
