/*
Copyright (C) 2018 ezQuake team

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
*/

// vk_vao.c
// - Vulkan VAO-equivalent functions

#ifdef RENDERER_OPTION_VULKAN

#include <vulkan/vulkan.h>
#include "quakedef.h"
#include "r_state.h"

#include "vk_local.h"

typedef enum {
	vk_renderpass_main,
	// Second pass used only when VK_PostProcessActive() is true: a single
	// fullscreen-quad subpass that reads the offscreen color target the main
	// pass just wrote (see VK_CreatePostProcessResources) via sampler, applies
	// real gamma/contrast/FXAA, and writes the swapchain image directly --
	// see VK_PostProcessComposite in vk_draw.c.
	vk_renderpass_postprocess,
	// World-outline normals prepass (gl_outline & 2): a small, always
	// single-sample render pass with its own color (normal+linear-depth,
	// RGBA16F) and depth attachments, entirely separate from the main
	// render pass's MSAA/post-process attachment matrix -- see
	// VK_CreateWorldNormalsResources in vk_swapchain.c for why. Its color
	// attachment is later sampled (not presented) by the outline composite
	// pipeline drawn inline in the main render pass.
	vk_renderpass_worldnormals,

	// Same attachments as vk_renderpass_main without MSAA (so compatible with
	// its pipelines and swapchain framebuffers), but the color attachment is
	// loaded: the HUD/menu pass drawn over the upscaled 3D scene.
	vk_renderpass_mainload,

	vk_renderpass_count
} vk_renderpass_id;

static VkRenderPass renderPasses[vk_renderpass_count];

qbool VK_RenderPassCreate(void)
{
	qbool msaa = vk_options.msaaSamples > VK_SAMPLE_COUNT_1_BIT;
	VkAttachmentDescription attachments[3];
	VkAttachmentReference colorAttachmentRef;
	VkAttachmentReference depthAttachmentRef;
	VkAttachmentReference resolveAttachmentRef;
	VkSubpassDescription subpass;
	VkSubpassDependency dependency;
	VkRenderPassCreateInfo renderPassInfo;
	const vk_renderpass_id id = vk_renderpass_main;

	// Attachment 0: the color attachment every pipeline actually draws into.
	// Without MSAA this *is* the swapchain image (presented directly, hence
	// finalLayout PRESENT_SRC_KHR below). With MSAA it's the offscreen
	// multisampled image from VK_CreateSwapChainMSAAColorResources -- it's
	// never presented, only resolved into attachment 2, so it stays in
	// COLOR_ATTACHMENT_OPTIMAL the whole time and is never stored (resolve
	// reads it instead of a STORE_OP write).
	VK_InitialiseStructure(attachments[0]);
	attachments[0].format = vk_options.physicalDeviceSurfaceFormat.format;
	attachments[0].samples = vk_options.msaaSamples ? vk_options.msaaSamples : VK_SAMPLE_COUNT_1_BIT;
	attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	attachments[0].storeOp = msaa ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
	attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[0].finalLayout = msaa ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

	VK_InitialiseStructure(attachments[1]);
	attachments[1].format = VK_DepthFormat();
	attachments[1].samples = attachments[0].samples;
	attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	// Attachment 2 (MSAA only): the actual swapchain image, written only by
	// the resolve at the end of the subpass -- same PRESENT_SRC_KHR
	// load/store semantics the non-MSAA attachment 0 has above, just moved
	// here since the swapchain image itself is never drawn into directly
	// when multisampling.
	if (msaa) {
		VK_InitialiseStructure(attachments[2]);
		attachments[2].format = vk_options.physicalDeviceSurfaceFormat.format;
		attachments[2].samples = VK_SAMPLE_COUNT_1_BIT;
		attachments[2].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		attachments[2].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		attachments[2].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
		attachments[2].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
		attachments[2].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		attachments[2].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
	}

	// attachment reference
	VK_InitialiseStructure(colorAttachmentRef);
	colorAttachmentRef.attachment = 0;
	colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(depthAttachmentRef);
	depthAttachmentRef.attachment = 1;
	depthAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(resolveAttachmentRef);
	resolveAttachmentRef.attachment = 2;
	resolveAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	// Sub-passes
	VK_InitialiseStructure(subpass);
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colorAttachmentRef;
	subpass.pDepthStencilAttachment = &depthAttachmentRef;
	subpass.pResolveAttachments = msaa ? &resolveAttachmentRef : NULL;

	// The depth image (unlike the swapchain color image) is a single resource
	// shared by every frame in flight, not duplicated per-frame. EARLY_FRAGMENT_TESTS
	// alone only covers the depth *test*; the actual depth *write* for a passing
	// fragment retires in LATE_FRAGMENT_TESTS. Without it here, this renderpass's
	// CLEAR/write of the depth attachment can start before the previous frame's
	// depth writes have actually landed once the GPU is fed fast enough (high,
	// uncapped fps) to have two frames' worth of fragment work overlapping --
	// observed as walls flickering/briefly showing through, worse at high fps,
	// almost gone when fps is capped lower.
	VK_InitialiseStructure(dependency);
	dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
	dependency.dstSubpass = 0;
	dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

	// Render pass
	VK_InitialiseStructure(renderPassInfo);
	renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	renderPassInfo.attachmentCount = msaa ? 3 : 2;
	renderPassInfo.pAttachments = attachments;
	renderPassInfo.subpassCount = 1;
	renderPassInfo.pSubpasses = &subpass;
	renderPassInfo.dependencyCount = 1;
	renderPassInfo.pDependencies = &dependency;

	if (vkCreateRenderPass(vk_options.logicalDevice, &renderPassInfo, NULL, &renderPasses[id]) != VK_SUCCESS) {
		return false;
	}

	return true;
}

// Single subpass, single color attachment (the swapchain image), no depth --
// pure composition. Source attachment (the offscreen target) is bound as a
// sampled descriptor by the pipeline in vk_draw.c, not as a render-pass
// attachment, so no input-attachment subpass dependency is needed here beyond
// the usual external one.
static qbool VK_PostProcessRenderPassCreate(void)
{
	VkAttachmentDescription colorAttachment;
	VkAttachmentReference colorAttachmentRef;
	VkSubpassDescription subpass;
	VkSubpassDependency dependency;
	VkRenderPassCreateInfo renderPassInfo;

	VK_InitialiseStructure(colorAttachment);
	colorAttachment.format = vk_options.physicalDeviceSurfaceFormat.format;
	colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
	colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

	VK_InitialiseStructure(colorAttachmentRef);
	colorAttachmentRef.attachment = 0;
	colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(subpass);
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colorAttachmentRef;

	// The read hazard (sampling the offscreen target) is handled explicitly by
	// the VK_PostProcessTransitionForSampling barrier before this render pass
	// begins, not by this dependency -- this only needs to order against
	// whatever previously used the swapchain image (the presentation engine,
	// same as the main render pass's own external dependency pattern).
	VK_InitialiseStructure(dependency);
	dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
	dependency.dstSubpass = 0;
	dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	dependency.srcAccessMask = 0;
	dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

	VK_InitialiseStructure(renderPassInfo);
	renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	renderPassInfo.attachmentCount = 1;
	renderPassInfo.pAttachments = &colorAttachment;
	renderPassInfo.subpassCount = 1;
	renderPassInfo.pSubpasses = &subpass;
	renderPassInfo.dependencyCount = 1;
	renderPassInfo.pDependencies = &dependency;

	return vkCreateRenderPass(vk_options.logicalDevice, &renderPassInfo, NULL, &renderPasses[vk_renderpass_postprocess]) == VK_SUCCESS;
}

// See VK_WorldNormalsFormat above for the color format. Always
// single-sample regardless of vid_framebuffer_multisample -- the whole point
// of this being a separate render pass instead of a second attachment on the
// main one is to sidestep having to make normals+depth track the main pass's
// MSAA on/off and post-process on/off state (4 combinations already; adding
// this attachment there would multiply that to 8). CLEAR is mandatory on the
// color attachment (not LOAD/DONT_CARE): the composite pass distinguishes
// "surface drawn here" from "nothing drawn here" by alpha, and undefined
// contents on skipped pixels would make that unreliable.
static qbool VK_WorldNormalsRenderPassCreate(void)
{
	VkAttachmentDescription attachments[2];
	VkAttachmentReference colorAttachmentRef;
	VkAttachmentReference depthAttachmentRef;
	VkSubpassDescription subpass;
	VkSubpassDependency dependency;
	VkRenderPassCreateInfo renderPassInfo;

	VK_InitialiseStructure(attachments[0]);
	attachments[0].format = VK_WorldNormalsFormat();
	attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

	VK_InitialiseStructure(attachments[1]);
	attachments[1].format = VK_DepthFormat();
	attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(colorAttachmentRef);
	colorAttachmentRef.attachment = 0;
	colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(depthAttachmentRef);
	depthAttachmentRef.attachment = 1;
	depthAttachmentRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(subpass);
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colorAttachmentRef;
	subpass.pDepthStencilAttachment = &depthAttachmentRef;

	// Ordered before the main render pass's own external dependency in
	// VK_BeginFrame -- this only needs to make sure nothing reads this
	// attachment as a sampler (the composite pipeline's read, later in the
	// same command buffer within the main render pass) before this pass's
	// color write actually lands.
	VK_InitialiseStructure(dependency);
	dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
	dependency.dstSubpass = 0;
	dependency.srcStageMask = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
	dependency.srcAccessMask = 0;
	dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
	dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

	VK_InitialiseStructure(renderPassInfo);
	renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	renderPassInfo.attachmentCount = 2;
	renderPassInfo.pAttachments = attachments;
	renderPassInfo.subpassCount = 1;
	renderPassInfo.pSubpasses = &subpass;
	renderPassInfo.dependencyCount = 1;
	renderPassInfo.pDependencies = &dependency;

	return vkCreateRenderPass(vk_options.logicalDevice, &renderPassInfo, NULL, &renderPasses[vk_renderpass_worldnormals]) == VK_SUCCESS;
}

VkRenderPass VK_MainRenderPass(void)
{
	return renderPasses[vk_renderpass_main];
}

static qbool VK_MainLoadRenderPassCreate(void)
{
	VkAttachmentDescription attachments[2];
	VkAttachmentReference colorRef, depthRef;
	VkSubpassDescription subpass;
	VkSubpassDependency dependency;
	VkRenderPassCreateInfo info;

	VK_InitialiseStructure(attachments[0]);
	attachments[0].format = vk_options.physicalDeviceSurfaceFormat.format;
	attachments[0].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
	attachments[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[0].initialLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
	attachments[0].finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

	VK_InitialiseStructure(attachments[1]);
	attachments[1].format = VK_DepthFormat();
	attachments[1].samples = VK_SAMPLE_COUNT_1_BIT;
	attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
	attachments[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
	attachments[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
	attachments[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	attachments[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(colorRef);
	colorRef.attachment = 0;
	colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	VK_InitialiseStructure(depthRef);
	depthRef.attachment = 1;
	depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

	VK_InitialiseStructure(subpass);
	subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
	subpass.colorAttachmentCount = 1;
	subpass.pColorAttachments = &colorRef;
	subpass.pDepthStencilAttachment = &depthRef;

	// Orders after the composite pass that just wrote the swapchain image, and
	// after the scene pass's use of the shared depth image.
	VK_InitialiseStructure(dependency);
	dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
	dependency.dstSubpass = 0;
	dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

	VK_InitialiseStructure(info);
	info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
	info.attachmentCount = 2;
	info.pAttachments = attachments;
	info.subpassCount = 1;
	info.pSubpasses = &subpass;
	info.dependencyCount = 1;
	info.pDependencies = &dependency;

	return vkCreateRenderPass(vk_options.logicalDevice, &info, NULL, &renderPasses[vk_renderpass_mainload]) == VK_SUCCESS;
}

VkRenderPass VK_MainLoadRenderPass(void)
{
	if (renderPasses[vk_renderpass_mainload] == VK_NULL_HANDLE) {
		VK_MainLoadRenderPassCreate();
	}
	return renderPasses[vk_renderpass_mainload];
}

VkRenderPass VK_PostProcessRenderPass(void)
{
	if (renderPasses[vk_renderpass_postprocess] == VK_NULL_HANDLE) {
		VK_PostProcessRenderPassCreate();
	}
	return renderPasses[vk_renderpass_postprocess];
}

VkRenderPass VK_WorldNormalsRenderPass(void)
{
	if (renderPasses[vk_renderpass_worldnormals] == VK_NULL_HANDLE) {
		VK_WorldNormalsRenderPassCreate();
	}
	return renderPasses[vk_renderpass_worldnormals];
}

VkFormat VK_DepthFormat(void)
{
	return VK_FORMAT_D32_SFLOAT;
}

// RGBA16F: .rgb is the world-space face normal (from dFdx/dFdy of the
// interpolated world position in vk_world_normals.frag -- exact for Quake's
// planar BSP faces, not an approximation), .a is GLM's surfaceType-or-depth
// sentinel (see draw_world.fragment.glsl's normals pass and
// vk_world_normals.frag). Octahedral-encoded R16G16 would halve this, but
// GLM's own .a-as-depth-sentinel trick doesn't fit in 2 channels -- left as a
// follow-up if memory/bandwidth on mobile ever needs it (desktop-only path
// for now, see VK_MAX_FRAMES_IN_FLIGHT's comment on this branch).
VkFormat VK_WorldNormalsFormat(void)
{
	return VK_FORMAT_R16G16B16A16_SFLOAT;
}

void VK_RenderPassDelete(void)
{
	int i;

	for (i = 0; i < vk_renderpass_count; ++i) {
		if (renderPasses[i]) {
			vkDestroyRenderPass(vk_options.logicalDevice, renderPasses[i], NULL);
			renderPasses[i] = VK_NULL_HANDLE;
		}
	}
}

#endif // RENDERER_OPTION_VULKAN
