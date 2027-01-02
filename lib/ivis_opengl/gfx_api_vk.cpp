/*
	This file is part of Warzone 2100.
	Copyright (C) 2017-2026  Warzone 2100 Project

	Warzone 2100 is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 2 of the License, or
	(at your option) any later version.

	Warzone 2100 is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with Warzone 2100; if not, write to the Free Software
	Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301 USA
*/

#if defined(WZ_VULKAN_ENABLED)

// General notes for developers:
//
// To maintain compatibility with as many systems as possible:
// 1.) Ensure Vulkan 1.0 compatibility
// 2.) Avoid *requiring* anything outside of the scope of the "Vulkan Portable Subset"
// 3.) All calls to Vulkan APIs should use dynamic dispatch (see the uses of WZ_vk::DispatchLoaderDynamic in this file)
// 4.) Test with the Vulkan validation layers enabled (run WZ with --gfxdebug)
//
// #2 means the following things are currently best avoided:
//   - Triangle fans
//   - Separate stencil reference masks
//   - Vulkan Event functionality
//   - Texture-specific swizzles
//   - Allocation callbacks in object creation functions
//
// When in doubt, consult both:
//   - the Vulkan Portability Initiative: https://www.khronos.org/vulkan/portability-initiative
//   - MoltenVK limitations: https://github.com/KhronosGroup/MoltenVK/blob/master/Docs/MoltenVK_Runtime_UserGuide.md#known-moltenvk-limitations
//
// Barrier/layout/sync logic lives in lib/ivis_opengl/vk/ (and render_graph/ for compile-time):
//   render_graph/compile           CompiledPass prePassBarriers / postPassLayoutUpdates
//   render_graph/layout_timeline   compile-time layout state machine
//   render_graph/read_scope        ReadProducerScope classification for image barriers
//   vk/layout_translation          ImageLayout <-> vk::ImageLayout
//   vk/layout_sync                 LayoutSync, barrier recipes
//   vk/pass_layout_key             PassLayoutKey identity + attachment metadata
//   vk/layout_key_builder          PassLayoutKey from RenderPassDesc / CompiledPass
//   vk/render_pass_layout_cache    VkRenderPass cache keyed by PassLayoutKey
//   vk/frame_layout_tracker        runtime per-frame layout map + present transition
//   vk/pre_pass_barrier_emitter    batched pre-pass image barriers
//   vk/warm_entry.h                warm render-pass layout ids per graphIndex
// VkRoot orchestrates the above and owns scratch buffers, FBO setup, and pass begin/end.
// transitionImageLayout, getVkImageHandle, and getVkImageAspect remain here as facades for vk/ friends.

#include "gfx_api_vk.h"
#include "shader_catalog.h"
#include "render_graph/layout_subresource.h"
#include "render_graph/pass_resolve.h"
#include "render_graph/scene_post_effects.h"
#include "vk/handle_storage.h"
#include "vk/layout_key_builder.h"
#include "vk/layout_sync.h"
#include "vk/layout_translation.h"
#include "vk/transfer_recorder.h"
#include "vk/transfer_recording_context.h"
#include "lib/framework/physfs_ext.h"
#include "lib/framework/wzapp.h"
#include "lib/exceptionhandler/dumpinfo.h"

#include <algorithm>
#include <set>
#include <unordered_set>
#include <map>
#include <limits>
#include <chrono>
#include <thread>

// Fix #define MemoryBarrier coming from winnt.h
#undef MemoryBarrier

#if !defined(__clang__) && defined(__GNUC__) && __GNUC__ >= 9
#pragma GCC diagnostic ignored "-Wdeprecated-copy" // Ignore warnings caused by vulkan.hpp 148
#endif

#if VK_HEADER_VERSION >= 260
# define WZ_THROW_VK_RESULT_EXCEPTION(result, message) vk::detail::throwResultException(result, message)
#else
# define WZ_THROW_VK_RESULT_EXCEPTION(result, message) vk::throwResultException(result, message)
#endif

const uint32_t minSupportedVulkanVersion = VK_API_VERSION_1_0;
#if defined(DEBUG)
// For debug builds, limit to the minimum that should be supported by this backend (which is Vulkan 1.0, see above)
const uint32_t maxRequestableInstanceVulkanVersion = VK_API_VERSION_1_0;
#else
// For regular builds, currently limit to: Vulkan 1.3
const uint32_t maxRequestableInstanceVulkanVersion = (uint32_t)VK_MAKE_VERSION(1, 3, 0);
#endif

const size_t MAX_FRAMES_IN_FLIGHT = 2;

// Vulkan version where extension is promoted to core; extension name
#define VK_NOT_PROMOTED_TO_CORE_YET 0
const std::vector<std::tuple<uint32_t, const char*>> optionalInstanceExtensions = {
	{ VK_MAKE_VERSION(1, 1, 0) , VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME }	// used for Vulkan info output
#if defined(VK_KHR_portability_enumeration)
	, { VK_NOT_PROMOTED_TO_CORE_YET , VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME}
#endif
#if defined(VK_EXT_layer_settings)
	, { VK_NOT_PROMOTED_TO_CORE_YET , VK_EXT_LAYER_SETTINGS_EXTENSION_NAME}
#endif
#if WZ_VK_PRESENT_TIMING_EXT
	// surface support for VK_EXT_present_timing
	, { VK_NOT_PROMOTED_TO_CORE_YET , VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME }
#endif
};

const std::vector<const char*> deviceExtensions = {
	VK_KHR_SWAPCHAIN_EXTENSION_NAME
};

const std::vector<const char*> optionalDeviceExtensions = {
	VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME,
	VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME,
	VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME, // when presented frames reach the display, for frame pacing
#if WZ_VK_PRESENT_TIMING_EXT
	VK_EXT_PRESENT_TIMING_EXTENSION_NAME, // presentation timing, preferred (enabled only with its dependencies)
	VK_KHR_PRESENT_ID_2_EXTENSION_NAME,
	VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME,
#endif
	"VK_KHR_portability_subset" // According to VUID-VkDeviceCreateInfo-pProperties-04451, if device supports this extension it *must* be enabled
};

const std::vector<vk::Format> supportedDepthStencilFormats = {
	vk::Format::eD32SfloatS8Uint,
	vk::Format::eD24UnormS8Uint
};

const std::vector<const char*> validationLayers = {
	"VK_LAYER_KHRONOS_validation"
};

const std::vector<const char*> debugAdditionalExtensions = {
	VK_EXT_DEBUG_UTILS_EXTENSION_NAME,
	VK_EXT_DEBUG_REPORT_EXTENSION_NAME // old, deprecated extension
};

// See: https://www.khronos.org/registry/vulkan/specs/1.1/html/vkspec.html#fundamentals-validusage-versions
#define VK_VERSION_GREATER_THAN_OR_EQUAL(a, b) \
	( ( VK_VERSION_MAJOR(a) > VK_VERSION_MAJOR(b) ) || ( ( VK_VERSION_MAJOR(a) == VK_VERSION_MAJOR(b) ) && ( VK_VERSION_MINOR(a) >= VK_VERSION_MINOR(b) ) ) )

const uint32_t minRequired_DescriptorSetUniformBuffers = 1;
const uint32_t minRequired_DescriptorSetUniformBuffersDynamic = 1;
const uint32_t minRequired_BoundDescriptorSets = 4;

// Light data storage buffers share the texture set rather than taking one of their own.
// These must match the binding numbers in vk/pointlights.glsl.
constexpr uint32_t lightDataStorageBinding = 14;
constexpr uint32_t lightIndexStorageBinding = 15;
const uint32_t minRequired_Viewports = 1;
const uint32_t minRequired_ColorAttachments = 1;

#if defined(WZ_OS_WIN)
#  define _vkl_env_text(x) L##x
#  define _vkl_env_text_type std::wstring
void _vk_setenv(const _vkl_env_text_type& name, const _vkl_env_text_type& value)
{
	if (SetEnvironmentVariableW(name.c_str(), value.c_str()) == 0)
	{
		// Failed to set environment variable
		DWORD lastError = GetLastError();
		debug(LOG_ERROR, "SetEnvironmentVariableW failed with error: %lu", lastError);
	}
}
#else
#  define _vkl_env_text(x) x
#  define _vkl_env_text_type std::string
void _vk_setenv(const _vkl_env_text_type& name, const _vkl_env_text_type& value)
{
#  if defined HAVE_SETENV
	setenv(name.c_str(), value.c_str(), 1);
#  else
#    warning "No supported method to set environment variables"
#  endif
}
#endif

// <(string) layer environment var name, (string) environment var value (to disable layer), (bool) whether allowable>
const std::vector<std::tuple<_vkl_env_text_type, _vkl_env_text_type, bool>> vulkan_implicit_layer_environment_variables = {
	{_vkl_env_text("DISABLE_VK_LAYER_VALVE_steam_overlay_1"), _vkl_env_text("1"), false}
	, {_vkl_env_text("DISABLE_VK_LAYER_VALVE_steam_fossilize_1"), _vkl_env_text("1"), false}
	// avoid crashes / bugs caused by these layers
	, {_vkl_env_text("DISABLE_FPSMON_LAYER"), _vkl_env_text("1"), true}
	, {_vkl_env_text("DISABLE_LAYER"), _vkl_env_text("1"), true}
	, {_vkl_env_text("DISABLE_RTSS_LAYER"), _vkl_env_text("1"), true} // RTSS
	, {_vkl_env_text("DISABLE_VULKAN_OBS_CAPTURE"), _vkl_env_text("1"), true} // OBS
	, {_vkl_env_text("DISABLE_TWITCH_VULKAN_OVERLAY"), _vkl_env_text("1"), true} // Twitch Studio (discontinued)
	, {_vkl_env_text("DISABLE_VULKAN_OW_OVERLAY_LAYER"), _vkl_env_text("1"), true} // OverWolf
	, {_vkl_env_text("DISABLE_VULKAN_OW_OBS_CAPTURE"), _vkl_env_text("1"), true} // OverWolf
	, {_vkl_env_text("VK_LAYER_bandicam_helper_DEBUG_1"), _vkl_env_text("1"), true}
	, {_vkl_env_text("DISABLE_SAMPLE_LAYER"), _vkl_env_text("1"), true} // AgaueEye
	, {_vkl_env_text("DISABLE_GAMEPP_LAYER"), _vkl_env_text("1"), true} // Gamepp
	, {_vkl_env_text("DISABLE_VK_LAYER_TENCENT_wegame_cross_overlay_1"), _vkl_env_text("1"), true} // wegame cross
	, {_vkl_env_text("DISABLE_VK_LAYER_reshade_1"), _vkl_env_text("1"), true}
	, {_vkl_env_text("DISABLE_VK_LAYER_GPUOpen_GRS"), _vkl_env_text("1"), true}
	, {_vkl_env_text("DISABLE_VKBASALT"), _vkl_env_text("1"), true}
	, {_vkl_env_text("DISABLE_PLAYCLAW_LAYER"), _vkl_env_text("1"), true}
	, {_vkl_env_text("DISABLE_VULKAN_WS_CAPTURE"), _vkl_env_text("1"), true} // WS CaptureGameHook (VK_LAYER_WS_HOOK)
	// Disable this layer to avoid various issues enumerating all devices on systems with AMD iGPU + dedicated graphics card
	, {_vkl_env_text("DISABLE_LAYER_AMD_SWITCHABLE_GRAPHICS_1"), _vkl_env_text("1"), true}
};

#if defined(VK_EXT_layer_settings)
// layer settings
// - MoltenVK:
const VkBool32 setting_mvk_config_use_metal_argument_buffers = VK_FALSE; // Disable MoltenVK Metal argument buffers (currently triggers Metal API Validation asserts)
const std::vector<vk::LayerSettingEXT> vulkan_mvk_layer_settings = {
	{"MoltenVK", "MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS", vk::LayerSettingTypeEXT::eBool32, 1, &setting_mvk_config_use_metal_argument_buffers}
};
#endif

#if defined(WZ_DEBUG_GFX_API_LEAKS)
// Never destroyed, as static variables may own textures
static std::unordered_set<const VkTexture*>& debugLiveTextures = *new std::unordered_set<const VkTexture*>();
#endif

enum class VulkanBackendInternalTextureType : size_t
{
	Invalid = 0,
	Texture,
	TextureArray,
	DepthMap,
	RenderedImage,
	AttachmentImage,
	SwapchainColorSurface,
	SwapchainDepthSurface,
};

// MARK: General helper functions

void SetVKImplicitLayerEnvironmentVariables(bool allowImplicitLayers = false)
{
	for (const auto &it : vulkan_implicit_layer_environment_variables)
	{
		if (!allowImplicitLayers || !std::get<2>(it))
		{
			_vk_setenv(std::get<0>(it), std::get<1>(it));
		}
	}
}

template <typename VKType, typename F, typename... Args>
std::vector<VKType> GetVectorFromVKFuncWithExplicitInit(F &&func, VKType init, Args &&... args)
{
	std::vector<VKType> results;
	uint32_t count = 0;
	VkResult status;
	do {
		status = func(args..., &count, nullptr);
		if ((status == VK_SUCCESS) && (count > 0))
		{
			results.resize(count, init);
			status = func(args..., &count, results.data());
		}
	} while (status == VK_INCOMPLETE);
	if (status == VK_SUCCESS)
	{
		ASSERT(count <= results.size(), "Unexpected result: count (%" PRIu32"); results.size (%zu)", count, results.size());
		results.resize(count);
	}
	return results;
}

template <typename VKType, typename F, typename... Args>
std::vector<VKType> GetVectorFromVKFunc(F &&func, Args &&... args)
{
	return GetVectorFromVKFuncWithExplicitInit(func, VKType(), args...);
}

static uint32_t findProperties(const vk::PhysicalDeviceMemoryProperties& memprops, const uint32_t& memoryTypeBits, const vk::MemoryPropertyFlagBits& properties, bool *memTypeFound = nullptr)
{
	for (uint32_t i = 0; i < memprops.memoryTypeCount; ++i)
	{
		if ((memoryTypeBits & (1 << i)) &&
			((memprops.memoryTypes[i].propertyFlags & properties) == properties))
		{
			// Sanity checks: check that the heap exists and has a size > 0
			auto currHeapIndex = memprops.memoryTypes[i].heapIndex;
			if (currHeapIndex >= memprops.memoryHeapCount)
			{
				continue;
			}
			if (memprops.memoryHeaps[currHeapIndex].size == 0)
			{
				// A memoryHeap with size 0 is obviously useless
				// Don't know why this would be advertised (but the "OpenCL, OpenGL, and Vulkan Compatibility Pack" has been detected doing this in certain cases, so best to check and ignore)
				debug(LOG_INFO, "Ignoring memoryType[%" PRIu32 "] pointing to memoryHeap[%" PRIu32 "] with size 0", i, currHeapIndex);
				continue;
			}

			if (memTypeFound)
			{
				*memTypeFound = true;
			}
			return i;
		}
	}
	if (memTypeFound)
	{
		*memTypeFound = false;
	}
	return -1;
}

[[noreturn]] void handleUnrecoverableError(vk::Result reason)
{
	debug(LOG_ERROR, "Vulkan backend encountered error: %s", vk::to_string(reason).c_str());

	switch (reason)
	{
		case vk::Result::eErrorDeviceLost:
			// FUTURE TODO: Output a bunch more debugging info to the debug log?
			break;
		case vk::Result::eErrorMemoryMapFailed:
		case vk::Result::eErrorOutOfHostMemory:
		case vk::Result::eErrorOutOfDeviceMemory:
		case vk::Result::eErrorOutOfPoolMemory:
			// reset gfx settngs on failure (resets antialiasing, etc)
			wzResetGfxSettingsOnFailure();
			break;
		default:
			break;
	}

	// Display a message and prompt the user to try a different graphics backend next time
	std::string additionalErrorDetails = "Failed with error: " + vk::to_string(reason);
	if (!wzPromptToChangeGfxBackendOnFailure(additionalErrorDetails))
	{
		wzDisplayFatalGfxBackendFailure(additionalErrorDetails);
	}
	abort();
}

bool checkFormatSupport(const vk::PhysicalDevice& physicalDevice, vk::Format format, vk::ImageTiling tiling, vk::FormatFeatureFlags features, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	vk::FormatProperties props;
	physicalDevice.getFormatProperties(format, &props, vkDynLoader);

	if (tiling == vk::ImageTiling::eLinear && (props.linearTilingFeatures & features) == features)
	{
		return true;
	}
	else if (tiling == vk::ImageTiling::eOptimal && (props.optimalTilingFeatures & features) == features)
	{
		return true;
	}
	return false;
}

vk::Format findSupportedFormat(const vk::PhysicalDevice& physicalDevice, const std::vector<vk::Format>& candidates, vk::ImageTiling tiling, vk::FormatFeatureFlags features, const WZ_vk::DispatchLoaderDynamic& vkDynLoader) {
	for (vk::Format format : candidates)
	{
		if (checkFormatSupport(physicalDevice, format, tiling, features, vkDynLoader))
		{
			return format;
		}
	}

	throw std::runtime_error("failed to find supported format!");
}

QueueFamilyIndices findQueueFamilies(const vk::PhysicalDevice &device, const vk::SurfaceKHR &surface, const WZ_vk::DispatchLoaderDynamic &vkDynLoader)
{
	QueueFamilyIndices indices;

	const auto queueFamilies = device.getQueueFamilyProperties(vkDynLoader);

	uint32_t i = 0;
	for (const auto& queueFamily : queueFamilies)
	{
		if (queueFamily.queueCount > 0
			&& (queueFamily.queueFlags & vk::QueueFlagBits::eGraphics)
			&& (queueFamily.queueFlags & vk::QueueFlagBits::eCompute))
		{
			indices.graphicsFamily = i;
		}

		vk::Bool32 presentSupport = false;
		try
		{
			presentSupport = device.getSurfaceSupportKHR(i, surface, vkDynLoader);
		}
		catch (const vk::SystemError& e)
		{
			// getSurfaceSupportKHR failed
			debug(LOG_ERROR, "getSurfaceSupportKHR failed: %s", e.what());
		}

		if (queueFamily.queueCount > 0 && presentSupport)
		{
			indices.presentFamily = i;
		}

		if (indices.isComplete())
		{
			break;
		}

		i++;
	}

	return indices;
}

SwapChainSupportDetails querySwapChainSupport(const vk::PhysicalDevice &device, const vk::SurfaceKHR &surface, const WZ_vk::DispatchLoaderDynamic &vkDynLoader)
{
	SwapChainSupportDetails details;

	details.capabilities = device.getSurfaceCapabilitiesKHR(surface, vkDynLoader);
	details.formats = device.getSurfaceFormatsKHR(surface, vkDynLoader);
	details.presentModes = device.getSurfacePresentModesKHR(surface, vkDynLoader);

	return details;
}

std::vector<const char*> findSupportedDeviceExtensions(const vk::PhysicalDevice &device, const std::vector<const char*> &desiredExtensions, const WZ_vk::DispatchLoaderDynamic &vkDynLoader)
{
	const auto availableExtensions = device.enumerateDeviceExtensionProperties(nullptr, vkDynLoader); // TODO: handle thrown error?
	std::unordered_set<std::string> supportedExtensionNames;
	for (auto & extension : availableExtensions)
	{
		supportedExtensionNames.insert(std::string(extension.extensionName.data()));
	}

	std::vector<const char*> foundExtensions;
	for (const char* extensionName : desiredExtensions)
	{
		if(supportedExtensionNames.find(extensionName) != supportedExtensionNames.end())
		{
			foundExtensions.push_back(extensionName);
		}
		else
		{
			debug(LOG_3D, "Vulkan: Did not find device extension: %s", extensionName);
		}
	}

	return foundExtensions;
}

bool checkDeviceExtensionSupport(const vk::PhysicalDevice &device, const std::vector<const char*> &desiredExtensions, const WZ_vk::DispatchLoaderDynamic &vkDynLoader)
{
	try {
		const auto availableExtensions = device.enumerateDeviceExtensionProperties(nullptr, vkDynLoader);

		std::unordered_set<std::string> requiredExtensions(desiredExtensions.begin(), desiredExtensions.end());

		for (const auto& extension : availableExtensions)
		{
			auto extensionName = std::string(extension.extensionName.data());
			if (requiredExtensions.erase(extensionName) > 0)
			{
				debug(LOG_3D, "Found extension: \"%s\"", extensionName.c_str());
			}
		}

		debug(LOG_3D, "Found %zu extensions / did not find %zu extensions, in the enumerated list of %zu device extensions", desiredExtensions.size() - requiredExtensions.size(), requiredExtensions.size(), availableExtensions.size());
		for (const auto& extension : requiredExtensions)
		{
			debug(LOG_3D, "Did not find extension: \"%s\"", extension.c_str());
		}

		return requiredExtensions.empty();
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_ERROR, "vkEnumerateDeviceExtensionProperties failed with error: %s", e.what());
	}
	return false;
}

bool VkRoot::getSupportedInstanceExtensions(std::vector<VkExtensionProperties> &output, PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr)
{
	if (!supportedInstanceExtensionProperties.empty())
	{
		// use cached info
		output = supportedInstanceExtensionProperties;
		return true;
	}

	ASSERT_OR_RETURN(false, _vkGetInstanceProcAddr, "_vkGetInstanceProcAddr must be valid");
	PFN_vkEnumerateInstanceExtensionProperties _vkEnumerateInstanceExtensionProperties = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceExtensionProperties")));
	if (!_vkEnumerateInstanceExtensionProperties)
	{
		debug(LOG_ERROR, "Could not find symbol: vkEnumerateInstanceExtensionProperties\n");
		return false;
	}

	// cache the result in VkRoot instance, to minimize calls to vkEnumerateInstanceExtensionProperties
	supportedInstanceExtensionProperties = GetVectorFromVKFunc<VkExtensionProperties>(_vkEnumerateInstanceExtensionProperties, nullptr);

	output = supportedInstanceExtensionProperties;
	return true;
}

static bool getInstanceLayerProperties(std::vector<VkLayerProperties> &output, PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr)
{
	ASSERT_OR_RETURN(false, _vkGetInstanceProcAddr, "_vkGetInstanceProcAddr must be valid");
	PFN_vkEnumerateInstanceLayerProperties _vkEnumerateInstanceLayerProperties = reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceLayerProperties")));
	if (!_vkEnumerateInstanceLayerProperties)
	{
		debug(LOG_ERROR, "Could not find symbol: vkEnumerateInstanceLayerProperties\n");
		return false;
	}

	output = GetVectorFromVKFunc<VkLayerProperties>(_vkEnumerateInstanceLayerProperties);
	return true;
}

vk::SampleCountFlagBits getMaxUsableSampleCount(const vk::PhysicalDeviceProperties &physicalDeviceProperties)
{
	VkSampleCountFlags counts = std::min({
		static_cast<VkSampleCountFlags>(physicalDeviceProperties.limits.framebufferColorSampleCounts),
		static_cast<VkSampleCountFlags>(physicalDeviceProperties.limits.framebufferDepthSampleCounts),
		static_cast<VkSampleCountFlags>(physicalDeviceProperties.limits.framebufferStencilSampleCounts)
	});
	if (counts & VK_SAMPLE_COUNT_64_BIT) { return vk::SampleCountFlagBits::e64; }
	if (counts & VK_SAMPLE_COUNT_32_BIT) { return vk::SampleCountFlagBits::e32; }
	if (counts & VK_SAMPLE_COUNT_16_BIT) { return vk::SampleCountFlagBits::e16; }
	if (counts & VK_SAMPLE_COUNT_8_BIT) { return vk::SampleCountFlagBits::e8; }
	if (counts & VK_SAMPLE_COUNT_4_BIT) { return vk::SampleCountFlagBits::e4; }
	if (counts & VK_SAMPLE_COUNT_2_BIT) { return vk::SampleCountFlagBits::e2; }

	return vk::SampleCountFlagBits::e1;
}

static vk::ImageAspectFlags vkImageAspectForFormat(vk::Format format)
{
	switch (format)
	{
	case vk::Format::eD16Unorm:
	case vk::Format::eX8D24UnormPack32:
	case vk::Format::eD32Sfloat:
		return vk::ImageAspectFlagBits::eDepth;
	case vk::Format::eS8Uint:
		return vk::ImageAspectFlagBits::eStencil;
	case vk::Format::eD16UnormS8Uint:
	case vk::Format::eD24UnormS8Uint:
	case vk::Format::eD32SfloatS8Uint:
		return vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
	default:
		return vk::ImageAspectFlagBits::eColor;
	}
}

vk::Format findDepthStencilFormat(const vk::PhysicalDevice& physicalDevice, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	return findSupportedFormat(
		physicalDevice,
		supportedDepthStencilFormats,
		vk::ImageTiling::eOptimal,
		vk::FormatFeatureFlags{vk::FormatFeatureFlagBits::eDepthStencilAttachment},
		vkDynLoader
	);
}

vk::Format findDepthBufferFormat(const vk::PhysicalDevice& physicalDevice, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	std::vector<vk::Format> depthFormats = { vk::Format::eD32Sfloat, vk::Format::eD32SfloatS8Uint, vk::Format::eD24UnormS8Uint };
	return findSupportedFormat(
		physicalDevice,
		depthFormats,
		vk::ImageTiling::eOptimal,
		vk::FormatFeatureFlags{vk::FormatFeatureFlagBits::eDepthStencilAttachment | vk::FormatFeatureFlagBits::eSampledImage},
		vkDynLoader
	);
}

vk::Format findSceneColorBufferFormat(const vk::PhysicalDevice& physicalDevice, const WZ_vk::DispatchLoaderDynamic& vkDynLoader, bool preferFloat)
{
	std::vector<vk::Format> sceneColorFormats = { vk::Format::eA2B10G10R10UnormPack32, vk::Format::eR8G8B8A8Unorm };
	if (preferFloat)
	{
		// Try B10G11R11 first (32 bits per pixel, like RGBA8), then R16G16B16A16, which Vulkan guarantees
		// as a blendable color attachment. If neither works, use the fixed point formats above.
		sceneColorFormats.insert(sceneColorFormats.begin(),
			{ vk::Format::eB10G11R11UfloatPack32, vk::Format::eR16G16B16A16Sfloat });
	}
	return findSupportedFormat(
		physicalDevice,
		sceneColorFormats,
		vk::ImageTiling::eOptimal,
		vk::FormatFeatureFlags{vk::FormatFeatureFlagBits::eColorAttachment | vk::FormatFeatureFlagBits::eColorAttachmentBlend | vk::FormatFeatureFlagBits::eSampledImage},
		vkDynLoader
	);
}

bool checkValidationLayerSupport(PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr)
{
	std::vector<VkLayerProperties> availableLayers;
	if (!getInstanceLayerProperties(availableLayers, _vkGetInstanceProcAddr))
	{
		// getInstanceLayerProperties failed
		return false;
	}

	for (const char* layerName : validationLayers)
	{
		bool layerFound = false;

		for (const auto& layerProperties : availableLayers)
		{
			if (strcmp(layerName, layerProperties.layerName) == 0)
			{
				layerFound = true;
				break;
			}
		}

		if (!layerFound)
		{
			return false;
		}
	}

	return true;
}

bool VkRoot::findSupportedInstanceExtensions(std::vector<const char*> extensionsToFind, std::vector<const char*> &output, PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr)
{
	std::vector<VkExtensionProperties> supportedExtensions;
	if (!getSupportedInstanceExtensions(supportedExtensions, _vkGetInstanceProcAddr))
	{
		// Failed to get supported extensions
		return false;
	}

	std::unordered_set<std::string> supportedExtensionNames;
	for (auto & extension : supportedExtensions)
	{
		supportedExtensionNames.insert(extension.extensionName);
	}

	std::vector<const char*> foundExtensions;
	for (const char* extensionName : extensionsToFind)
	{

		if(supportedExtensionNames.find(extensionName) != supportedExtensionNames.end())
		{
			foundExtensions.push_back(extensionName);
		}
		else
		{
			debug(LOG_3D, "Vulkan: Did not find extension: %s", extensionName);
		}
	}

	output = foundExtensions;
	return true;
}

// MARK: BlockBufferAllocator

BlockBufferAllocator::BlockBufferAllocator(VmaAllocator allocator, uint32_t minimumBlockSize, const vk::BufferUsageFlags& usageFlags, const VmaAllocationCreateInfo& allocInfo, bool autoMap /* = false */)
: allocator(allocator), minimumBlockSize(minimumBlockSize), usageFlags(usageFlags), allocInfo(allocInfo), autoMap(autoMap)
{ }

BlockBufferAllocator::~BlockBufferAllocator()
{
	if (autoMap)
	{
		unmapAutomappedMemory();
	}
	for (auto& block : blocks)
	{
		ASSERT(block.pMappedMemory == nullptr, "Likely missing a call to unmapAutomappedMemory");
		vmaDestroyBuffer(allocator, block.buffer, block.allocation);
	}
	blocks.clear();
}

std::tuple<uint32_t, uint32_t> BlockBufferAllocator::getWritePosAndNewWriteLocation(uint32_t currentWritePos, uint32_t amount, uint32_t totalSize, uint32_t align)
{
	assert(amount < totalSize);
	currentWritePos = ((currentWritePos + align - 1) / align) * align;
	if (currentWritePos + amount < totalSize)
	{
		return std::make_tuple(currentWritePos, currentWritePos + amount);
	}
	return std::make_tuple(0u, amount);
}

void BlockBufferAllocator::allocateNewBlock(uint32_t minimumSize)
{
	uint32_t newBlockSize = std::max({minimumSize, (blocks.empty() ? minimumFirstBlockSize : 0), minimumBlockSize, (totalCapacity < static_cast<uint64_t>(std::numeric_limits<uint32_t>::max())) ? static_cast<uint32_t>(totalCapacity) : std::numeric_limits<uint32_t>::max()});
	auto bufferCreateInfo = vk::BufferCreateInfo()
		.setSize(newBlockSize)
		.setUsage(usageFlags);

	totalCapacity += newBlockSize;

	Block newBlock;
	newBlock.size = newBlockSize;
	vk::Result result = static_cast<vk::Result>(vmaCreateBuffer(allocator, reinterpret_cast<const VkBufferCreateInfo*>( &bufferCreateInfo ), &allocInfo, reinterpret_cast<VkBuffer*>( &newBlock.buffer ), &newBlock.allocation, nullptr));
	if (result != vk::Result::eSuccess)
	{
		// Failed to allocate memory!
		WZ_THROW_VK_RESULT_EXCEPTION( result, "vmaCreateBuffer" );
	}

	if (autoMap)
	{
		vmaMapMemory(allocator, newBlock.allocation, &newBlock.pMappedMemory);
	}

	blocks.push_back(newBlock);
	currentWritePosInLastBlock = 0;
}

BlockBufferAllocator::AllocationResult BlockBufferAllocator::alloc(uint32_t amount, uint32_t align)
{
	if (!blocks.empty())
	{
		const uint32_t lastBlockSize = blocks.back().size;
		if (amount < lastBlockSize)
		{
			// attempt to see if this request fits in the remaining size in the last block
			uint32_t newWritePos = ((currentWritePosInLastBlock + align - 1) / align) * align;
			if (newWritePos + amount < lastBlockSize)
			{
				currentWritePosInLastBlock = newWritePos + amount;
				return BlockBufferAllocator::AllocationResult(blocks.back(), newWritePos);
			}
		}
	}

	// otherwise, allocate a new block
	allocateNewBlock(amount);
	uint32_t newWritePos = 0;
	ASSERT(newWritePos + amount <= blocks.back().size, "Failed to allocate new block");
	currentWritePosInLastBlock = newWritePos + amount;
	return BlockBufferAllocator::AllocationResult(blocks.back(), newWritePos);
}

void * BlockBufferAllocator::mapMemory(AllocationResult memoryAllocation)
{
	void* mappedData = nullptr;
	if (memoryAllocation.block.pMappedMemory)
	{
		mappedData = memoryAllocation.block.pMappedMemory;
	}
	else
	{
		vmaMapMemory(allocator, memoryAllocation.block.allocation, &mappedData);
	}
	if (memoryAllocation.offset > 0)
	{
		return reinterpret_cast<uint8_t*>(mappedData) + memoryAllocation.offset;
	}
	else
	{
		return mappedData;
	}
}

void BlockBufferAllocator::unmapMemory(AllocationResult memoryAllocation)
{
	if (memoryAllocation.block.pMappedMemory)
	{
		// no-op - call unmapAutomappedMemory instead
		return;
	}
	vmaUnmapMemory(allocator, memoryAllocation.block.allocation);
}

void BlockBufferAllocator::unmapAutomappedMemory()
{
	ASSERT(autoMap, "Only useful when autoMap == true");
	for (auto& block : blocks)
	{
		if (block.pMappedMemory)
		{
			vmaUnmapMemory(allocator, block.allocation);
			block.pMappedMemory = nullptr;
		}
	}
}

void BlockBufferAllocator::flushAutomappedMemory()
{
	ASSERT(autoMap, "Only useful when autoMap == true");
	for (auto& block : blocks)
	{
		ASSERT(block.pMappedMemory != nullptr, "Block must still be (auto-)mapped");
		vmaFlushAllocation(allocator, block.allocation, 0, VK_WHOLE_SIZE);
	}
}

void BlockBufferAllocator::clean()
{
	if (autoMap)
	{
		unmapAutomappedMemory();
	}

	uint64_t totalMemoryAllocated = 0;
	uint64_t totalMemoryUsed = 0;
	for (auto& block : blocks)
	{
		totalMemoryAllocated += static_cast<uint64_t>(block.size);
	}
	if (!blocks.empty())
	{
		totalMemoryUsed = totalMemoryAllocated - (blocks.back().size - currentWritePosInLastBlock);
	}

	uint32_t old_minimumFirstBlockSize = minimumFirstBlockSize;
	if (blocks.size() > 1)
	{
		minimumFirstBlockSize = totalMemoryAllocated;
	}
	else if (totalMemoryUsed < (minimumFirstBlockSize / 4))
	{
		minimumFirstBlockSize = minimumFirstBlockSize / 2;
	}

	if ((old_minimumFirstBlockSize != minimumFirstBlockSize) && (minimumFirstBlockSize > minimumBlockSize))
	{
		// free all existing blocks
		for (auto& block : blocks)
		{
			ASSERT(block.pMappedMemory == nullptr, "Likely missing a call to unmapAutomappedMemory");
			vmaDestroyBuffer(allocator, block.buffer, block.allocation);
		}
		blocks.clear();
	}

	ASSERT(blocks.size() <= 1, "Should either be 0 or 1 retained block");

	if (autoMap)
	{
		// re-map blocks that were retained
		for (auto& block : blocks)
		{
			if (block.pMappedMemory == nullptr)
			{
				vmaMapMemory(allocator, block.allocation, &block.pMappedMemory);
			}
		}
	}

	currentWritePosInLastBlock = 0;
	totalCapacity = (!blocks.empty()) ? blocks.back().size : 0;
}

// MARK: perFrameResources_t

constexpr uint32_t descriptorPoolMaxSetsDefault = 10000;
constexpr uint32_t descriptorPoolSizeDescriptorCountDefault = 10000;

static VmaAllocationCreateInfo cpuWriteAllocInfo(VkMemoryPropertyFlags requiredFlags = 0)
{
	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
	allocInfo.usage = VMA_MEMORY_USAGE_AUTO;
	allocInfo.requiredFlags = requiredFlags;
	return allocInfo;
}

perFrameResources_t::perFrameResources_t(vk::Device& _dev, const VmaAllocator& allocator, const uint32_t& graphicsQueueFamilyIndex, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
	: dev(_dev)
	, allocator(allocator)
	// Staging writes aren't flushed, so this needs coherent memory
	, stagingBufferAllocator(allocator, 1024 * 1024, vk::BufferUsageFlagBits::eTransferSrc, cpuWriteAllocInfo(VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
	, streamedVertexBufferAllocator(allocator, 128 * 1024, vk::BufferUsageFlagBits::eVertexBuffer, cpuWriteAllocInfo(), true)
	, uniformBufferAllocator(allocator, 1024 * 1024, vk::BufferUsageFlagBits::eUniformBuffer, cpuWriteAllocInfo(), true)
	, lightDataBufferAllocator(allocator, 128 * 1024, vk::BufferUsageFlagBits::eStorageBuffer, cpuWriteAllocInfo(), true)
	, pVkDynLoader(&vkDynLoader)
{
	combinedImageSamplerDescriptorPools.push_back(createNewDescriptorPool(vk::DescriptorType::eCombinedImageSampler, descriptorPoolMaxSetsDefault, descriptorPoolSizeDescriptorCountDefault));
	uniformDynamicDescriptorPools.push_back(createNewDescriptorPool(vk::DescriptorType::eUniformBufferDynamic, descriptorPoolMaxSetsDefault, descriptorPoolSizeDescriptorCountDefault));
	storageImageDescriptorPools.push_back(createNewDescriptorPool(vk::DescriptorType::eStorageImage, descriptorPoolMaxSetsDefault, descriptorPoolSizeDescriptorCountDefault));

	pool = dev.createCommandPool(
		vk::CommandPoolCreateInfo()
		.setQueueFamilyIndex(graphicsQueueFamilyIndex)
		.setFlags(vk::CommandPoolCreateFlagBits::eResetCommandBuffer)
		, nullptr, *pVkDynLoader
	);
	const auto buffer = dev.allocateCommandBuffers(
		vk::CommandBufferAllocateInfo()
		.setCommandPool(pool)
		.setCommandBufferCount(2)
		.setLevel(vk::CommandBufferLevel::ePrimary)
		, *pVkDynLoader
	);
	cmdDraw = buffer[0];
	cmdCopy = buffer[1];
	pCurrentDrawCmdBuffer = &cmdDraw;
	previousSubmission = dev.createFence(
		vk::FenceCreateInfo().setFlags(vk::FenceCreateFlagBits::eSignaled),
		nullptr, *pVkDynLoader
	);
	imageAcquireSemaphore = dev.createSemaphore(vk::SemaphoreCreateInfo(), nullptr, *pVkDynLoader);
}

perFrameResources_t::DescriptorPoolDetails perFrameResources_t::createNewDescriptorPool(vk::DescriptorType type, uint32_t maxSets, uint32_t descriptorCount)
{
	vk::DescriptorPoolSize poolSize(type, descriptorCount);

	// A texture set also carries the two light data storage buffers on pipelines that read point
	// lights, and a set is allocated from one pool, so that pool has to supply both types.
	// Sized at two per set, which the set count already caps, so it needs no accounting of its own.
	auto poolSizes = std::vector<vk::DescriptorPoolSize>{poolSize};
	if (type == vk::DescriptorType::eCombinedImageSampler)
	{
		poolSizes.emplace_back(vk::DescriptorType::eStorageBuffer, maxSets * 2);
	}
	else if (type == vk::DescriptorType::eStorageImage)
	{
		// A compute resource set mixes sampled images, storage images, and storage buffers.
		poolSizes.emplace_back(vk::DescriptorType::eCombinedImageSampler, descriptorCount);
		poolSizes.emplace_back(vk::DescriptorType::eStorageBuffer, descriptorCount);
	}

	return DescriptorPoolDetails(dev.createDescriptorPool(vk::DescriptorPoolCreateInfo()
			.setMaxSets(maxSets)
			.setPPoolSizes(poolSizes.data())
			.setPoolSizeCount(static_cast<uint32_t>(poolSizes.size()))
			, nullptr, *pVkDynLoader
		), poolSize, maxSets);
}

void perFrameResources_t::ensureDrawCmdBufferBegun()
{
	if (!drawCmdBufferBegun)
	{
		cmdDraw.begin(vk::CommandBufferBeginInfo().setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit), *pVkDynLoader);
		drawCmdBufferBegun = true;
		drawCmdDebugLabels.clear();
	}
}

void perFrameResources_t::beginDrawCmdDebugLabel(DebugLabelKind kind, const char* name)
{
	if (!debugLabelsEnabled || !drawCmdBufferBegun)
	{
		return;
	}
	cmdDraw.beginDebugUtilsLabelEXT(vk::DebugUtilsLabelEXT().setPLabelName((name != nullptr) ? name : ""), *pVkDynLoader);
	drawCmdDebugLabels.push_back(kind);
}

void perFrameResources_t::endDrawCmdDebugLabel(DebugLabelKind kind)
{
	if (!drawCmdBufferBegun || drawCmdDebugLabels.empty())
	{
		return;
	}
	switch (kind)
	{
		case DebugLabelKind::User:
			if (drawCmdDebugLabels.back() == DebugLabelKind::User)
			{
				cmdDraw.endDebugUtilsLabelEXT(*pVkDynLoader);
				drawCmdDebugLabels.pop_back();
			}
			break;
		case DebugLabelKind::Pass:
			if (std::find(drawCmdDebugLabels.begin(), drawCmdDebugLabels.end(), DebugLabelKind::Pass) == drawCmdDebugLabels.end())
			{
				break;
			}
			while (!drawCmdDebugLabels.empty())
			{
				const DebugLabelKind closed = drawCmdDebugLabels.back();
				cmdDraw.endDebugUtilsLabelEXT(*pVkDynLoader);
				drawCmdDebugLabels.pop_back();
				if (closed == DebugLabelKind::Pass)
				{
					break;
				}
			}
			break;
	}
}

void perFrameResources_t::insertDrawCmdDebugLabel(const char* name)
{
	if (!debugLabelsEnabled || !drawCmdBufferBegun || name == nullptr)
	{
		return;
	}
	cmdDraw.insertDebugUtilsLabelEXT(vk::DebugUtilsLabelEXT().setPLabelName(name), *pVkDynLoader);
}

void perFrameResources_t::endAllDrawCmdDebugLabels()
{
	if (!drawCmdBufferBegun)
	{
		drawCmdDebugLabels.clear();
		return;
	}
	while (!drawCmdDebugLabels.empty())
	{
		cmdDraw.endDebugUtilsLabelEXT(*pVkDynLoader);
		drawCmdDebugLabels.pop_back();
	}
}

void perFrameResources_t::endCopyCmdBufferIfRecording()
{
	if (copyCmdBufferBegun)
	{
		cmdCopy.end(*pVkDynLoader);
		copyCmdBufferBegun = false;
	}
}

void perFrameResources_t::endDrawCmdBufferIfRecording()
{
	if (drawCmdBufferBegun)
	{
		endAllDrawCmdDebugLabels();
		cmdDraw.end(*pVkDynLoader);
		drawCmdBufferBegun = false;
	}
}

vk::CommandBuffer* perFrameResources_t::currentDrawCmdBuffer()
{
	return pCurrentDrawCmdBuffer;
}

vk::CommandBuffer perFrameResources_t::copyCmdBuffer()
{
	return cmdCopy;
}

vk::CommandBuffer perFrameResources_t::drawCmdBuffer()
{
	return cmdDraw;
}

vk::DescriptorPool perFrameResources_t::getDescriptorPool(uint32_t numSets, vk::DescriptorType descriptorType, uint32_t numDescriptors)
{
	// Take into account numSets, descriptorType and numDescriptors to return a descriptorPool (allocating a new one if needed)
	DescriptorPoolsContainer* pPools = nullptr;
	switch (descriptorType)
	{
		case vk::DescriptorType::eCombinedImageSampler:
			pPools = &combinedImageSamplerDescriptorPools;
			break;
		case vk::DescriptorType::eUniformBufferDynamic:
			pPools = &uniformDynamicDescriptorPools;
			break;
		case vk::DescriptorType::eStorageImage:
			pPools = &storageImageDescriptorPools;
			break;
		default:
			debug(LOG_FATAL, "Invalid descriptor type: %s", vk::to_string(descriptorType).c_str());
			return vk::DescriptorPool();
	}

	DescriptorPoolDetails* pCurrPool = &pPools->current();
	if ((pCurrPool->maxSets - pCurrPool->requestedSets < numSets)
		|| (pCurrPool->size.descriptorCount - pCurrPool->requestedDescriptors < numDescriptors))
	{
		// not enough room in the current descriptor pool for this request
		if (!pPools->nextPool())
		{
			// No more existing pools - need to create a new one
			debug(LOG_INFO, "[%p] Creating new [%zu] descriptor pool of type: %s", (void*)this, pPools->currPool + 1, vk::to_string(descriptorType).c_str());
			pPools->push_back(createNewDescriptorPool(descriptorType, descriptorPoolMaxSetsDefault, descriptorPoolSizeDescriptorCountDefault));
			pPools->nextPool();
		}
		pCurrPool = &pPools->current();
	}

	pCurrPool->requestedSets += numSets;
	pCurrPool->requestedDescriptors += numDescriptors;

	return pCurrPool->poolHandle;
}

void perFrameResources_t::clean()
{
	stagingBufferAllocator.clean();
	streamedVertexBufferAllocator.unmapAutomappedMemory();
	streamedVertexBufferAllocator.clean();
	uniformBufferAllocator.unmapAutomappedMemory();
	uniformBufferAllocator.clean();
	lightDataBufferAllocator.unmapAutomappedMemory();
	lightDataBufferAllocator.clean();

	for (auto fbo : fbo_to_delete)
	{
		dev.destroyFramebuffer(fbo, nullptr, *pVkDynLoader);
	}
	fbo_to_delete.clear();
	for (auto buffer : buffer_to_delete)
	{
		dev.destroyBuffer(buffer, nullptr, *pVkDynLoader);
	}
	buffer_to_delete.clear();
	image_view_to_delete.clear();
	for (auto image : image_to_delete)
	{
		dev.destroyImage(image, nullptr, *pVkDynLoader);
	}
	image_to_delete.clear();
	for (auto memory : devicememory_to_free)
	{
		dev.freeMemory(memory, nullptr, *pVkDynLoader);
	}
	devicememory_to_free.clear();
	perPSO_dynamicUniformBufferDescriptorSets.clear();
	for (auto allocation : vmamemory_to_free)
	{
		vmaFreeMemory(allocator, allocation);
	}
	vmamemory_to_free.clear();

	for (auto old_pso : pso_to_delete)
	{
		delete old_pso;
	}
	pso_to_delete.clear();
	for (auto old_pso : compute_pso_to_delete)
	{
		delete old_pso;
	}
	compute_pso_to_delete.clear();
}

perFrameResources_t::~perFrameResources_t()
{
	dev.destroyCommandPool(pool, nullptr, *pVkDynLoader);
	for (const auto& descriptorPoolDetails : combinedImageSamplerDescriptorPools.pools)
	{
		dev.destroyDescriptorPool(descriptorPoolDetails.poolHandle, nullptr, *pVkDynLoader);
	}
	for (const auto& descriptorPoolDetails : uniformDynamicDescriptorPools.pools)
	{
		dev.destroyDescriptorPool(descriptorPoolDetails.poolHandle, nullptr, *pVkDynLoader);
	}
	for (const auto& descriptorPoolDetails : storageImageDescriptorPools.pools)
	{
		dev.destroyDescriptorPool(descriptorPoolDetails.poolHandle, nullptr, *pVkDynLoader);
	}
	dev.destroyFence(previousSubmission, nullptr, *pVkDynLoader);
	dev.destroySemaphore(imageAcquireSemaphore, nullptr, *pVkDynLoader);
	clean();
}

void perFrameResources_t::DescriptorPoolsContainer::reset(vk::Device dev, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	for (auto& descriptorPool : pools)
	{
		dev.resetDescriptorPool(descriptorPool.poolHandle, vk::DescriptorPoolResetFlags(), vkDynLoader);
		descriptorPool.requestedSets = 0;
		descriptorPool.requestedDescriptors = 0;
	}
	currPool = 0;
}

void perFrameResources_t::resetDescriptorPools()
{
	combinedImageSamplerDescriptorPools.reset(dev, *pVkDynLoader);
	uniformDynamicDescriptorPools.reset(dev, *pVkDynLoader);
	storageImageDescriptorPools.reset(dev, *pVkDynLoader);
}

perFrameResources_t& buffering_mechanism::get_current_resources()
{
	ASSERT(!perFrameResources.empty(), "perFrameResources are not initialized??");
	return *perFrameResources[currentFrame];
}

perSwapchainImageResources_t& buffering_mechanism::get_swapchain_resources(uint32_t swapchainIndex)
{
	ASSERT(!perSwapchainImageResources.empty(), "perSwapchainImageResources are not initialized??");
	ASSERT(swapchainIndex < perSwapchainImageResources.size(), "Invalid swapchainIndex (%" PRIu32 ")", swapchainIndex);
	return *perSwapchainImageResources[swapchainIndex];
}

bool buffering_mechanism::isInitialized()
{
	return !perFrameResources.empty();
}

perSwapchainImageResources_t::perSwapchainImageResources_t(vk::Device& _dev, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
	: dev(_dev)
	, pVkDynLoader(&vkDynLoader)
{
	renderFinishedSemaphore = dev.createSemaphore(vk::SemaphoreCreateInfo(), nullptr, *pVkDynLoader);
}

perSwapchainImageResources_t::~perSwapchainImageResources_t()
{
	dev.destroySemaphore(renderFinishedSemaphore, nullptr, *pVkDynLoader);
}

// MARK: buffering_mechanism

void buffering_mechanism::init(vk::Device dev, const VmaAllocator& allocator, size_t swapChainImageCount, const uint32_t& graphicsQueueFamilyIndex, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	currentFrame = 0;

	for (size_t i = 0; i < std::min<size_t>(MAX_FRAMES_IN_FLIGHT, swapChainImageCount); ++i)
	{
		perFrameResources.emplace_back(new perFrameResources_t(dev, allocator, graphicsQueueFamilyIndex, vkDynLoader));
	}
	for (size_t i = 0; i < swapChainImageCount; ++i)
	{
		perSwapchainImageResources.emplace_back(new perSwapchainImageResources_t(dev, vkDynLoader));
	}

	const auto fences = std::array<vk::Fence, 1> { buffering_mechanism::get_current_resources().previousSubmission };
	dev.resetFences(fences, vkDynLoader);
}

size_t buffering_mechanism::get_current_frame_num()
{
	return currentFrame;
}

size_t buffering_mechanism::numFrames()
{
	return perFrameResources.size();
}

void buffering_mechanism::swap(vk::Device dev, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	currentFrame = (currentFrame < (perFrameResources.size() - 1)) ? currentFrame + 1 : 0;

	const auto fences = std::array<vk::Fence, 1> { buffering_mechanism::get_current_resources().previousSubmission };
	auto waitResult = dev.waitForFences(fences, true, -1, vkDynLoader);
	if (waitResult == vk::Result::eTimeout)
	{
		debug(LOG_ERROR, "buffering swap: waitForFences resulted in vk::Result::eTimeout");
		handleUnrecoverableError(vk::Result::eTimeout);
	}
	buffering_mechanism::get_current_resources().resetDescriptorPools();
	dev.resetCommandPool(buffering_mechanism::get_current_resources().pool, vk::CommandPoolResetFlagBits(), vkDynLoader);
	// Reset last, so a throwing reset above leaves the fence signaled
	// (the next wait on it would otherwise never return)
	dev.resetFences(fences, vkDynLoader);
	buffering_mechanism::get_current_resources().drawCmdBufferBegun = false;
	buffering_mechanism::get_current_resources().drawCmdDebugLabels.clear();
	buffering_mechanism::get_current_resources().copyCmdBufferBegun = false;
	buffering_mechanism::get_current_resources().transferWorkRecorded = false;
	buffering_mechanism::get_current_resources().copyCmdBufferSubmittedSincePoolReset = false;
	buffering_mechanism::get_current_resources().swapchainImageAcquired = false;

	buffering_mechanism::get_current_resources().clean();
	buffering_mechanism::get_current_resources().numalloc = 0;
}

void buffering_mechanism::destroy(vk::Device dev, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	for (auto& frameResources : perFrameResources)
	{
		frameResources->streamedVertexBufferAllocator.unmapAutomappedMemory();
		frameResources->uniformBufferAllocator.unmapAutomappedMemory();
	}
	perFrameResources.clear();
	perSwapchainImageResources.clear();
	currentFrame = 0;
}

// MARK: Definitions of statics

std::vector<std::unique_ptr<perFrameResources_t>>& buffering_mechanism::perFrameResources = *new std::vector<std::unique_ptr<perFrameResources_t>>();
std::vector<std::unique_ptr<perSwapchainImageResources_t>> buffering_mechanism::perSwapchainImageResources;
size_t buffering_mechanism::currentFrame;

// MARK: Debug Callback

VKAPI_ATTR VkBool32 VKAPI_CALL WZDebugReportCallback(
	VkDebugReportFlagsEXT flags,
	VkDebugReportObjectTypeEXT objType,
	uint64_t srcObject,
	std::size_t location,
	int32_t msgCode,
	const char* pLayerPrefix,
	const char* pMsg,
	void* pUserData)
{
	std::stringstream buf;
	code_part part = LOG_3D;
	if (flags & VK_DEBUG_REPORT_ERROR_BIT_EXT) {
		buf << "ERROR: ";
		part = LOG_ERROR;
	}
	else if (flags & VK_DEBUG_REPORT_WARNING_BIT_EXT) {
		buf << "WARNING: ";
		part = LOG_INFO; // make sure these are logged for now (since neither LOG_3D nor LOG_WARN are enabled by default)
	}
	else if (flags & VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT) {
		buf << "PERF: ";
	}

	buf << "[" << pLayerPrefix << "] Code " << msgCode << " : " << pMsg;
	debugLogFromGfxCallback(part, "%s", buf.str().c_str());
	return false;
}

VKAPI_ATTR VkBool32 VKAPI_CALL WZDebugUtilsCallback(
	VkDebugUtilsMessageSeverityFlagBitsEXT           messageSeverity,
	VkDebugUtilsMessageTypeFlagsEXT                  messageTypes,
	const VkDebugUtilsMessengerCallbackDataEXT*      pCallbackData,
	void*                                            pUserData)
{
	std::stringstream buf;
	code_part part = LOG_3D;
	bool logFatal = false;
	if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
		buf << "ERROR: ";
		part = LOG_ERROR;
	}
	else if (messageSeverity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
		buf << "WARNING: ";
		part = LOG_INFO; // make sure these are logged for now (since neither LOG_3D nor LOG_WARN are enabled by default)
	}

	if (messageTypes & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) {
		buf << "[PERF] ";
	}
	else if (messageTypes & VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) {
		buf << "[VALIDATION] ";
		logFatal = true;
	}

	if (pCallbackData)
	{
		if (pCallbackData->pMessageIdName != nullptr)
		{
			buf << "[" << pCallbackData->pMessageIdName << "] ";
		}
		buf << "Code " << pCallbackData->messageIdNumber << " : ";
		if (pCallbackData->pMessage != nullptr)
		{
			buf << pCallbackData->pMessage;
		}
		else
		{
			buf << "< NULL MESSAGE? >";
		}

		if (pCallbackData->objectCount > 0)
		{
			buf << std::endl;
			for (uint32_t i = 0; i < pCallbackData->objectCount; ++i)
			{
				const auto& objectInfo = pCallbackData->pObjects[i];
				buf << "\t - [" << i << "]: " << vk::to_string(static_cast<vk::ObjectType>(objectInfo.objectType)) << " 0x" << std::hex << objectInfo.objectHandle << std::dec;
				if (objectInfo.pObjectName)
				{
					buf << " : \"" << objectInfo.pObjectName << "\"";
				}
				buf << std::endl;
			}
		}
	}
	else
	{
		buf << "< no callback data? >";
	}

	debugLogFromGfxCallback((logFatal) ? LOG_FATAL : part, "%s", buf.str().c_str());

	return VK_FALSE;
}

// MARK: VkPSO

static std::string vk_stage_path(const gfx_api::shader_program_desc& desc, gfx_api::shader_stage_kind kind)
{
	const gfx_api::shader_stage_file* stage = gfx_api::find_stage(desc, kind);
	if (stage == nullptr || stage->basename == nullptr)
	{
		return {};
	}
	return gfx_api::vk_spv_path(stage->basename);
}

std::vector<uint32_t> VkPSO::readShaderBuf(const std::string& name)
{
	auto fp = PHYSFS_openRead(name.c_str());
	debug(LOG_3D, "Reading...[directory: %s] %s", PHYSFS_getRealDir(name.c_str()), name.c_str());
	ASSERT_OR_RETURN({}, fp != nullptr, "Could not open %s", name.c_str());

	const auto filesize = PHYSFS_fileLength(fp);
	ASSERT_OR_RETURN(std::vector<uint32_t>(), filesize < static_cast<PHYSFS_sint64>(std::numeric_limits<PHYSFS_sint32>::max()), "\"%s\" filesize >= std::numeric_limits<PHYSFS_sint32>::max()", name.c_str());
	ASSERT_OR_RETURN(std::vector<uint32_t>(), static_cast<PHYSFS_uint64>(filesize) < static_cast<PHYSFS_uint64>(std::numeric_limits<size_t>::max()), "\"%s\" filesize >= std::numeric_limits<size_t>::max()", name.c_str());

	if (filesize % sizeof(uint32_t) != 0)
	{
		PHYSFS_close(fp);
		ASSERT(false, "\"%s\" filesize is not a multiple of 4", name.c_str());
		return {};
	}

	auto buffer = std::vector<uint32_t>(static_cast<size_t>(filesize / sizeof(uint32_t)));
	WZ_PHYSFS_readBytes(fp, buffer.data(), static_cast<PHYSFS_uint32>(filesize));
	PHYSFS_close(fp);

	return buffer;
}

vk::ShaderModule VkPSO::get_module(const std::string& name, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	const auto tmp = readShaderBuf(name);
	ASSERT_OR_RETURN(vk::ShaderModule(), tmp.size() > 0, "Failed to read shader: %s", name.c_str());
	return dev.createShaderModule(
		vk::ShaderModuleCreateInfo()
		.setCodeSize(tmp.size() * 4)
		.setPCode(tmp.data())
		, nullptr, vkDynLoader
	);
}

std::vector<vk::PipelineShaderStageCreateInfo> VkPSO::get_stages(const vk::ShaderModule& vertexModule, const vk::ShaderModule& tessControlModule, const vk::ShaderModule& tessEvalModule, const vk::ShaderModule& fragmentModule)
{
	std::vector<vk::PipelineShaderStageCreateInfo> stages;
	stages.push_back(
		vk::PipelineShaderStageCreateInfo()
			.setModule(vertexModule)
			.setPName("main")
			.setStage(vk::ShaderStageFlagBits::eVertex));
	if (tessControlModule)
	{
		stages.push_back(
			vk::PipelineShaderStageCreateInfo()
				.setModule(tessControlModule)
				.setPName("main")
				.setStage(vk::ShaderStageFlagBits::eTessellationControl));
	}
	if (tessEvalModule)
	{
		stages.push_back(
			vk::PipelineShaderStageCreateInfo()
				.setModule(tessEvalModule)
				.setPName("main")
				.setStage(vk::ShaderStageFlagBits::eTessellationEvaluation));
	}
	// NOTE: The fragment stage must be last (specialization constants are applied to stages.back())
	stages.push_back(
		vk::PipelineShaderStageCreateInfo()
			.setModule(fragmentModule)
			.setPName("main")
			.setStage(vk::ShaderStageFlagBits::eFragment));
	return stages;
}

std::array<vk::PipelineColorBlendAttachmentState, 1> VkPSO::to_vk(const REND_MODE& blend_state, const uint8_t& color_mask)
{
	vk::ColorComponentFlags vk_color_mask{};
	if (color_mask & 0x01) { vk_color_mask |= vk::ColorComponentFlagBits::eR; }
	if (color_mask & 0x02) { vk_color_mask |= vk::ColorComponentFlagBits::eG; }
	if (color_mask & 0x04) { vk_color_mask |= vk::ColorComponentFlagBits::eB; }
	if (color_mask & 0x08) { vk_color_mask |= vk::ColorComponentFlagBits::eA; }

	switch (blend_state)
	{
	case REND_ADDITIVE:
	{
		return std::array<vk::PipelineColorBlendAttachmentState, 1>{
			vk::PipelineColorBlendAttachmentState()
				.setBlendEnable(true)
				.setColorBlendOp(vk::BlendOp::eAdd)
				.setAlphaBlendOp(vk::BlendOp::eAdd)
				.setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
				.setSrcAlphaBlendFactor(vk::BlendFactor::eSrcAlpha)
				.setDstColorBlendFactor(vk::BlendFactor::eOne)
				.setDstAlphaBlendFactor(vk::BlendFactor::eOne)
				.setColorWriteMask(vk_color_mask)
		};
	}
	case REND_ALPHA:
	{
		return std::array<vk::PipelineColorBlendAttachmentState, 1>{
			vk::PipelineColorBlendAttachmentState()
				.setBlendEnable(true)
				.setColorBlendOp(vk::BlendOp::eAdd)
				.setAlphaBlendOp(vk::BlendOp::eAdd)
				.setSrcColorBlendFactor(vk::BlendFactor::eSrcAlpha)
				.setSrcAlphaBlendFactor(vk::BlendFactor::eSrcAlpha)
				.setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setColorWriteMask(vk_color_mask)
		};
	}
	case REND_PREMULTIPLIED:
	{
		return std::array<vk::PipelineColorBlendAttachmentState, 1>{
			vk::PipelineColorBlendAttachmentState()
				.setBlendEnable(true)
				.setColorBlendOp(vk::BlendOp::eAdd)
				.setAlphaBlendOp(vk::BlendOp::eAdd)
				.setSrcColorBlendFactor(vk::BlendFactor::eOne)
				.setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
				.setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setColorWriteMask(vk_color_mask)
		};
	}
	case REND_ACCUMULATE:
	{
		return std::array<vk::PipelineColorBlendAttachmentState, 1>{
			vk::PipelineColorBlendAttachmentState()
				.setBlendEnable(true)
				.setColorBlendOp(vk::BlendOp::eAdd)
				.setAlphaBlendOp(vk::BlendOp::eAdd)
				.setSrcColorBlendFactor(vk::BlendFactor::eOne)
				.setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
				.setDstColorBlendFactor(vk::BlendFactor::eOne)
				.setDstAlphaBlendFactor(vk::BlendFactor::eOne)
				.setColorWriteMask(vk_color_mask)
		};
	}
	case REND_MULTIPLICATIVE:
	{
		return std::array<vk::PipelineColorBlendAttachmentState, 1>{
			vk::PipelineColorBlendAttachmentState()
				.setBlendEnable(true)
				.setColorBlendOp(vk::BlendOp::eAdd)
				.setAlphaBlendOp(vk::BlendOp::eAdd)
				.setSrcColorBlendFactor(vk::BlendFactor::eDstColor)
				.setSrcAlphaBlendFactor(vk::BlendFactor::eDstAlpha)
				.setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setColorWriteMask(vk_color_mask)
		};
	}
	case REND_OPAQUE:
	{
		return std::array<vk::PipelineColorBlendAttachmentState, 1>{
			vk::PipelineColorBlendAttachmentState()
				.setBlendEnable(false)
				.setColorWriteMask(vk_color_mask)
		};
	}
	case REND_TEXT:
	{
		return std::array<vk::PipelineColorBlendAttachmentState, 1>{
			vk::PipelineColorBlendAttachmentState()
				.setBlendEnable(true)
				.setColorBlendOp(vk::BlendOp::eAdd)
				.setAlphaBlendOp(vk::BlendOp::eAdd)
				.setSrcColorBlendFactor(vk::BlendFactor::eOne)
				.setSrcAlphaBlendFactor(vk::BlendFactor::eOne)
				.setDstColorBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setDstAlphaBlendFactor(vk::BlendFactor::eOneMinusSrcAlpha)
				.setColorWriteMask(vk_color_mask)
		};
	}
	default:
		debug(LOG_FATAL, "Wrong alpha state");
	}
	debug(LOG_FATAL, "Unsupported blend_state");
	return std::array<vk::PipelineColorBlendAttachmentState, 1>{vk::PipelineColorBlendAttachmentState()};
}

vk::PipelineDepthStencilStateCreateInfo VkPSO::to_vk(DEPTH_MODE depth_mode, const gfx_api::stencil_mode& stencil)
{
	auto state = vk::PipelineDepthStencilStateCreateInfo();
	switch (stencil)
	{
	case gfx_api::stencil_mode::stencil_disabled:
		state.setStencilTestEnable(false);
		break;
	case gfx_api::stencil_mode::stencil_shadow_quad:
	{
		state.setStencilTestEnable(true);
		const auto stencil_mode = vk::StencilOpState()
			.setDepthFailOp(vk::StencilOp::eKeep)
			.setFailOp(vk::StencilOp::eKeep)
			.setPassOp(vk::StencilOp::eKeep)
			.setCompareOp(vk::CompareOp::eLess)
			.setReference(0)
			.setWriteMask(~0)
			.setCompareMask(~0);
		state.setFront(stencil_mode);
		state.setBack(stencil_mode);
		break;
	}
	case gfx_api::stencil_mode::stencil_shadow_silhouette:
	{
		state.setStencilTestEnable(true);
		state.setFront(vk::StencilOpState()
			.setDepthFailOp(vk::StencilOp::eKeep)
			.setFailOp(vk::StencilOp::eKeep)
			.setPassOp(vk::StencilOp::eIncrementAndWrap)
			.setCompareOp(vk::CompareOp::eAlways)
			.setReference(0)
			.setWriteMask(~0)
			.setCompareMask(~0));
		state.setBack(vk::StencilOpState()
			.setDepthFailOp(vk::StencilOp::eKeep)
			.setFailOp(vk::StencilOp::eKeep)
			.setPassOp(vk::StencilOp::eDecrementAndWrap)
			.setCompareOp(vk::CompareOp::eAlways)
			.setReference(0)
			.setWriteMask(~0)
			.setCompareMask(~0));
		break;
	}
	}

	switch (depth_mode)
	{
	case DEPTH_CMP_LEQ_WRT_ON:
	{
		return state
			.setDepthTestEnable(true)
			.setDepthWriteEnable(true)
			.setDepthCompareOp(vk::CompareOp::eLessOrEqual);
	}
	case DEPTH_CMP_LEQ_WRT_OFF:
	{
		return state
			.setDepthTestEnable(true)
			.setDepthWriteEnable(false)
			.setDepthCompareOp(vk::CompareOp::eLessOrEqual);
	}
	case DEPTH_CMP_ALWAYS_WRT_ON:
		return state
			.setDepthTestEnable(true)
			.setDepthWriteEnable(true)
			.setDepthCompareOp(vk::CompareOp::eAlways);
	case DEPTH_CMP_ALWAYS_WRT_OFF:
	{
		return state
			.setDepthTestEnable(false)
			.setDepthWriteEnable(false);
	}
	default:
		debug(LOG_FATAL, "Wrong depth mode");
	}
	// silence warning
	debug(LOG_FATAL, "Reached end of function");
	return state;
}

vk::PipelineRasterizationStateCreateInfo VkPSO::to_vk(const bool& offset, const gfx_api::cull_mode& cull)
{
	auto result = vk::PipelineRasterizationStateCreateInfo()
		.setLineWidth(1.f)
		.setPolygonMode(vk::PolygonMode::eFill);
	if (offset)
	{
		result = result.setDepthBiasEnable(true);
	}
	switch (cull)
	{
	case gfx_api::cull_mode::shadow_mapping:
	case gfx_api::cull_mode::back:
		result = result.setCullMode(vk::CullModeFlagBits::eBack)
			.setFrontFace(vk::FrontFace::eClockwise);
		break;
	case gfx_api::cull_mode::front:
		result = result.setCullMode(vk::CullModeFlagBits::eFront)
			.setFrontFace(vk::FrontFace::eClockwise);
		break;
	case gfx_api::cull_mode::none:
		result = result.setCullMode(vk::CullModeFlagBits::eNone)
			.setFrontFace(vk::FrontFace::eClockwise);
		break;
	}
	return result;
}

vk::Format VkPSO::to_vk(const gfx_api::vertex_attribute_type& type)
{
	switch (type)
	{
	case gfx_api::vertex_attribute_type::float4:
		return vk::Format::eR32G32B32A32Sfloat;
	case gfx_api::vertex_attribute_type::float3:
		return vk::Format::eR32G32B32Sfloat;
	case gfx_api::vertex_attribute_type::float2:
		return vk::Format::eR32G32Sfloat;
	case gfx_api::vertex_attribute_type::u8x4_uint:
		return vk::Format::eR8G8B8A8Uint;
	case gfx_api::vertex_attribute_type::u8x4_norm:
		return vk::Format::eR8G8B8A8Unorm;
	case gfx_api::vertex_attribute_type::int1:
		return vk::Format::eR32Sint;
	}
	debug(LOG_FATAL, "Unsupported vertex_attribute_type");
	return vk::Format::eUndefined;
}

vk::BorderColor VkPSO::to_vk(gfx_api::border_color border)
{
	switch (border)
	{
		case gfx_api::border_color::none:
		case gfx_api::border_color::transparent_black:
			return vk::BorderColor::eFloatTransparentBlack;
		case gfx_api::border_color::opaque_black:
			return vk::BorderColor::eFloatOpaqueBlack;
		case gfx_api::border_color::opaque_white:
			return vk::BorderColor::eFloatOpaqueWhite;
	}
	debug(LOG_FATAL, "Unsupported border_color");
	return vk::BorderColor::eFloatTransparentBlack;
}

vk::SamplerCreateInfo VkPSO::to_vk(const gfx_api::sampler_type& type, const gfx_api::pixel_format_target& target, gfx_api::border_color border, float maxSamplerAnisotropy)
{
	switch (type)
	{
	case gfx_api::sampler_type::bilinear:
		return vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eLinear)
			.setMagFilter(vk::Filter::eLinear)
			.setMipmapMode(vk::SamplerMipmapMode::eNearest)
			.setMaxAnisotropy(1.f)
			.setMinLod(0.f)
			.setMaxLod(0.f)
			.setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeW(vk::SamplerAddressMode::eClampToEdge);
	case gfx_api::sampler_type::bilinear_mip_clamped:
		return vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eLinear)
			.setMagFilter(vk::Filter::eLinear)
			.setMipmapMode(vk::SamplerMipmapMode::eNearest)
			.setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeW(vk::SamplerAddressMode::eClampToEdge)
			.setMinLod(0.f)
			.setMaxLod(VK_LOD_CLAMP_NONE)
			.setMaxAnisotropy(1.f)
			.setBorderColor(vk::BorderColor::eFloatTransparentBlack)
			.setUnnormalizedCoordinates(false)
			.setCompareEnable(false)
			.setCompareOp(vk::CompareOp::eNever);
	case gfx_api::sampler_type::bilinear_repeat:
		return vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eLinear)
			.setMagFilter(vk::Filter::eLinear)
			.setMipmapMode(vk::SamplerMipmapMode::eNearest)
			.setMaxAnisotropy(1.f)
			.setMinLod(0.f)
			.setMaxLod(0.f)
			.setAddressModeU(vk::SamplerAddressMode::eRepeat)
			.setAddressModeV(vk::SamplerAddressMode::eRepeat)
			.setAddressModeW(vk::SamplerAddressMode::eRepeat);
	case gfx_api::sampler_type::anisotropic:
	{
		vk::SamplerCreateInfo result = vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eLinear)
			.setMagFilter(vk::Filter::eLinear)
			.setMipmapMode(vk::SamplerMipmapMode::eLinear)
			.setMaxAnisotropy(std::min<float>(16.f, maxSamplerAnisotropy))
			.setAnisotropyEnable(true)
			.setMinLod(0.f)
			.setMaxLod(VK_LOD_CLAMP_NONE)
			.setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeW(vk::SamplerAddressMode::eClampToEdge);
		return result;
	}
	case gfx_api::sampler_type::anisotropic_repeat:
	{
		vk::SamplerCreateInfo result = vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eLinear)
			.setMagFilter(vk::Filter::eLinear)
			.setMipmapMode(vk::SamplerMipmapMode::eLinear)
			.setMaxAnisotropy(std::min<float>(16.f, maxSamplerAnisotropy))
			.setAnisotropyEnable(true)
			.setMinLod(0.f)
			.setMaxLod(VK_LOD_CLAMP_NONE)
			.setAddressModeU(vk::SamplerAddressMode::eRepeat)
			.setAddressModeV(vk::SamplerAddressMode::eRepeat)
			.setAddressModeW(vk::SamplerAddressMode::eRepeat);
		return result;
	}
	case gfx_api::sampler_type::nearest_clamped:
	case gfx_api::sampler_type::nearest_depth:
		return vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eNearest)
			.setMagFilter(vk::Filter::eNearest)
			.setMipmapMode(vk::SamplerMipmapMode::eNearest)
			.setMaxAnisotropy(1.f)
			.setMinLod(0.f)
			.setMaxLod(0.f)
			.setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
			.setAddressModeW(vk::SamplerAddressMode::eClampToEdge);
	case gfx_api::sampler_type::nearest_border:
	{
		vk::SamplerCreateInfo result = vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eNearest)
			.setMagFilter(vk::Filter::eNearest)
			.setMipmapMode(vk::SamplerMipmapMode::eNearest)
			.setMaxAnisotropy(1.f)
			.setMinLod(0.f)
			.setMaxLod(0.f)
			.setAddressModeU(vk::SamplerAddressMode::eClampToBorder)
			.setAddressModeV(vk::SamplerAddressMode::eClampToBorder)
			.setAddressModeW(vk::SamplerAddressMode::eClampToBorder)
			.setBorderColor(to_vk(border))
		;
		switch (target)
		{
			case gfx_api::pixel_format_target::depth_map:
				result.setCompareOp(vk::CompareOp::eLessOrEqual);
				result.setCompareEnable(true);
			default:
				break;
		}
		return result;
	}
	case gfx_api::sampler_type::bilinear_border:
	{
		vk::SamplerCreateInfo result = vk::SamplerCreateInfo()
			.setMinFilter(vk::Filter::eLinear)
			.setMagFilter(vk::Filter::eLinear)
			.setMipmapMode(vk::SamplerMipmapMode::eNearest)
			.setMaxAnisotropy(1.f)
			.setMinLod(0.f)
			.setMaxLod(0.f)
			.setAddressModeU(vk::SamplerAddressMode::eClampToBorder)
			.setAddressModeV(vk::SamplerAddressMode::eClampToBorder)
			.setAddressModeW(vk::SamplerAddressMode::eClampToBorder)
			.setBorderColor(to_vk(border))
		;
		switch (target)
		{
			case gfx_api::pixel_format_target::depth_map:
				result.setCompareOp(vk::CompareOp::eLessOrEqual);
				result.setCompareEnable(true);
			default:
				break;
		}
		return result;
	}
	}
	debug(LOG_FATAL, "Unsupported sampler_type");
	return vk::SamplerCreateInfo();
}

vk::PrimitiveTopology VkPSO::to_vk(const gfx_api::primitive_type& primitive)
{
	switch (primitive)
	{
	case gfx_api::primitive_type::lines:
		return vk::PrimitiveTopology::eLineList;
	case gfx_api::primitive_type::line_strip:
		return vk::PrimitiveTopology::eLineStrip;
	case gfx_api::primitive_type::triangles:
		return vk::PrimitiveTopology::eTriangleList;
	case gfx_api::primitive_type::triangle_strip:
		return vk::PrimitiveTopology::eTriangleStrip;
	case gfx_api::primitive_type::patch_list_4:
		return vk::PrimitiveTopology::ePatchList;
	// NOTE: triangle_fan is explicitly *NOT* supported, as it is not part of the Vulkan Portable Subset
	//       (And is not supported on portability layers, like Vulkan -> DX, or Vulkan -> Metal)
	//       See: https://www.khronos.org/vulkan/portability-initiative
	}
	debug(LOG_FATAL, "Unsupported primitive_type");
	return vk::PrimitiveTopology();
}

VkPSO::VkPSO(vk::Device _dev,
	const vk::PhysicalDeviceLimits& limits,
	const gfx_api::pipeline_create_info& createInfo,
	vk::RenderPass rp,
	const std::shared_ptr<VkhRenderPassCompat>& renderpass_compat,
	vk::SampleCountFlagBits rasterizationSamples,
	const WZ_vk::DispatchLoaderDynamic& _vkDynLoader,
	const VkRoot& _root
	) : dev(_dev), pVkDynLoader(&_vkDynLoader), renderpass_compat(renderpass_compat), root(&_root)
{
	const gfx_api::state_description& state_desc = createInfo.state_desc;
	const SHADER_MODE& shader_mode = createInfo.shader_mode;
	const gfx_api::primitive_type& primitive = createInfo.primitive;
	const std::vector<std::type_index>& uniform_blocks = createInfo.uniform_blocks;
	const std::vector<gfx_api::texture_input>& texture_desc = createInfo.texture_desc;
	const std::vector<gfx_api::vertex_buffer>& attribute_descriptions = createInfo.attribute_descriptions;

	const gfx_api::shader_program_desc& shaderInfo = gfx_api::shader_catalog(shader_mode);
	const bool hasTessStages = gfx_api::shader_has_tessellation(shaderInfo);
	ASSERT(!hasTessStages || root->supportsTessellationShaders(), "Tessellation pipeline requested without tessellation support (SHADER_MODE: %d)", (int)shader_mode);
	ASSERT((primitive == gfx_api::primitive_type::patch_list_4) == hasTessStages, "patch_list_4 topology and tessellation stages must be used together (SHADER_MODE: %d)", (int)shader_mode);

	auto layout_desc = std::vector<vk::DescriptorSetLayout>();
	uniformBlockTypes = uniform_blocks;

	for (size_t i = 0; i < uniform_blocks.size(); i++)
	{
		const auto cbuffer_layout_desc = std::array<vk::DescriptorSetLayoutBinding, 1>{
			vk::DescriptorSetLayoutBinding()
				.setBinding(0)
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eUniformBufferDynamic)
				.setStageFlags(vk::ShaderStageFlagBits::eAllGraphics)
		};
		auto set_layout = dev.createDescriptorSetLayout(
			vk::DescriptorSetLayoutCreateInfo()
				.setBindingCount(1)
				.setPBindings(cbuffer_layout_desc.data())
			, nullptr, *pVkDynLoader);
		cbuffer_set_layout.push_back(set_layout);
		layout_desc.push_back(set_layout);
	}

	// Build the minimal texture stage flags, so the texture only counts against the maxPerStageDescriptorSampledImages for required stages
	const auto textureStageFlags = [](gfx_api::shader_stage stage) {
		switch (stage)
		{
			case gfx_api::shader_stage::tessellation_evaluation: return vk::ShaderStageFlagBits::eTessellationEvaluation;
			case gfx_api::shader_stage::compute: return vk::ShaderStageFlagBits::eCompute;
			case gfx_api::shader_stage::vertex: return vk::ShaderStageFlagBits::eVertex;
			case gfx_api::shader_stage::fragment: break;
		}
		return vk::ShaderStageFlagBits::eFragment;
	};

	auto textures_layout_desc = std::vector<vk::DescriptorSetLayoutBinding>();
	samplers.reserve(texture_desc.size());
	for (const auto& texture : texture_desc)
	{
		samplers.emplace_back(dev.createSampler(to_vk(texture.sampler, texture.target, texture.border, root->physDeviceProps.limits.maxSamplerAnisotropy), nullptr, *pVkDynLoader));

		textures_layout_desc.emplace_back(
			vk::DescriptorSetLayoutBinding()
				.setBinding(static_cast<uint32_t>(texture.id))
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
				.setPImmutableSamplers(&samplers.back())
				.setStageFlags(textureStageFlags(texture.stage))
		);
	}
	// A pipeline that carries the place of the light grid reads the light arrays out of these, so its texture set needs them declared.
	// NOLIGHT pipelines carry it without reading them, which simply costs two descriptors they never sample.
	hasLightDataBindings = createInfo.readsLightData;
	if (hasLightDataBindings)
	{
		for (const auto& texture : texture_desc)
		{
			ASSERT(texture.id != lightDataStorageBinding && texture.id != lightIndexStorageBinding,
				"Texture id %zu collides with a light data binding", texture.id);
		}
		for (const uint32_t binding : {lightDataStorageBinding, lightIndexStorageBinding})
		{
			textures_layout_desc.emplace_back(
				vk::DescriptorSetLayoutBinding()
					.setBinding(binding)
					.setDescriptorCount(1)
					.setDescriptorType(vk::DescriptorType::eStorageBuffer)
					.setStageFlags(vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment)
			);
		}
	}

	textures_set_layout = dev.createDescriptorSetLayout(
		vk::DescriptorSetLayoutCreateInfo()
			.setBindingCount(static_cast<uint32_t>(textures_layout_desc.size()))
			.setPBindings(textures_layout_desc.data())
		, nullptr, *pVkDynLoader);
	textures_first_set = static_cast<uint32_t>(layout_desc.size()); // Store descriptor set index for textures
	layout_desc.push_back(textures_set_layout);


	const auto layoutCreateInfo = vk::PipelineLayoutCreateInfo()
		.setPSetLayouts(layout_desc.data())
		.setSetLayoutCount(static_cast<uint32_t>(layout_desc.size()));
	ASSERT(layoutCreateInfo.setLayoutCount <= limits.maxBoundDescriptorSets, "Pipeline layout set count (%" PRIu32") exceeds limits.maxBoundDescriptorSets (%" PRIu32")", layoutCreateInfo.setLayoutCount, limits.maxBoundDescriptorSets);
	layout = dev.createPipelineLayout(layoutCreateInfo, nullptr, *pVkDynLoader);

	const auto dynamicStates = std::array<vk::DynamicState, 3>{vk::DynamicState::eScissor, vk::DynamicState::eViewport, vk::DynamicState::eDepthBias};
	const auto multisampleState = vk::PipelineMultisampleStateCreateInfo()
		.setRasterizationSamples(rasterizationSamples);
	const auto dynamicS = vk::PipelineDynamicStateCreateInfo()
		.setDynamicStateCount(static_cast<uint32_t>(dynamicStates.size()))
		.setPDynamicStates(dynamicStates.data());
	const auto viewportState = vk::PipelineViewportStateCreateInfo()
		.setViewportCount(1)
		.setScissorCount(1);
	ASSERT(viewportState.viewportCount <= limits.maxViewports, "viewportCount (%" PRIu32") exceeds limits.maxViewports (%" PRIu32")", viewportState.viewportCount, limits.maxViewports);

	auto iassembly = vk::PipelineInputAssemblyStateCreateInfo()
		.setTopology(to_vk(primitive));
#ifdef WZ_OS_MAC
	// Silence MoltenVK warning: "Metal does not support disabling primitive restart"
	switch (primitive)
	{
	case gfx_api::primitive_type::line_strip:
	case gfx_api::primitive_type::triangle_strip:
		iassembly.setPrimitiveRestartEnable(vk::True);
		break;
	default:
		break;
	}
#endif

	uint32_t buffer_id = 0;
	std::vector<vk::VertexInputBindingDescription> buffers;
	std::vector<vk::VertexInputAttributeDescription> attributes;
	for (const auto& buffer : attribute_descriptions)
	{
		ASSERT(buffer.stride <= limits.maxVertexInputBindingStride, "buffer.stride (%zu) exceeds limits.maxVertexInputBindingStride (%" PRIu32")", buffer.stride, limits.maxVertexInputBindingStride);
		buffers.emplace_back(
			vk::VertexInputBindingDescription()
			.setBinding(buffer_id)
			.setStride(static_cast<uint32_t>(buffer.stride))
			.setInputRate((buffer.rate == gfx_api::vertex_attribute_input_rate::instance) ? vk::VertexInputRate::eInstance : vk::VertexInputRate::eVertex)
		);
		for (const auto& attribute : buffer.attributes)
		{
			ASSERT(attribute.offset <= limits.maxVertexInputAttributeOffset, "attribute.offset (%zu) exceeds limits.maxVertexInputAttributeOffset (%" PRIu32")", attribute.offset, limits.maxVertexInputAttributeOffset);
			attributes.emplace_back(
				vk::VertexInputAttributeDescription()
				.setBinding(buffer_id)
				.setFormat(to_vk(attribute.type))
				.setOffset(static_cast<uint32_t>(attribute.offset))
				.setLocation(static_cast<uint32_t>(attribute.id))
			);
		}
		buffer_id++;
	}
	ASSERT(buffers.size() <= limits.maxVertexInputBindings, "vertexBindingDescriptionCount (%zu) exceeds limits.maxVertexInputBindings (%" PRIu32")", buffers.size(), limits.maxVertexInputBindings);
	ASSERT(attributes.size() <= limits.maxVertexInputAttributes, "vertexAttributeDescriptionCount (%zu) exceeds limits.maxVertexInputAttributes (%" PRIu32")", attributes.size(), limits.maxVertexInputAttributes);

	const auto vertex_desc = vk::PipelineVertexInputStateCreateInfo()
		.setPVertexBindingDescriptions(buffers.data())
		.setVertexBindingDescriptionCount(static_cast<uint32_t>(buffers.size()))
		.setPVertexAttributeDescriptions(attributes.data())
		.setVertexAttributeDescriptionCount(static_cast<uint32_t>(attributes.size()));

	const auto color_blend_attachments = to_vk(state_desc.blend_state, state_desc.output_mask);
	const auto color_blend_state = vk::PipelineColorBlendStateCreateInfo()
		.setAttachmentCount(static_cast<uint32_t>(color_blend_attachments.size()))
		.setPAttachments(color_blend_attachments.data());

	const auto depthStencilState = to_vk(state_desc.depth_mode, state_desc.stencil);
	const auto rasterizationState = to_vk(state_desc.offset, state_desc.cull);
	const std::string vertexSpv = vk_stage_path(shaderInfo, gfx_api::shader_stage_kind::vertex);
	const std::string tessControlSpv = vk_stage_path(shaderInfo, gfx_api::shader_stage_kind::tess_control);
	const std::string tessEvalSpv = vk_stage_path(shaderInfo, gfx_api::shader_stage_kind::tess_eval);
	const std::string fragmentSpv = vk_stage_path(shaderInfo, gfx_api::shader_stage_kind::fragment);
	vertexShader = get_module(vertexSpv, *pVkDynLoader);
	if (!tessControlSpv.empty())
	{
		tessControlShader = get_module(tessControlSpv, *pVkDynLoader);
	}
	if (!tessEvalSpv.empty())
	{
		tessEvalShader = get_module(tessEvalSpv, *pVkDynLoader);
	}
	fragmentShader = get_module(fragmentSpv, *pVkDynLoader);
	auto pipelineStages = get_stages(vertexShader, tessControlShader, tessEvalShader, fragmentShader);

	std::vector<char> specializationConstantsDataBuffer;
	std::vector<vk::SpecializationMapEntry> specializationEntries;
	vk::SpecializationInfo spec_info = vk::SpecializationInfo();
	auto appendSpecializationConstant_uint32 = [&specializationConstantsDataBuffer, &specializationEntries](uint32_t constantID, uint32_t value) {
		size_t copyIdx = specializationConstantsDataBuffer.size();
		specializationConstantsDataBuffer.resize(specializationConstantsDataBuffer.size() + sizeof(uint32_t));
		memcpy(&specializationConstantsDataBuffer[copyIdx], &value, sizeof(uint32_t));
		specializationEntries.emplace_back(constantID, static_cast<uint32_t>(sizeof(char) * copyIdx), sizeof(uint32_t));
	};
	if (shaderInfo.spec_constants & gfx_api::spec_shadow_mode)
	{
		appendSpecializationConstant_uint32(1, root->shadowConstants.shadowMode);
		hasSpecializationConstant_ShadowConstants = true;
	}
	if (shaderInfo.spec_constants & gfx_api::spec_shadow_filter_size)
	{
		appendSpecializationConstant_uint32(2, root->shadowConstants.shadowFilterSize);
		hasSpecializationConstant_ShadowConstants = true;
	}
	if (shaderInfo.spec_constants & gfx_api::spec_shadow_cascades)
	{
		appendSpecializationConstant_uint32(3, root->shadowConstants.shadowCascadesCount);
		hasSpecializationConstant_ShadowConstants = true;
	}
	if (shaderInfo.spec_constants & gfx_api::spec_point_light_enabled)
	{
		appendSpecializationConstant_uint32(4, root->shadowConstants.pointLightMode());
		hasSpecializationConstant_PointLightConstants = true;
	}
	if (shaderInfo.spec_constants & gfx_api::spec_contact_shadows)
	{
		appendSpecializationConstant_uint32(5, static_cast<uint32_t>(root->shadowConstants.contactShadowsEnabled));
		hasSpecializationConstant_ShadowConstants = true;
	}
	if (!specializationEntries.empty())
	{
		// the fragment stage is always last in pipelineStages
		ASSERT(pipelineStages.back().pSpecializationInfo == nullptr, "get_stages unexpectedly set pSpecializationInfo - this will overwrite!");
		spec_info
			.setMapEntryCount(static_cast<uint32_t>(specializationEntries.size()))
			.setPMapEntries(specializationEntries.data())
			.setDataSize(static_cast<uint32_t>(specializationConstantsDataBuffer.size()))
			.setPData(specializationConstantsDataBuffer.data())
		;
		pipelineStages.back().setPSpecializationInfo(&spec_info);
	}

	const auto tessellationState = vk::PipelineTessellationStateCreateInfo()
		.setPatchControlPoints(4);

	const auto pso = vk::GraphicsPipelineCreateInfo()
		.setPColorBlendState(&color_blend_state)
		.setPDepthStencilState(&depthStencilState)
		.setPRasterizationState(&rasterizationState)
		.setPDynamicState(&dynamicS)
		.setPViewportState(&viewportState)
		.setLayout(layout)
		.setPStages(pipelineStages.data())
		.setStageCount(static_cast<uint32_t>(pipelineStages.size()))
		.setPTessellationState((hasTessStages) ? &tessellationState : nullptr)
		.setSubpass(0)
		.setPInputAssemblyState(&iassembly)
		.setPVertexInputState(&vertex_desc)
		.setPMultisampleState(&multisampleState)
		.setRenderPass(rp);

	vk::ResultValue<vk::Pipeline> result = dev.createGraphicsPipeline(vk::PipelineCache(), pso, nullptr, *pVkDynLoader);
	switch (result.result)
	{
		case vk::Result::eSuccess:
			object = std::move(result.value);
			break;
		default:
			WZ_THROW_VK_RESULT_EXCEPTION(result.result, "createGraphicsPipeline");
	}
}

VkPSO::~VkPSO()
{
	dev.destroyPipeline(object, nullptr, *pVkDynLoader);
	dev.destroyShaderModule(vertexShader, nullptr, *pVkDynLoader);
	if (tessControlShader)
	{
		dev.destroyShaderModule(tessControlShader, nullptr, *pVkDynLoader);
	}
	if (tessEvalShader)
	{
		dev.destroyShaderModule(tessEvalShader, nullptr, *pVkDynLoader);
	}
	dev.destroyShaderModule(fragmentShader, nullptr, *pVkDynLoader);
	dev.destroyPipelineLayout(layout, nullptr, *pVkDynLoader);
	dev.destroyDescriptorSetLayout(textures_set_layout, nullptr, *pVkDynLoader);
	for (auto & sampler : samplers)
	{
		dev.destroySampler(sampler, nullptr, *pVkDynLoader);
	}
	samplers.clear();
	for (auto& descSetLayout : cbuffer_set_layout)
	{
		dev.destroyDescriptorSetLayout(descSetLayout, nullptr, *pVkDynLoader);
	}
	cbuffer_set_layout.clear();
}

// MARK: VkBuf

VkBuf::VkBuf(vk::Device _dev, const gfx_api::buffer::usage& usage, const VkRoot& root, const std::string& debugName)
: dev(_dev), usage(usage), buffer_size(0), debugName(debugName), root(&root)
{
	// no-op
}

inline vk::BufferUsageFlags to_vk(const gfx_api::buffer::usage& usage)
{
	switch (usage)
	{
		case gfx_api::buffer::usage::vertex_buffer:
			return vk::BufferUsageFlagBits::eVertexBuffer;
		case gfx_api::buffer::usage::index_buffer:
			return vk::BufferUsageFlagBits::eIndexBuffer;
		case gfx_api::buffer::usage::storage_buffer:
			return vk::BufferUsageFlagBits::eStorageBuffer;
	}
	return vk::BufferUsageFlags(); // silence warning
}

void VkBuf::allocateBufferObject(const std::size_t& size)
{
	if (buffer_size == size)
	{
		return;
	}

	buffering_mechanism::get_current_resources().buffer_to_delete.emplace_back(std::move(object));
	buffering_mechanism::get_current_resources().vmamemory_to_free.push_back(allocation);

	auto bufferCreateInfo = vk::BufferCreateInfo()
		.setSize(size)
		.setUsage(to_vk(usage) | vk::BufferUsageFlagBits::eTransferDst);

	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

	vk::Result result = static_cast<vk::Result>(vmaCreateBuffer(root->allocator, reinterpret_cast<const VkBufferCreateInfo*>( &bufferCreateInfo ), &allocInfo, reinterpret_cast<VkBuffer*>( &object ), &allocation, nullptr));
	if (result != vk::Result::eSuccess)
	{
		// Failed to allocate memory!
		WZ_THROW_VK_RESULT_EXCEPTION( result, "vmaCreateBuffer" );
	}

	if (root->debugUtilsExtEnabled)
	{
		vk::DebugUtilsObjectNameInfoEXT objectNameInfo;
		objectNameInfo.setObjectType(vk::ObjectType::eBuffer);
		objectNameInfo.setObjectHandle(uint64_t(static_cast<VkBuffer>(object)));
		objectNameInfo.setPObjectName(debugName.c_str());
		root->dev.setDebugUtilsObjectNameEXT(objectNameInfo, root->vkDynLoader);
	}

	buffer_size = size;
}

VkBuf::~VkBuf()
{
	// All buffers must be properly released before gfx_api::context::shutdown()
	if (buffering_mechanism::isInitialized())
	{
		buffering_mechanism::get_current_resources().buffer_to_delete.emplace_back(std::move(object));
		buffering_mechanism::get_current_resources().vmamemory_to_free.push_back(allocation);
	}
//	else
//	{
//		// ~VkBuf called too late! - probably after gfx_api::context::shutdown()
//	}
}

void VkBuf::upload(const size_t & size, const void * data)
{
	ASSERT(size > 0, "Attempt to upload buffer of size 0");
	allocateBufferObject(size);
	if (data)
	{
		update(0, size, data);
	}
}

void VkBuf::update(const size_t & start, const size_t & size, const void * data, const update_flag flag)
{
	size_t current_FrameNum = gfx_api::context::get().current_FrameNum();
#if defined(DEBUG)
	ASSERT(flag == update_flag::non_overlapping_updates_promise || (lastUploaded_FrameNum != current_FrameNum), "Attempt to upload to buffer more than once per frame");
#endif

	ASSERT(start < buffer_size, "Starting offset (%zu) is past end of buffer (length: %zu)", start, buffer_size);
	ASSERT(start + size <= buffer_size, "Attempt to write past end of buffer");
	if (size == 0)
	{
		debug(LOG_WARNING, "Attempt to update buffer with 0 bytes of new data");
		return;
	}

	auto& frameResources = buffering_mechanism::get_current_resources();
	auto transfer = root->transferRecorder();

	if (lastUploaded_FrameNum != current_FrameNum)
	{
		// First upload this frame - add barrier to ensure that any reads/writes from prior frames are finished
		const auto bufferMemoryBarrier_BeforeCopy = std::array<vk::BufferMemoryBarrier, 1> {
			vk::BufferMemoryBarrier()
				.setSrcAccessMask(vk::AccessFlagBits::eVertexAttributeRead
					| vk::AccessFlagBits::eTransferWrite
					| vk::AccessFlagBits::eShaderRead
					| vk::AccessFlagBits::eShaderWrite)
				.setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
				.setBuffer(object)
				.setOffset(0)
				.setSize(vk::WholeSize)
		};

		transfer.pipelineBarrier(
			vk::PipelineStageFlagBits::eVertexInput
				| vk::PipelineStageFlagBits::eTransfer
				| vk::PipelineStageFlagBits::eComputeShader,
			vk::PipelineStageFlagBits::eTransfer,
			vk::DependencyFlags(), nullptr, bufferMemoryBarrier_BeforeCopy, nullptr);
	}
	else
	{
		// Same frame, same buffer — explicit transfer WAW barrier (sync2 validation).
		const auto bufferMemoryBarrier_WAW = std::array<vk::BufferMemoryBarrier, 1> {
			vk::BufferMemoryBarrier()
				.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite
					| vk::AccessFlagBits::eShaderRead
					| vk::AccessFlagBits::eShaderWrite)
				.setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
				.setBuffer(object)
				.setOffset(start)
				.setSize(size)
		};

		transfer.pipelineBarrier(
			vk::PipelineStageFlagBits::eTransfer | vk::PipelineStageFlagBits::eComputeShader,
			vk::PipelineStageFlagBits::eTransfer,
			vk::DependencyFlags(), nullptr, bufferMemoryBarrier_WAW, nullptr);
	}

	const auto stagingMemory = frameResources.stagingBufferAllocator.alloc(static_cast<uint32_t>(size), 2);
	const auto mappedMem = frameResources.stagingBufferAllocator.mapMemory(stagingMemory);
	ASSERT(mappedMem != nullptr, "Failed to map memory");
	memcpy(mappedMem, data, size);
	frameResources.stagingBufferAllocator.unmapMemory(stagingMemory);
	const auto copyRegions = std::array<vk::BufferCopy, 1> { vk::BufferCopy(stagingMemory.offset, start, size) };
	transfer.copyBuffer(stagingMemory.buffer, object, copyRegions);

	lastUploaded_FrameNum = current_FrameNum;
}

size_t VkBuf::current_buffer_size()
{
	return buffer_size;
}

void VkBuf::bind() {}

// MARK: Texture upload synchronization

// Source scope of the barrier before a texture upload's copy
struct TextureUploadSourceScope
{
	vk::PipelineStageFlags stages;
	vk::AccessFlags access;
};

// `hasContents`: the texels already hold uploaded data
static TextureUploadSourceScope textureUploadSourceScope(const VkRoot& root, bool hasContents)
{
	if (!hasContents)
	{
		// Never written or read, so nothing to wait for
		return {vk::PipelineStageFlagBits::eTopOfPipe, vk::AccessFlags()};
	}
	// The copy overwrites texels that may still be
	// - read by earlier draws (ex. the previous frame, still in flight), which needs an execution dependency
	// - written by an earlier copy, which also needs that write made available
	return {root.textureSamplingStages() | vk::PipelineStageFlagBits::eTransfer, vk::AccessFlagBits::eTransferWrite};
}

// MARK: VkTexture

size_t VkTexture::format_size(const gfx_api::pixel_format& format)
{
	switch (format)
	{
		case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
		case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8:
			return 4;
		case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8:
			return 4;
		case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8:
		case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8:
			return 3;
		case gfx_api::pixel_format::FORMAT_RG8_UNORM:
			return 2;
		case gfx_api::pixel_format::FORMAT_R8_UNORM:
			return 1;
		case gfx_api::pixel_format::FORMAT_R16_UNORM:
			return 1;
		case gfx_api::pixel_format::FORMAT_RG16_UNORM:
			return 2;
		// compressed formats
		case gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM:
		case gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB:
			return 3;
		case gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM:
		case gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM:
			return 4;
		default:
			return 4;
	}
	return 4; // silence warning
}

size_t VkTexture::format_size(const vk::Format& format)
{
	switch (format)
	{
	case vk::Format::eR8Unorm: return sizeof(uint8_t);
	case vk::Format::eR16Unorm: return sizeof(uint16_t);
	case vk::Format::eR16G16Unorm: return 2 * sizeof(uint16_t);
	case vk::Format::eR8G8Unorm: return 2 * sizeof(uint8_t);
	case vk::Format::eR8G8B8Unorm: return 3 * sizeof(uint8_t);
	case vk::Format::eB8G8R8A8Unorm:
	case vk::Format::eR8G8B8A8Unorm: return 4 * sizeof(uint8_t);
	default:
			debug(LOG_FATAL, "Unhandled format: %d", (int)format);
	}
	throw;
}

VkTexture::VkTexture(const VkRoot& root, const std::size_t& mipmap_count, const std::size_t& width, const std::size_t& height, const gfx_api::pixel_format& _internal_format, const std::string& filename)
	: dev(root.dev), internal_format(_internal_format), mipmap_levels(mipmap_count), tex_width(width), tex_height(height), mipLevelInitialized(mipmap_count, false), root(&root)
{
	ASSERT(width > 0 && height > 0, "0 width/height textures are unsupported");
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "width (%zu) exceeds uint32_t max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "height (%zu) exceeds uint32_t max", height);
	ASSERT(mipmap_count <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "mipmap_count (%zu) exceeds uint32_t max", mipmap_count);
	ASSERT(mipmap_count > 0, "mipmap_count must be > 0");

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugName = filename;
#endif

	vk::Format internal_vk_format = root.get_format(_internal_format);

	auto imageCreateInfo = vk::ImageCreateInfo()
	.setArrayLayers(1)
	.setExtent(vk::Extent3D(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1))
	.setImageType(vk::ImageType::e2D)
	.setMipLevels(static_cast<uint32_t>(mipmap_count))
	.setTiling(vk::ImageTiling::eOptimal)
	.setFormat(internal_vk_format)
	.setUsage(vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled)
	.setInitialLayout(vk::ImageLayout::eUndefined)
	.setSamples(vk::SampleCountFlagBits::e1)
	.setSharingMode(vk::SharingMode::eExclusive);

	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

	vk::Result result = static_cast<vk::Result>(vmaCreateImage(root.allocator, reinterpret_cast<const VkImageCreateInfo*>( &imageCreateInfo ), &allocInfo, reinterpret_cast<VkImage*>( &object ), &allocation, nullptr));
	if (result != vk::Result::eSuccess)
	{
		// Failed to allocate memory!
		WZ_THROW_VK_RESULT_EXCEPTION( result, "vmaCreateImage" );
	}

	if (root.debugUtilsExtEnabled)
	{
		vk::DebugUtilsObjectNameInfoEXT objectNameInfo;
		objectNameInfo.setObjectType(vk::ObjectType::eImage);
		objectNameInfo.setObjectHandle(uint64_t(static_cast<VkImage>(object)));
		objectNameInfo.setPObjectName(filename.c_str());
		root.dev.setDebugUtilsObjectNameEXT(objectNameInfo, root.vkDynLoader);
	}
	vmaSetAllocationName(root.allocator, allocation, filename.c_str());

	const auto imageViewCreateInfo = vk::ImageViewCreateInfo()
		.setImage(object)
		.setViewType(vk::ImageViewType::e2D)
		.setFormat(internal_vk_format)
		.setComponents(vk::ComponentMapping())
		.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, static_cast<uint32_t>(mipmap_count), 0, 1));

	view = dev.createImageViewUnique(imageViewCreateInfo, nullptr, root.vkDynLoader);

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugLiveTextures.insert(this);
#endif
}

VkDepthMapImage::VkDepthMapImage(const VkRoot& root, const std::size_t& _layer_count, const std::size_t& size, vk::Format _depthMapFormat, const std::string& filename)
	: dev(root.dev), layer_count(_layer_count), depthMapFormat(_depthMapFormat), mapSize(static_cast<uint32_t>(size))
{
	ASSERT(size > 0, "0 width/height textures are unsupported");
	ASSERT(size <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "width (%zu) exceeds uint32_t max", size);

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugName = filename;
#endif

	auto imageCreateInfo = vk::ImageCreateInfo()
		.setFormat(_depthMapFormat)
		.setArrayLayers(static_cast<uint32_t>(layer_count))
		.setExtent(vk::Extent3D(static_cast<uint32_t>(size), static_cast<uint32_t>(size), 1))
		.setImageType(vk::ImageType::e2D)
		.setMipLevels(1)
		.setSamples(vk::SampleCountFlagBits::e1)
		.setTiling(vk::ImageTiling::eOptimal)
		.setUsage(vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled)
		.setSharingMode(vk::SharingMode::eExclusive);

	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

	vk::Result result = static_cast<vk::Result>(vmaCreateImage(root.allocator, reinterpret_cast<const VkImageCreateInfo*>( &imageCreateInfo ), &allocInfo, reinterpret_cast<VkImage*>( &object ), &allocation, nullptr));
	if (result != vk::Result::eSuccess)
	{
		// Failed to allocate memory!
		WZ_THROW_VK_RESULT_EXCEPTION( result, "vmaCreateImage" );
	}

	if (root.debugUtilsExtEnabled)
	{
		vk::DebugUtilsObjectNameInfoEXT objectNameInfo;
		objectNameInfo.setObjectType(vk::ObjectType::eImage);
		objectNameInfo.setObjectHandle(uint64_t(static_cast<VkImage>(object)));
		objectNameInfo.setPObjectName(filename.c_str());
		root.dev.setDebugUtilsObjectNameEXT(objectNameInfo, root.vkDynLoader);
	}
	vmaSetAllocationName(root.allocator, allocation, filename.c_str());

	const auto imageViewCreateInfo = vk::ImageViewCreateInfo()
		.setImage(object)
		.setViewType(vk::ImageViewType::e2DArray)
		.setFormat(_depthMapFormat)
		.setComponents(vk::ComponentMapping())
		.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eDepth, 0, 1, 0, static_cast<uint32_t>(layer_count)));

	view = dev.createImageViewUnique(imageViewCreateInfo, nullptr, root.vkDynLoader);
}

VkDepthMapImage::~VkDepthMapImage()
{
	// All textures must be properly released before gfx_api::context::shutdown()
	if (buffering_mechanism::isInitialized())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		if (view)
		{
			frameResources.image_view_to_delete.emplace_back(std::move(view));
		}
		if (object != vk::Image())
		{
			frameResources.image_to_delete.emplace_back(std::move(object));
		}
		if (allocation != VK_NULL_HANDLE)
		{
			frameResources.vmamemory_to_free.push_back(allocation);
		}
	}
	else
	{
		// ~VkTexture called too late! - probably after gfx_api::context::shutdown()
		view.release(); // Can't properly destroy this VK object now, but call release() to ensure that vk::Device::destroy isn't called after the device is no longer available
	}
}

void VkDepthMapImage::destroy(vk::Device _dev, const VmaAllocator& allocator, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	if (buffering_mechanism::isInitialized())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		frameResources.image_view_to_delete.emplace_back(std::move(view));
		frameResources.image_to_delete.emplace_back(std::move(object));
		object = vk::Image();
		frameResources.vmamemory_to_free.push_back(allocation);
		allocation = VK_NULL_HANDLE;
	}
	else
	{
		view.reset();
		_dev.destroyImage(object, nullptr, vkDynLoader);
		object = vk::Image();
		vmaFreeMemory(allocator, allocation);
		allocation = VK_NULL_HANDLE;
	}
}

void VkDepthMapImage::bind() { }

bool VkDepthMapImage::isArray() const
{
	return layer_count > 1;
}

size_t VkDepthMapImage::backend_internal_value() const
{
	return static_cast<size_t>(VulkanBackendInternalTextureType::DepthMap);
}

VkTexture::~VkTexture()
{
	// All textures must be properly released before gfx_api::context::shutdown()
	if (buffering_mechanism::isInitialized())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		frameResources.image_view_to_delete.emplace_back(std::move(view));
		frameResources.image_to_delete.emplace_back(std::move(object));
		object = vk::Image();
		frameResources.vmamemory_to_free.push_back(allocation);
		allocation = VK_NULL_HANDLE;
	}
	else
	{
		// ~VkTexture called too late! - probably after gfx_api::context::shutdown()
		view.release(); // Can't properly destroy this VK object now, but call release() to ensure that vk::Device::destroy isn't called after the device is no longer available
	}

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugLiveTextures.erase(this);
#endif
}

void VkTexture::bind() {}

bool VkTexture::upload_internal(const std::size_t& mip_level, const std::size_t& offset_x, const std::size_t& offset_y, const iV_BaseImage& image)
{
	ASSERT_OR_RETURN(false, image.data() != nullptr, "Attempt to upload image without data");
	ASSERT_OR_RETURN(false, gfx_api::format_bytes_compatible(image.pixel_format(), internal_format), "Uploading image to texture with different format");
	size_t width = image.width();
	size_t height = image.height();
	ASSERT(width > 0 && height > 0, "Attempt to upload texture with width or height of 0 (width: %zu, height: %zu)", width, height);

	ASSERT_OR_RETURN(false, mip_level < mipLevelInitialized.size(), "mip_level (%zu) out of range (mip levels: %zu)", mip_level, mipLevelInitialized.size());
	ASSERT(offset_x <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "offset_x (%zu) exceeds uint32_t max", offset_x);
	ASSERT(offset_y <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "offset_y (%zu) exceeds uint32_t max", offset_y);
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "width (%zu) exceeds uint32_t max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "height (%zu) exceeds uint32_t max", height);

	size_t dynamicAlignment = std::max(0x4 * format_size(internal_format), static_cast<size_t>(root->physDeviceProps.limits.optimalBufferCopyOffsetAlignment));
	auto& frameResources = buffering_mechanism::get_current_resources();
	const size_t stagingBufferSize = image.data_size();
	ASSERT(stagingBufferSize <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "stagingBufferSize (%zu) exceeds uint32_t max", stagingBufferSize);
	const auto stagingMemory = frameResources.stagingBufferAllocator.alloc(static_cast<uint32_t>(stagingBufferSize), static_cast<uint32_t>(dynamicAlignment));

	auto* mappedMem = reinterpret_cast<uint8_t*>(frameResources.stagingBufferAllocator.mapMemory(stagingMemory));
	ASSERT_OR_RETURN(false, mappedMem != nullptr, "Failed to map memory");

	memcpy(mappedMem, image.data(), image.data_size());

	frameResources.stagingBufferAllocator.unmapMemory(stagingMemory);

	// Transitioning from eUndefined may discard the level's contents,
	// which is only fine when the upload overwrites all of it
	const size_t mipWidth = std::max<size_t>(tex_width >> mip_level, 1);
	const size_t mipHeight = std::max<size_t>(tex_height >> mip_level, 1);
	const bool overwritesWholeLevel = (offset_x == 0) && (offset_y == 0) && (width >= mipWidth) && (height >= mipHeight);
	const vk::ImageLayout oldLayout = (mipLevelInitialized[mip_level] && !overwritesWholeLevel) ? vk::ImageLayout::eShaderReadOnlyOptimal : vk::ImageLayout::eUndefined;

	const TextureUploadSourceScope srcScope = textureUploadSourceScope(*root, mipLevelInitialized[mip_level]);

	auto transfer = root->transferRecorder();
	const auto imageMemoryBarriers_BeforeCopy = std::array<vk::ImageMemoryBarrier, 1> {
		vk::ImageMemoryBarrier()
			.setImage(object)
			.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, static_cast<uint32_t>(mip_level), 1, 0, 1))
			.setOldLayout(oldLayout)
			.setSrcAccessMask(srcScope.access)
			.setNewLayout(vk::ImageLayout::eTransferDstOptimal)
			.setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
	};
	transfer.pipelineBarrier(srcScope.stages, vk::PipelineStageFlagBits::eTransfer,
		vk::DependencyFlags(), nullptr, nullptr, imageMemoryBarriers_BeforeCopy);
	const auto bufferImageCopyRegions = std::array<vk::BufferImageCopy, 1> {
		vk::BufferImageCopy()
			.setBufferOffset(stagingMemory.offset)
			.setBufferImageHeight(static_cast<uint32_t>(image.bufferImageHeight()))
			.setBufferRowLength(static_cast<uint32_t>(image.bufferRowLength()))
			.setImageOffset(vk::Offset3D(static_cast<uint32_t>(offset_x), static_cast<uint32_t>(offset_y), 0))
			.setImageSubresource(vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor, static_cast<uint32_t>(mip_level), 0, 1))
			.setImageExtent(vk::Extent3D(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1))
	};
	transfer.copyBufferToImage(stagingMemory.buffer, object, vk::ImageLayout::eTransferDstOptimal, bufferImageCopyRegions);
	const auto imageMemoryBarriers_AfterCopy = std::array<vk::ImageMemoryBarrier, 1> {
		vk::ImageMemoryBarrier()
			.setImage(object)
			.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, static_cast<uint32_t>(mip_level), 1, 0, 1))
			.setOldLayout(vk::ImageLayout::eTransferDstOptimal)
			.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
			.setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
			.setDstAccessMask(vk::AccessFlagBits::eShaderRead)
	};
	transfer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, root->textureSamplingStages(),
		vk::DependencyFlags(), nullptr, nullptr, imageMemoryBarriers_AfterCopy);
	mipLevelInitialized[mip_level] = true;

	return true;
}

bool VkTexture::upload(const size_t& mip_level, const iV_BaseImage& image)
{
	return upload_internal(mip_level, 0, 0, image);
}

bool VkTexture::upload_sub(const size_t& mip_level, const size_t& offset_x, const size_t& offset_y, const iV_BaseImage& image)
{
	return upload_internal(mip_level, offset_x, offset_y, image);
}

unsigned VkTexture::id() { return 0; }

gfx_api::texture2dDimensions VkTexture::get_dimensions() const
{
	return {tex_width, tex_height};
}

size_t VkTexture::backend_internal_value() const
{
	return static_cast<size_t>(VulkanBackendInternalTextureType::Texture);
}

// MARK: VkRenderedImage

VkRenderedImage::VkRenderedImage(const VkRoot& root, size_t width, size_t height, vk::Format _imageFormat, const std::string& filename, vk::ImageUsageFlags usage)
	: dev(root.dev)
	, imageFormat(_imageFormat)
	, width(static_cast<uint32_t>(width))
	, height(static_cast<uint32_t>(height))
{
	ASSERT(width > 0 && height > 0, "0 width/height textures are unsupported");
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "width (%zu) exceeds uint32_t max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "height (%zu) exceeds uint32_t max", height);

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugName = filename;
#endif

	auto imageCreateInfo = vk::ImageCreateInfo()
	.setArrayLayers(1)
	.setExtent(vk::Extent3D(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1))
	.setImageType(vk::ImageType::e2D)
	.setMipLevels(1)
	.setTiling(vk::ImageTiling::eOptimal)
	.setFormat(_imageFormat)
	.setUsage(usage)
	.setInitialLayout(vk::ImageLayout::eUndefined)
	.setSamples(vk::SampleCountFlagBits::e1)
	.setSharingMode(vk::SharingMode::eExclusive);

	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

	vk::Result result = static_cast<vk::Result>(vmaCreateImage(root.allocator, reinterpret_cast<const VkImageCreateInfo*>( &imageCreateInfo ), &allocInfo, reinterpret_cast<VkImage*>( &object ), &allocation, nullptr));
	if (result != vk::Result::eSuccess)
	{
		// Failed to allocate memory!
		WZ_THROW_VK_RESULT_EXCEPTION( result, "vmaCreateImage" );
	}

	if (root.debugUtilsExtEnabled)
	{
		vk::DebugUtilsObjectNameInfoEXT objectNameInfo;
		objectNameInfo.setObjectType(vk::ObjectType::eImage);
		objectNameInfo.setObjectHandle(uint64_t(static_cast<VkImage>(object)));
		objectNameInfo.setPObjectName(filename.c_str());
		root.dev.setDebugUtilsObjectNameEXT(objectNameInfo, root.vkDynLoader);
	}
	vmaSetAllocationName(root.allocator, allocation, filename.c_str());

	const auto imageViewCreateInfo = vk::ImageViewCreateInfo()
		.setImage(object)
		.setViewType(vk::ImageViewType::e2D)
		.setFormat(_imageFormat)
		.setComponents(vk::ComponentMapping())
		.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));

	view = dev.createImageViewUnique(imageViewCreateInfo, nullptr, root.vkDynLoader);

}

VkRenderedImage::~VkRenderedImage()
{
	// All textures must be properly released before gfx_api::context::shutdown()
	if (buffering_mechanism::isInitialized())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		if (view)
		{
			frameResources.image_view_to_delete.emplace_back(std::move(view));
		}
		if (object != vk::Image())
		{
			frameResources.image_to_delete.emplace_back(std::move(object));
		}
		if (allocation != VK_NULL_HANDLE)
		{
			frameResources.vmamemory_to_free.push_back(allocation);
		}
	}
	else
	{
		// ~VkTexture called too late! - probably after gfx_api::context::shutdown()
		view.release(); // Can't properly destroy this VK object now, but call release() to ensure that vk::Device::destroy isn't called after the device is no longer available
	}
}

void VkRenderedImage::destroy(vk::Device _dev, const VmaAllocator& allocator, const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	if (buffering_mechanism::isInitialized())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		frameResources.image_view_to_delete.emplace_back(std::move(view));
		frameResources.image_to_delete.emplace_back(std::move(object));
		object = vk::Image();
		frameResources.vmamemory_to_free.push_back(allocation);
		allocation = VK_NULL_HANDLE;
	}
	else
	{
		view.reset();
		_dev.destroyImage(object, nullptr, vkDynLoader);
		object = vk::Image();
		vmaFreeMemory(allocator, allocation);
		allocation = VK_NULL_HANDLE;
	}
}

void VkRenderedImage::bind() { }

bool VkRenderedImage::upload(const size_t&, const iV_BaseImage&)
{
	return false;
}

bool VkRenderedImage::upload_sub(const size_t&, const size_t&, const size_t&, const iV_BaseImage&)
{
	return false;
}

unsigned VkRenderedImage::id()
{
	return 0;
}

gfx_api::texture2dDimensions VkRenderedImage::get_dimensions() const
{
	return { width, height };
}

bool VkRenderedImage::isDepthFormat() const
{
	return static_cast<bool>(vkImageAspectForFormat(imageFormat) & vk::ImageAspectFlagBits::eDepth);
}

bool VkAttachmentImage::isDepthFormat() const
{
	return static_cast<bool>(vkImageAspectForFormat(imageFormat) & vk::ImageAspectFlagBits::eDepth);
}

bool VkRenderedImage::isArray() const
{
	return false;
}

size_t VkRenderedImage::backend_internal_value() const
{
	return static_cast<size_t>(VulkanBackendInternalTextureType::RenderedImage);
}

// MARK: VkAttachmentImage

VkAttachmentImage::VkAttachmentImage(vk::Image _image, vk::ImageView _view, vk::Format format, uint32_t w, uint32_t h,
	vk::SampleCountFlagBits sampleCount, const std::string& filename)
	: image(_image)
	, view(_view)
	, imageFormat(format)
	, width(w)
	, height(h)
	, samples(sampleCount)
{
#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugName = filename;
#endif
}

VkAttachmentImage::~VkAttachmentImage() = default;

void VkAttachmentImage::bind() { }

size_t VkAttachmentImage::backend_internal_value() const
{
	return static_cast<size_t>(VulkanBackendInternalTextureType::AttachmentImage);
}

// MARK: VkSwapchainColorSurface

VkSwapchainColorSurface::VkSwapchainColorSurface(const VkRoot& rootRef, vk::Format format)
	: root(rootRef)
	, imageFormat(format)
{
}

VkSwapchainColorSurface::~VkSwapchainColorSurface() = default;

void VkSwapchainColorSurface::bind() { }

size_t VkSwapchainColorSurface::backend_internal_value() const
{
	return static_cast<size_t>(VulkanBackendInternalTextureType::SwapchainColorSurface);
}

// MARK: VkSwapchainDepthSurface

VkSwapchainDepthSurface::VkSwapchainDepthSurface(const VkRoot& rootRef, vk::Format format,
	vk::SampleCountFlagBits sampleCount)
	: root(rootRef)
	, imageFormat(format)
	, samples(sampleCount)
{
}

VkSwapchainDepthSurface::~VkSwapchainDepthSurface() = default;

void VkSwapchainDepthSurface::bind() { }

size_t VkSwapchainDepthSurface::backend_internal_value() const
{
	return static_cast<size_t>(VulkanBackendInternalTextureType::SwapchainDepthSurface);
}

// MARK: VkTextureArray

VkTextureArray::VkTextureArray(const VkRoot& root, size_t mipmap_count, size_t layer_count, size_t width, size_t height, gfx_api::pixel_format internal_pixel_format, const std::string& filename)
	: dev(root.dev), internal_format(internal_pixel_format), mipmap_levels(mipmap_count), layer_count(layer_count), texWidth(width), texHeight(height), root(&root)
{
	ASSERT(layer_count > 0 && width > 0 && height > 0, "0 layers/width/height textures are unsupported");
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "width (%zu) exceeds uint32_t max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "height (%zu) exceeds uint32_t max", height);
	ASSERT(mipmap_count <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "mipmap_count (%zu) exceeds uint32_t max", mipmap_count);
	ASSERT(mipmap_count > 0, "mipmap_count must be > 0");

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	debugName = filename;
#endif
	vk::Format internal_vk_format = root.get_format(internal_pixel_format);

	auto imageCreateInfo = vk::ImageCreateInfo()
	.setArrayLayers(static_cast<uint32_t>(layer_count))
	.setExtent(vk::Extent3D(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1))
	.setImageType(vk::ImageType::e2D)
	.setMipLevels(static_cast<uint32_t>(mipmap_count))
	.setTiling(vk::ImageTiling::eOptimal)
	.setFormat(internal_vk_format)
	.setUsage(vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled)
	.setInitialLayout(vk::ImageLayout::eUndefined)
	.setSamples(vk::SampleCountFlagBits::e1)
	.setSharingMode(vk::SharingMode::eExclusive);

	VmaAllocationCreateInfo allocInfo = {};
	allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

	vk::Result result = static_cast<vk::Result>(vmaCreateImage(root.allocator, reinterpret_cast<const VkImageCreateInfo*>( &imageCreateInfo ), &allocInfo, reinterpret_cast<VkImage*>( &object ), &allocation, nullptr));
	if (result != vk::Result::eSuccess)
	{
		// Failed to allocate memory!
		WZ_THROW_VK_RESULT_EXCEPTION( result, "vmaCreateImage" );
	}

	if (root.debugUtilsExtEnabled)
	{
		vk::DebugUtilsObjectNameInfoEXT objectNameInfo;
		objectNameInfo.setObjectType(vk::ObjectType::eImage);
		objectNameInfo.setObjectHandle(uint64_t(static_cast<VkImage>(object)));
		objectNameInfo.setPObjectName(filename.c_str());
		root.dev.setDebugUtilsObjectNameEXT(objectNameInfo, root.vkDynLoader);
	}
	vmaSetAllocationName(root.allocator, allocation, filename.c_str());

	const auto imageViewCreateInfo = vk::ImageViewCreateInfo()
		.setImage(object)
		.setViewType(vk::ImageViewType::e2DArray)
		.setFormat(internal_vk_format)
		.setComponents(vk::ComponentMapping())
		.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, static_cast<uint32_t>(mipmap_levels), 0, static_cast<uint32_t>(layer_count)));

	view = dev.createImageViewUnique(imageViewCreateInfo, nullptr, this->root->vkDynLoader);
}

VkTextureArray::~VkTextureArray()
{
	// All textures must be properly released before gfx_api::context::shutdown()
	if (buffering_mechanism::isInitialized())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		frameResources.image_view_to_delete.emplace_back(std::move(view));
		frameResources.image_to_delete.emplace_back(std::move(object));
		frameResources.vmamemory_to_free.push_back(allocation);
	}
	else
	{
		// ~VkTextureArray called too late! - probably after gfx_api::context::shutdown()
		view.release(); // Can't properly destroy this VK object now, but call release() to ensure that vk::Device::destroy isn't called after the device is no longer available
	}
}

bool VkTextureArray::upload_layer(const size_t& layer, const size_t& mip_level, const iV_BaseImage& image)
{
	ASSERT_OR_RETURN(false, image.data() != nullptr, "Attempt to upload image without data");
	ASSERT_OR_RETURN(false, gfx_api::format_bytes_compatible(image.pixel_format(), internal_format), "Uploading image to texture with different format");
	size_t width = image.width();
	size_t height = image.height();
	ASSERT(width > 0 && height > 0, "Attempt to upload texture with width or height of 0 (width: %zu, height: %zu)", width, height);

	ASSERT_OR_RETURN(false, layer < layer_count, "layer (%zu) out of range (layers: %zu)", layer, layer_count);
	ASSERT_OR_RETURN(false, mip_level < mipmap_levels, "mip_level (%zu) out of range (mip levels: %zu)", mip_level, mipmap_levels);
	const size_t mipWidth = std::max<size_t>(texWidth >> mip_level, 1);
	const size_t mipHeight = std::max<size_t>(texHeight >> mip_level, 1);
	ASSERT_OR_RETURN(false, width <= mipWidth && height <= mipHeight, "Image (%zu x %zu) is larger than mip level %zu (%zu x %zu)", width, height, mip_level, mipWidth, mipHeight);
	ASSERT(width <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "width (%zu) exceeds uint32_t max", width);
	ASSERT(height <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "height (%zu) exceeds uint32_t max", height);

	size_t dynamicAlignment = std::max(0x4 * VkTexture::format_size(internal_format), static_cast<size_t>(root->physDeviceProps.limits.optimalBufferCopyOffsetAlignment));
	auto& frameResources = buffering_mechanism::get_current_resources();
	const size_t stagingBufferSize = image.data_size();
	ASSERT(stagingBufferSize <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "stagingBufferSize (%zu) exceeds uint32_t max", stagingBufferSize);
	const auto stagingMemory = frameResources.stagingBufferAllocator.alloc(static_cast<uint32_t>(stagingBufferSize), static_cast<uint32_t>(dynamicAlignment));

	auto* mappedMem = reinterpret_cast<uint8_t*>(frameResources.stagingBufferAllocator.mapMemory(stagingMemory));
	ASSERT_OR_RETURN(false, mappedMem != nullptr, "Failed to map memory");

	memcpy(mappedMem, image.data(), image.data_size());

	frameResources.stagingBufferAllocator.unmapMemory(stagingMemory);

	auto transfer = root->transferRecorder();

	if (!transitionedToTransferDstFormat)
	{
		// Covers the whole image, so it must keep the layers and levels this batch doesn't re-upload
		const vk::ImageLayout oldLayout = (contentsInitialized) ? vk::ImageLayout::eShaderReadOnlyOptimal : vk::ImageLayout::eUndefined;
		const TextureUploadSourceScope srcScope = textureUploadSourceScope(*root, contentsInitialized);
		const auto imageMemoryBarriers_BeforeCopy = std::array<vk::ImageMemoryBarrier, 1> {
			vk::ImageMemoryBarrier()
				.setImage(object)
				.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, static_cast<uint32_t>(mipmap_levels), 0,  static_cast<uint32_t>(layer_count)))
				.setOldLayout(oldLayout)
				.setSrcAccessMask(srcScope.access)
				.setNewLayout(vk::ImageLayout::eTransferDstOptimal)
				.setDstAccessMask(vk::AccessFlagBits::eTransferWrite)
		};
		transfer.pipelineBarrier(srcScope.stages, vk::PipelineStageFlagBits::eTransfer,
			vk::DependencyFlags(), nullptr, nullptr, imageMemoryBarriers_BeforeCopy);

		transitionedToTransferDstFormat = true;
	}

	const auto bufferImageCopyRegions = std::array<vk::BufferImageCopy, 1> {
		vk::BufferImageCopy()
			.setBufferOffset(stagingMemory.offset)
			.setBufferImageHeight(static_cast<uint32_t>(image.bufferImageHeight()))
			.setBufferRowLength(static_cast<uint32_t>(image.bufferRowLength()))
			.setImageOffset(vk::Offset3D(0, 0, 0))
			.setImageSubresource(vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::eColor, static_cast<uint32_t>(mip_level), static_cast<uint32_t>(layer), 1))
			.setImageExtent(vk::Extent3D(static_cast<uint32_t>(width), static_cast<uint32_t>(height), 1))
	};
	transfer.copyBufferToImage(stagingMemory.buffer, object, vk::ImageLayout::eTransferDstOptimal, bufferImageCopyRegions);

	return true;
}

void VkTextureArray::flush()
{
	if (transitionedToTransferDstFormat)
	{
		auto transfer = root->transferRecorder();
		const auto imageMemoryBarriers_AfterCopy = std::array<vk::ImageMemoryBarrier, 1> {
			vk::ImageMemoryBarrier()
				.setImage(object)
				.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, static_cast<uint32_t>(mipmap_levels), 0, static_cast<uint32_t>(layer_count)))
				.setOldLayout(vk::ImageLayout::eTransferDstOptimal)
				.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
				.setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
				.setDstAccessMask(vk::AccessFlagBits::eShaderRead)
		};
		transfer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, root->textureSamplingStages(),
			vk::DependencyFlags(), nullptr, nullptr, imageMemoryBarriers_AfterCopy);
		transitionedToTransferDstFormat = false;
		contentsInitialized = true;
	}
	else if (!contentsInitialized)
	{
		// Nothing was uploaded, but the image must still be samplable
		auto transfer = root->transferRecorder();
		const auto imageMemoryBarriers_NoUpload = std::array<vk::ImageMemoryBarrier, 1> {
			vk::ImageMemoryBarrier()
				.setImage(object)
				.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, static_cast<uint32_t>(mipmap_levels), 0, static_cast<uint32_t>(layer_count)))
				.setOldLayout(vk::ImageLayout::eUndefined)
				.setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
				.setDstAccessMask(vk::AccessFlagBits::eShaderRead)
		};
		transfer.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, root->textureSamplingStages(),
			vk::DependencyFlags(), nullptr, nullptr, imageMemoryBarriers_NoUpload);
		contentsInitialized = true;
	}
	// else: already eShaderReadOnlyOptimal
}

size_t VkTextureArray::backend_internal_value() const
{
	return static_cast<size_t>(VulkanBackendInternalTextureType::TextureArray);
}

// MARK: VkRoot

VkRoot::VkRoot(bool _debug)
	: validationLayer(_debug)
	, _screenFrameCoordinator(*this)
	, _renderPassLayoutCache(*this)
	, _barrierEmitter(*this, _frameLayoutTracker)
{
	debugInfo.setOutputHandler([&](const std::string& output) {
		addDumpInfo(output.c_str());
		if (enabled_debug[LOG_3D])
		{
			_debug_multiline(0, LOG_3D, "vk", output);
		}
	});
}

VkRoot::~VkRoot()
{
	// nothing, currently
}

const VkRoot::RenderPassDetails& VkRoot::currentRenderPass()
{
	return renderPasses[currentRenderPassId];
}

gfx_api::pipeline_state_object * VkRoot::build_pipeline(gfx_api::pipeline_state_object *existing_pso, const gfx_api::pipeline_create_info& createInfo)
{
	optional<size_t> psoID;
	if (existing_pso)
	{
		VkPSOId* existingPSOId = static_cast<VkPSOId*>(existing_pso);
		psoID = existingPSOId->psoID;
	}

	// build a pipeline, return an indirect VkPSOId (to enable rebuilding pipelines if needed)
	if (!psoID.has_value() && !prewarmingPipelines)
	{
		reportPipelineBuiltOnFirstUse(createInfo, static_cast<size_t>(currentRenderPassId));
	}
	VkPSO* pipeline = nullptr;
	try {
		pipeline = new VkPSO(dev, physDeviceProps.limits, createInfo, currentRenderPass().rp, currentRenderPass().rp_compat_info, currentRenderPass().msaaSamples, vkDynLoader, *this);
	}
	catch (const vk::SystemError& e)
	{
		// Failed to build pipeline! (Some sort of generic exception?)
		code_part part = LOG_ERROR;
		if (!psoID.has_value())
		{
			// trying to build the pipeline for the first time - no prior build to fall back to!
			part = LOG_FATAL;
		}
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(part, "Failed to build pipeline, with error: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		if (!psoID.has_value())
		{
			handleUnrecoverableError(resultErr);
		}
		else
		{
			// fall back to prior pipeline (construct a new indirect reference, but don't delete the old VkPSO)
			return new VkPSOId(psoID.value(), true);
		}
	}
	catch (const std::exception& e)
	{
		// Failed to build pipeline! (Some sort of generic exception?)
		code_part part = LOG_ERROR;
		if (!psoID.has_value())
		{
			// trying to build the pipeline for the first time - no prior build to fall back to!
			part = LOG_FATAL;
		}
		debug(part, "Failed to build pipeline, with error: %s", e.what());
		if (!psoID.has_value())
		{
			handleUnrecoverableError(vk::Result::eErrorUnknown);
		}
		else
		{
			// fall back to prior pipeline (construct a new indirect reference, but don't delete the old VkPSO)
			return new VkPSOId(psoID.value(), true);
		}
	}
	if (!psoID.has_value())
	{
		createdPipelines.emplace_back(createInfo, renderPasses.size());
		psoID = createdPipelines.size() - 1;
		createdPipelines[psoID.value()].renderPassPSO[currentRenderPassId] = pipeline;
	}
	else
	{
		auto& builtPipelineRegistry = createdPipelines[psoID.value()];
		if (builtPipelineRegistry.renderPassPSO[currentRenderPassId] != nullptr)
		{
			buffering_mechanism::get_current_resources().pso_to_delete.emplace_back(builtPipelineRegistry.renderPassPSO[currentRenderPassId]);
		}
		builtPipelineRegistry.renderPassPSO[currentRenderPassId] = pipeline;
	}

	return new VkPSOId(psoID.value(), false); // always return a new indirect reference
}

static vk::ImageView computeResourceImageView(gfx_api::abstract_texture* texture, bool storage, vk::ImageLayout& layout)
{
	layout = storage ? vk::ImageLayout::eGeneral : vk::ImageLayout::eShaderReadOnlyOptimal;
	if (texture == nullptr)
	{
		return vk::ImageView();
	}
	const auto textureType = static_cast<VulkanBackendInternalTextureType>(texture->backend_internal_value());
	switch (textureType)
	{
	case VulkanBackendInternalTextureType::Texture:
		return static_cast<VkTexture*>(texture)->view.get();
	case VulkanBackendInternalTextureType::TextureArray:
		return static_cast<VkTextureArray*>(texture)->view.get();
	case VulkanBackendInternalTextureType::RenderedImage:
		return static_cast<VkRenderedImage*>(texture)->view.get();
	case VulkanBackendInternalTextureType::DepthMap:
		if (!storage)
		{
			layout = vk::ImageLayout::eDepthStencilReadOnlyOptimal;
		}
		return static_cast<VkDepthMapImage*>(texture)->view.get();
	case VulkanBackendInternalTextureType::AttachmentImage:
	{
		const auto* attachmentImage = static_cast<VkAttachmentImage*>(texture);
		if (!storage)
		{
			switch (attachmentImage->imageFormat)
			{
			case vk::Format::eD16Unorm:
			case vk::Format::eX8D24UnormPack32:
			case vk::Format::eD32Sfloat:
			case vk::Format::eD16UnormS8Uint:
			case vk::Format::eD24UnormS8Uint:
			case vk::Format::eD32SfloatS8Uint:
				layout = vk::ImageLayout::eDepthStencilReadOnlyOptimal;
				break;
			default:
				break;
			}
		}
		return attachmentImage->view;
	}
	default:
		return vk::ImageView();
	}
}

VkComputePSO::VkComputePSO(vk::Device _dev,
	const vk::PhysicalDeviceLimits& limits,
	const gfx_api::compute_pipeline_create_info& createInfo,
	const WZ_vk::DispatchLoaderDynamic& _vkDynLoader,
	const VkRoot& _root)
	: dev(_dev)
	, pVkDynLoader(&_vkDynLoader)
	, root(&_root)
	, uniformBlockTypes(createInfo.uniform_blocks)
	, sampled(createInfo.sampled)
	, storage_images(createInfo.storage_images)
	, storage_buffers(createInfo.storage_buffers)
{
	const gfx_api::shader_program_desc& shaderInfo = gfx_api::shader_catalog(createInfo.shader_mode);
	const gfx_api::shader_local_size local = shaderInfo.local_size;
	const uint64_t invocations = static_cast<uint64_t>(local.x) * local.y * local.z;
	if (local.x == 0 || local.y == 0 || local.z == 0
		|| local.x > limits.maxComputeWorkGroupSize[0]
		|| local.y > limits.maxComputeWorkGroupSize[1]
		|| local.z > limits.maxComputeWorkGroupSize[2]
		|| invocations > limits.maxComputeWorkGroupInvocations)
	{
		broken = true;
		debug(LOG_ERROR, "Compute local size %u,%u,%u for \"%s\" exceeds device limits (%u,%u,%u invocations %u)",
			local.x, local.y, local.z, shaderInfo.friendly_name,
			limits.maxComputeWorkGroupSize[0], limits.maxComputeWorkGroupSize[1], limits.maxComputeWorkGroupSize[2],
			limits.maxComputeWorkGroupInvocations);
		return;
	}

	std::vector<vk::DescriptorSetLayout> setLayouts;
	for (size_t i = 0; i < createInfo.uniform_blocks.size(); ++i)
	{
		const auto binding = std::array<vk::DescriptorSetLayoutBinding, 1>{
			vk::DescriptorSetLayoutBinding()
				.setBinding(0)
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eUniformBufferDynamic)
				.setStageFlags(vk::ShaderStageFlagBits::eCompute)
		};
		auto setLayout = dev.createDescriptorSetLayout(
			vk::DescriptorSetLayoutCreateInfo().setBindingCount(1).setPBindings(binding.data()),
			nullptr, *pVkDynLoader);
		cbuffer_set_layout.push_back(setLayout);
		setLayouts.push_back(setLayout);
	}

	std::vector<vk::DescriptorSetLayoutBinding> resourceBindings;
	std::vector<uint32_t> usedBindings;
	const auto claimBinding = [&](uint32_t binding) -> bool {
		if (std::find(usedBindings.begin(), usedBindings.end(), binding) != usedBindings.end())
		{
			ASSERT(false, "Compute resource binding %u is duplicated", binding);
			debug(LOG_ERROR, "Compute resource binding %u is duplicated", binding);
			return false;
		}
		usedBindings.push_back(binding);
		return true;
	};
	samplers.reserve(sampled.size());
	for (const auto& texture : sampled)
	{
		if (texture.id >= gfx_api::kMaxComputeSlotsPerKind)
		{
			broken = true;
			debug(LOG_ERROR, "Compute sampled id %zu is out of range", texture.id);
			return;
		}
		if (!claimBinding(static_cast<uint32_t>(texture.id)))
		{
			broken = true;
			return;
		}
		samplers.emplace_back(dev.createSampler(VkPSO::to_vk(texture.sampler, texture.target, texture.border, root->physDeviceProps.limits.maxSamplerAnisotropy), nullptr, *pVkDynLoader));
		resourceBindings.emplace_back(
			vk::DescriptorSetLayoutBinding()
				.setBinding(static_cast<uint32_t>(texture.id))
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
				.setPImmutableSamplers(&samplers.back())
				.setStageFlags(vk::ShaderStageFlagBits::eCompute)
		);
	}
	for (const auto& image : storage_images)
	{
		if (!claimBinding(static_cast<uint32_t>(image.binding)))
		{
			broken = true;
			return;
		}
		resourceBindings.emplace_back(
			vk::DescriptorSetLayoutBinding()
				.setBinding(static_cast<uint32_t>(image.binding))
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eStorageImage)
				.setStageFlags(vk::ShaderStageFlagBits::eCompute)
		);
	}
	for (const auto& buffer : storage_buffers)
	{
		if (!claimBinding(static_cast<uint32_t>(buffer.binding)))
		{
			broken = true;
			return;
		}
		resourceBindings.emplace_back(
			vk::DescriptorSetLayoutBinding()
				.setBinding(static_cast<uint32_t>(buffer.binding))
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eStorageBuffer)
				.setStageFlags(vk::ShaderStageFlagBits::eCompute)
		);
	}

	resource_set_layout = dev.createDescriptorSetLayout(
		vk::DescriptorSetLayoutCreateInfo()
			.setBindingCount(static_cast<uint32_t>(resourceBindings.size()))
			.setPBindings(resourceBindings.empty() ? nullptr : resourceBindings.data()),
		nullptr, *pVkDynLoader);
	textures_first_set = static_cast<uint32_t>(setLayouts.size());
	setLayouts.push_back(resource_set_layout);
	if (setLayouts.size() > limits.maxBoundDescriptorSets)
	{
		broken = true;
		debug(LOG_ERROR, "Compute pipeline \"%s\" uses %zu descriptor sets; device allows %" PRIu32,
			shaderInfo.friendly_name, setLayouts.size(), limits.maxBoundDescriptorSets);
		return;
	}
	layout = dev.createPipelineLayout(
		vk::PipelineLayoutCreateInfo()
			.setSetLayoutCount(static_cast<uint32_t>(setLayouts.size()))
			.setPSetLayouts(setLayouts.data()),
		nullptr, *pVkDynLoader);

	const std::string compSpv = vk_stage_path(shaderInfo, gfx_api::shader_stage_kind::compute);
	const auto code = VkPSO::readShaderBuf(compSpv);
	if (code.empty())
	{
		broken = true;
		debug(LOG_ERROR, "Failed to read compute shader %s", compSpv.c_str());
		return;
	}
	shaderModule = dev.createShaderModule(
		vk::ShaderModuleCreateInfo().setCodeSize(code.size() * sizeof(uint32_t)).setPCode(code.data()),
		nullptr, *pVkDynLoader);

	std::vector<char> specializationData;
	std::vector<vk::SpecializationMapEntry> specializationEntries;
	auto appendUint32 = [&](uint32_t constantID, uint32_t value) {
		const size_t copyIdx = specializationData.size();
		specializationData.resize(copyIdx + sizeof(uint32_t));
		memcpy(&specializationData[copyIdx], &value, sizeof(uint32_t));
		specializationEntries.emplace_back(constantID, static_cast<uint32_t>(copyIdx), sizeof(uint32_t));
	};
	if (shaderInfo.spec_constants & gfx_api::spec_shadow_mode)
	{
		appendUint32(1, root->shadowConstants.shadowMode);
	}
	if (shaderInfo.spec_constants & gfx_api::spec_shadow_filter_size)
	{
		appendUint32(2, root->shadowConstants.shadowFilterSize);
	}
	if (shaderInfo.spec_constants & gfx_api::spec_shadow_cascades)
	{
		appendUint32(3, root->shadowConstants.shadowCascadesCount);
	}
	if (shaderInfo.spec_constants & gfx_api::spec_point_light_enabled)
	{
		appendUint32(4, root->shadowConstants.pointLightMode());
	}
	vk::SpecializationInfo specInfo;
	vk::PipelineShaderStageCreateInfo stage = vk::PipelineShaderStageCreateInfo()
		.setStage(vk::ShaderStageFlagBits::eCompute)
		.setModule(shaderModule)
		.setPName("main");
	if (!specializationEntries.empty())
	{
		specInfo
			.setMapEntryCount(static_cast<uint32_t>(specializationEntries.size()))
			.setPMapEntries(specializationEntries.data())
			.setDataSize(specializationData.size())
			.setPData(specializationData.data());
		stage.setPSpecializationInfo(&specInfo);
	}

	const auto pipelineInfo = vk::ComputePipelineCreateInfo()
		.setStage(stage)
		.setLayout(layout);
	try
	{
		const auto result = dev.createComputePipelines(vk::PipelineCache(), { pipelineInfo }, nullptr, *pVkDynLoader);
		if (result.result != vk::Result::eSuccess || result.value.empty() || !result.value[0])
		{
			broken = true;
			debug(LOG_ERROR, "createComputePipelines failed for \"%s\": %s", shaderInfo.friendly_name, vk::to_string(result.result).c_str());
			return;
		}
		object = result.value[0];
	}
	catch (const vk::SystemError& e)
	{
		broken = true;
		debug(LOG_ERROR, "createComputePipelines failed for \"%s\": %s", shaderInfo.friendly_name, e.what());
	}
}

VkComputePSO::~VkComputePSO()
{
	if (object)
	{
		dev.destroyPipeline(object, nullptr, *pVkDynLoader);
	}
	if (shaderModule)
	{
		dev.destroyShaderModule(shaderModule, nullptr, *pVkDynLoader);
	}
	if (layout)
	{
		dev.destroyPipelineLayout(layout, nullptr, *pVkDynLoader);
	}
	if (resource_set_layout)
	{
		dev.destroyDescriptorSetLayout(resource_set_layout, nullptr, *pVkDynLoader);
	}
	for (auto sampler : samplers)
	{
		dev.destroySampler(sampler, nullptr, *pVkDynLoader);
	}
	for (auto setLayout : cbuffer_set_layout)
	{
		dev.destroyDescriptorSetLayout(setLayout, nullptr, *pVkDynLoader);
	}
}

void VkComputePSO::bind_sampled_textures(const std::vector<gfx_api::texture_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures)
{
	ASSERT_OR_RETURN(, !broken && object, "compute pipeline is broken");
	ASSERT(textures.size() == descs.size(), "Sampled texture count mismatch");
	boundSampled = textures;
	resourcesDirty = true;
}

void VkComputePSO::bind_storage_images(const std::vector<gfx_api::storage_image_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures)
{
	ASSERT_OR_RETURN(, !broken && object, "compute pipeline is broken");
	ASSERT(textures.size() == descs.size(), "Storage image count mismatch");
	boundStorageImages = textures;
	resourcesDirty = true;
}

void VkComputePSO::bind_storage_buffers(const std::vector<gfx_api::storage_buffer_input>& descs, const std::vector<gfx_api::buffer*>& buffers)
{
	ASSERT_OR_RETURN(, !broken && object, "compute pipeline is broken");
	ASSERT(buffers.size() == descs.size(), "Storage buffer count mismatch");
	boundStorageBuffers = buffers;
	resourcesDirty = true;
}

void VkComputePSO::resetBindings()
{
	boundSampled.clear();
	boundStorageImages.clear();
	boundStorageBuffers.clear();
	resourcesDirty = true;
}

bool VkComputePSO::flushResourceSet()
{
	if (!resourcesDirty)
	{
		return true;
	}
	// Each declared resource must be bound again after every pipeline bind.
	ASSERT_OR_RETURN(false, boundSampled.size() == sampled.size(), "Compute dispatch with %zu of %zu sampled textures bound", boundSampled.size(), sampled.size());
	ASSERT_OR_RETURN(false, boundStorageImages.size() == storage_images.size(), "Compute dispatch with %zu of %zu storage images bound", boundStorageImages.size(), storage_images.size());
	ASSERT_OR_RETURN(false, boundStorageBuffers.size() == storage_buffers.size(), "Compute dispatch with %zu of %zu storage buffers bound", boundStorageBuffers.size(), storage_buffers.size());
	// The pool allocates every descriptor in the layout, bound or not.
	const size_t descriptorTotal = sampled.size() + storage_images.size() + storage_buffers.size();
	const uint32_t descriptorCount = static_cast<uint32_t>(std::max<size_t>(descriptorTotal, 1));
	const auto sets = const_cast<VkRoot*>(root)->allocateDescriptorSet(resource_set_layout, vk::DescriptorType::eStorageImage, descriptorCount);

	std::vector<vk::DescriptorImageInfo> sampledInfos;
	std::vector<vk::DescriptorImageInfo> storageImageInfos;
	std::vector<vk::DescriptorBufferInfo> storageBufferInfos;
	sampledInfos.reserve(boundSampled.size());
	storageImageInfos.reserve(boundStorageImages.size());
	storageBufferInfos.reserve(boundStorageBuffers.size());

	for (auto* texture : boundSampled)
	{
		vk::ImageLayout imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
		const vk::ImageView view = computeResourceImageView(texture, false, imageLayout);
		sampledInfos.emplace_back(vk::DescriptorImageInfo().setImageView(view).setImageLayout(imageLayout));
	}
	for (auto* texture : boundStorageImages)
	{
		vk::ImageLayout imageLayout = vk::ImageLayout::eGeneral;
		const vk::ImageView view = computeResourceImageView(texture, true, imageLayout);
		storageImageInfos.emplace_back(vk::DescriptorImageInfo().setImageView(view).setImageLayout(vk::ImageLayout::eGeneral));
	}
	for (auto* buffer : boundStorageBuffers)
	{
		ASSERT(buffer != nullptr, "compute storage buffer is null");
		auto* vkBuffer = static_cast<VkBuf*>(buffer);
		storageBufferInfos.emplace_back(vk::DescriptorBufferInfo(vkBuffer->object, 0, VK_WHOLE_SIZE));
	}

	std::vector<vk::WriteDescriptorSet> writes;
	writes.reserve(descriptorTotal);
	for (size_t i = 0; i < sampledInfos.size(); ++i)
	{
		writes.emplace_back(vk::WriteDescriptorSet()
			.setDstSet(sets[0])
			.setDstBinding(static_cast<uint32_t>(sampled[i].id))
			.setDescriptorCount(1)
			.setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
			.setPImageInfo(&sampledInfos[i]));
	}
	for (size_t i = 0; i < storageImageInfos.size(); ++i)
	{
		writes.emplace_back(vk::WriteDescriptorSet()
			.setDstSet(sets[0])
			.setDstBinding(static_cast<uint32_t>(storage_images[i].binding))
			.setDescriptorCount(1)
			.setDescriptorType(vk::DescriptorType::eStorageImage)
			.setPImageInfo(&storageImageInfos[i]));
	}
	for (size_t i = 0; i < storageBufferInfos.size(); ++i)
	{
		writes.emplace_back(vk::WriteDescriptorSet()
			.setDstSet(sets[0])
			.setDstBinding(static_cast<uint32_t>(storage_buffers[i].binding))
			.setDescriptorCount(1)
			.setDescriptorType(vk::DescriptorType::eStorageBuffer)
			.setPBufferInfo(&storageBufferInfos[i]));
	}
	if (!writes.empty())
	{
		dev.updateDescriptorSets(writes, nullptr, *pVkDynLoader);
	}
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindDescriptorSets(
		vk::PipelineBindPoint::eCompute, layout, textures_first_set, sets[0], {}, *pVkDynLoader);
	resourcesDirty = false;
	return true;
}

VkComputePSOId::VkComputePSOId(VkRoot& root, size_t psoID, bool isBroken)
	: root(&root)
	, psoID(psoID)
{
	broken = isBroken;
}

VkComputePSOId::~VkComputePSOId()
{
}

VkComputePSO* VkComputePSOId::current() const
{
	if (root == nullptr || psoID >= root->createdComputePipelines.size())
	{
		return nullptr;
	}
	return root->createdComputePipelines[psoID].pso;
}

void VkComputePSOId::bind_sampled_textures(const std::vector<gfx_api::texture_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures)
{
	if (VkComputePSO* pso = current())
	{
		pso->bind_sampled_textures(descs, textures);
	}
}

void VkComputePSOId::bind_storage_images(const std::vector<gfx_api::storage_image_input>& descs, const std::vector<gfx_api::abstract_texture*>& textures)
{
	if (VkComputePSO* pso = current())
	{
		pso->bind_storage_images(descs, textures);
	}
}

void VkComputePSOId::bind_storage_buffers(const std::vector<gfx_api::storage_buffer_input>& descs, const std::vector<gfx_api::buffer*>& buffers)
{
	if (VkComputePSO* pso = current())
	{
		pso->bind_storage_buffers(descs, buffers);
	}
}

gfx_api::pipeline_state_object* VkRoot::build_compute_pipeline(gfx_api::pipeline_state_object* existing, const gfx_api::compute_pipeline_create_info& info)
{
	VkComputePSO* created = nullptr;
	try
	{
		created = new VkComputePSO(dev, physDeviceProps.limits, info, vkDynLoader, *this);
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_ERROR, "Failed to build compute pipeline: %s", e.what());
		created = nullptr;
	}

	const bool isBroken = created == nullptr || created->broken || !created->object;
	auto createInfo = std::make_shared<gfx_api::compute_pipeline_create_info>(info);

	if (existing == nullptr)
	{
		createdComputePipelines.push_back(ComputePipelineRegistry{ createInfo, created });
		return new VkComputePSOId(*this, createdComputePipelines.size() - 1, isBroken);
	}

	auto* previous = dynamic_cast<VkComputePSOId*>(existing);
	ASSERT_OR_RETURN(nullptr, previous != nullptr && previous->root == this, "existing compute pipeline is not a VkComputePSOId");
	ASSERT_OR_RETURN(nullptr, previous->psoID < createdComputePipelines.size(), "compute pipeline index is out of range");

	auto& entry = createdComputePipelines[previous->psoID];
	const bool entryWorks = entry.pso != nullptr && !entry.pso->broken && entry.pso->object;
	if (isBroken && entryWorks)
	{
		// Every id for this entry would resolve to the failed pipeline, so keep the working one and return a
		// broken object that names no entry. (`created` was never recorded, so it can be deleted now.)
		delete created;
		auto* failed = new gfx_api::compute_pipeline_state_object();
		failed->broken = true;
		return failed;
	}
	if (entry.pso != nullptr)
	{
		retireComputePSO(entry.pso);
	}
	entry.createInfo = std::move(createInfo);
	entry.pso = created;
	return new VkComputePSOId(*this, previous->psoID, isBroken);
}

void VkRoot::bind_compute_pipeline(gfx_api::pipeline_state_object* pso)
{
	ASSERT(isComputePassActive(), "bind_compute_pipeline outside a compute pass");
	// Cleared first, so a failed bind can't leave the previous pipeline to be dispatched.
	currentComputePSO = nullptr;
	auto* id = dynamic_cast<VkComputePSOId*>(pso);
	ASSERT_OR_RETURN(, id != nullptr, "compute pipeline is not ready");
	auto* compute = id->current();
	ASSERT_OR_RETURN(, compute != nullptr && !compute->broken && compute->object, "compute pipeline is not ready");
	// Resources bound to an earlier use of this pipeline may have been destroyed since.
	compute->resetBindings();
	currentComputePSO = compute;
	buffering_mechanism::get_current_resources().ensureDrawCmdBufferBegun();
	frameHasDrawCommands = true;
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindPipeline(vk::PipelineBindPoint::eCompute, compute->object, vkDynLoader);
}

void VkRoot::retireComputePSO(VkComputePSO* pso)
{
	if (pso == nullptr)
	{
		return;
	}
	if (pso == currentComputePSO)
	{
		currentComputePSO = nullptr;
	}
	buffering_mechanism::get_current_resources().compute_pso_to_delete.emplace_back(pso);
}

void VkRoot::dispatch_compute(uint32_t groupsX, uint32_t groupsY, uint32_t groupsZ)
{
	ASSERT(isComputePassActive(), "dispatch_compute outside a compute pass");
	ASSERT_OR_RETURN(, currentComputePSO != nullptr, "currentComputePSO == NULL");
	const auto& limits = physDeviceProps.limits;
	ASSERT(groupsX >= 1 && groupsX <= limits.maxComputeWorkGroupCount[0], "groupsX %u is outside the device limit", groupsX);
	ASSERT(groupsY >= 1 && groupsY <= limits.maxComputeWorkGroupCount[1], "groupsY %u is outside the device limit", groupsY);
	ASSERT(groupsZ >= 1 && groupsZ <= limits.maxComputeWorkGroupCount[2], "groupsZ %u is outside the device limit", groupsZ);
	buffering_mechanism::get_current_resources().ensureDrawCmdBufferBegun();
	if (!currentComputePSO->flushResourceSet())
	{
		return;
	}
	frameHasDrawCommands = true;
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->dispatch(groupsX, groupsY, groupsZ, vkDynLoader);
}

gfx_api::texture* VkRoot::create_storage_texture(size_t width, size_t height, gfx_api::pixel_format format, const std::string& debugName)
{
	if (width == 0 || height == 0)
	{
		return nullptr;
	}
	if (!textureFormatIsSupported(gfx_api::pixel_format_target::texture_2d, format, gfx_api::pixel_format_usage::storage_image))
	{
		debug(LOG_ERROR, "Format is not supported as a storage image: %s", debugName.c_str());
		return nullptr;
	}
	return new VkRenderedImage(*this, width, height, gfx_api::pixelFormatToVkFormat(format), debugName,
		vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eStorage);
}

void VkRoot::rebuildPipelinesIfNecessary()
{
	if (renderPasses.empty())
	{
		return;
	}
	// rebuild existing pipelines
	for (auto& pipelineInfo : createdPipelines)
	{
		const size_t numRenderPasses = std::min(pipelineInfo.renderPassPSO.size(), renderPasses.size());
		for (size_t renderPassId = 0; renderPassId < numRenderPasses; ++renderPassId)
		{
			auto pipeline = pipelineInfo.renderPassPSO[renderPassId];
			if (pipeline == nullptr)
			{
				continue;
			}

			auto& renderPass = renderPasses[renderPassId];

			ASSERT(pipeline->renderpass_compat, "Pipeline has no associated renderpass compat structure");
			if (!renderPass.rp_compat_info->isCompatibleWith(*pipeline->renderpass_compat))
			{
				delete pipeline;
				pipelineInfo.renderPassPSO[renderPassId] = new VkPSO(dev, physDeviceProps.limits, pipelineInfo.createInfo, renderPass.rp, renderPass.rp_compat_info, renderPass.msaaSamples, vkDynLoader, *this);
			}
		}
	}
}

// throws a vk::SystemError on an unrecoverable error (like OOM)
static void createGPUImageAndViewInternal(const vk::PhysicalDevice& physicalDevice, const vk::PhysicalDeviceMemoryProperties& memprops, const vk::Device& dev,
									const vk::Extent2D& extent, vk::SampleCountFlagBits msaaSamples, vk::Format imageFormat,
									const vk::ImageUsageFlags imageUsageFlags, const vk::ImageAspectFlags& subresourceAspectFlags,
									vk::Image& outputImage, vk::DeviceMemory& outputMemory, vk::ImageView& outputView,
									const WZ_vk::DispatchLoaderDynamic& vkDynLoader, const char *loggingKey)
{
	if (loggingKey == nullptr)
	{
		loggingKey = "n/a";
	}

	try {
		outputImage = dev.createImage(
			vk::ImageCreateInfo()
			.setFormat(imageFormat)
			.setArrayLayers(1)
			.setExtent(vk::Extent3D(extent.width, extent.height, 1))
			.setImageType(vk::ImageType::e2D)
			.setMipLevels(1)
			.setSamples(msaaSamples)
			.setTiling(vk::ImageTiling::eOptimal)
			.setUsage(imageUsageFlags)
			.setSharingMode(vk::SharingMode::eExclusive)
			, nullptr, vkDynLoader);
	}
	catch (const vk::OutOfHostMemoryError& e) {
		debug(LOG_ERROR, "vkCreateImage (%s): OutOfHostMemoryError: %s", loggingKey, e.what());
		throw;
	}
	catch (const vk::OutOfDeviceMemoryError& e) {
		debug(LOG_ERROR, "vkCreateImage (%s): OutOfDeviceMemoryError: %s", loggingKey, e.what());
		throw;
	}

	const auto memreq = dev.getImageMemoryRequirements(outputImage, vkDynLoader);
	ASSERT(memreq.size > 0, "Attempting to allocate memory of size 0 will fail");

	bool foundMemTypeIndex = false;
	uint32_t memoryTypeIndex = findProperties(memprops, memreq.memoryTypeBits, vk::MemoryPropertyFlagBits::eLazilyAllocated, &foundMemTypeIndex);
	if (!foundMemTypeIndex || !(imageUsageFlags & vk::ImageUsageFlagBits::eTransientAttachment))
	{
		memoryTypeIndex = findProperties(memprops, memreq.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal, &foundMemTypeIndex);
	}
	if (!foundMemTypeIndex)
	{
		debug(LOG_ERROR, "Unable to find memory type index that matches: (memoryTypeBits: %" PRIu32 ")", memreq.memoryTypeBits);
		WZ_THROW_VK_RESULT_EXCEPTION(vk::Result::eErrorOutOfDeviceMemory, "Unable to find memory type index that matches");
	}

	try {
		outputMemory = dev.allocateMemory(
			vk::MemoryAllocateInfo()
				.setAllocationSize(memreq.size)
				.setMemoryTypeIndex(memoryTypeIndex)
			, nullptr, vkDynLoader);
		dev.bindImageMemory(outputImage, outputMemory, 0, vkDynLoader);
	}
	catch (const vk::OutOfHostMemoryError& e) {
		debug(LOG_ERROR, "vkAllocateMemory / vkBindImageMemory (%s): OutOfHostMemoryError: %s", loggingKey, e.what());
		throw;
	}
	catch (const vk::OutOfDeviceMemoryError& e) {
		debug(LOG_ERROR, "vkAllocateMemory / vkBindImageMemory (%s): OutOfDeviceMemoryError: %s", loggingKey, e.what());
		throw;
	}

	try {
		outputView = dev.createImageView(
		   vk::ImageViewCreateInfo()
			   .setFormat(imageFormat)
			   .setImage(outputImage)
			   .setViewType(vk::ImageViewType::e2D)
			   .setComponents(vk::ComponentMapping())
			   .setSubresourceRange(vk::ImageSubresourceRange(subresourceAspectFlags, 0, 1, 0, 1))
		   , nullptr, vkDynLoader);
	}
	catch (const vk::OutOfHostMemoryError& e) {
		debug(LOG_ERROR, "vkCreateImageView (%s): OutOfHostMemoryError: %s", loggingKey, e.what());
		throw;
	}
	catch (const vk::OutOfDeviceMemoryError& e) {
		debug(LOG_ERROR, "vkCreateImageView (%s): OutOfDeviceMemoryError: %s", loggingKey, e.what());
		throw;
	}
}

// throws a vk::SystemError on an unrecoverable error (like OOM)
static void createColorAttachmentImage(const vk::PhysicalDevice& physicalDevice, const vk::PhysicalDeviceMemoryProperties& memprops, const vk::Device& dev,
									const vk::Extent2D& swapchainSize, vk::SampleCountFlagBits msaaSamples, vk::Format colorFormat,
									vk::Image& colorImage, vk::DeviceMemory& colorImageMemory, vk::ImageView& colorImageView,
									const WZ_vk::DispatchLoaderDynamic& vkDynLoader, const char *loggingKey = "colorImage")
{
	createGPUImageAndViewInternal(physicalDevice, memprops, dev,
										 swapchainSize, msaaSamples, colorFormat,
										 vk::ImageUsageFlagBits::eTransientAttachment | vk::ImageUsageFlagBits::eColorAttachment,
										 vk::ImageAspectFlagBits::eColor,
										 colorImage, colorImageMemory, colorImageView,
										 vkDynLoader, loggingKey);
}

// throws a vk::SystemError on an unrecoverable error (like OOM)
static void createDepthStencilImage(const vk::PhysicalDevice& physicalDevice, const vk::PhysicalDeviceMemoryProperties& memprops, const vk::Device& dev,
									const vk::Extent2D& swapchainSize, vk::SampleCountFlagBits msaaSamples, vk::Format depthFormat,
									vk::Image& depthStencilImage, vk::DeviceMemory& depthStencilMemory, vk::ImageView& depthStencilView,
									const WZ_vk::DispatchLoaderDynamic& vkDynLoader, const char *loggingKey = "depthStencilImage",
									bool enableShaderSampling = false)
{
	vk::ImageUsageFlags usage = vk::ImageUsageFlagBits::eDepthStencilAttachment;
	if (enableShaderSampling)
	{
		usage |= vk::ImageUsageFlagBits::eSampled;
	}

	createGPUImageAndViewInternal(physicalDevice, memprops, dev,
										 swapchainSize, msaaSamples, depthFormat,
										 // FUTURE TODO: Add vk::ImageUsageFlagBits::eTransientAttachment once we get rid of stencil shadows entirely
										 usage,
										 vkImageAspectForFormat(depthFormat),
										 depthStencilImage, depthStencilMemory, depthStencilView,
										 vkDynLoader, loggingKey);
}

namespace
{

vk::SampleCountFlagBits toVkSampleCount(uint32_t samples)
{
	switch (samples)
	{
	case 2: return vk::SampleCountFlagBits::e2;
	case 4: return vk::SampleCountFlagBits::e4;
	case 8: return vk::SampleCountFlagBits::e8;
	case 16: return vk::SampleCountFlagBits::e16;
	case 32: return vk::SampleCountFlagBits::e32;
	case 64: return vk::SampleCountFlagBits::e64;
	default: return vk::SampleCountFlagBits::e1;
	}
}

void destroySurfaceGpuImage(VkRoot& root, VkSurfaceGpu& gpu)
{
	if (buffering_mechanism::isInitialized())
	{
		// Runtime ensure may recreate surfaces while command buffers still reference the
		// previous view/image/memory - defer until the frame slot is recycled.
		auto& frameResources = buffering_mechanism::get_current_resources();
		if (gpu.view)
		{
#if VK_HEADER_VERSION >= 301
			using ImageViewDestroy = vk::detail::ObjectDestroy<vk::Device, WZ_vk::DispatchLoaderDynamic>;
#else
			using ImageViewDestroy = vk::ObjectDestroy<vk::Device, WZ_vk::DispatchLoaderDynamic>;
#endif
			frameResources.image_view_to_delete.emplace_back(
				WZ_vk::UniqueImageView(gpu.view, ImageViewDestroy(root.dev, nullptr, root.vkDynLoader)));
			gpu.view = vk::ImageView();
		}
		if (gpu.image)
		{
			frameResources.image_to_delete.emplace_back(gpu.image);
			gpu.image = vk::Image();
		}
		if (gpu.memory)
		{
			frameResources.devicememory_to_free.emplace_back(gpu.memory);
			gpu.memory = vk::DeviceMemory();
		}
		return;
	}

	// Buffering gone (shutdown / post-idle hard reset after buffering_mechanism::destroy).
	if (gpu.view)
	{
		root.dev.destroyImageView(gpu.view, nullptr, root.vkDynLoader);
		gpu.view = vk::ImageView();
	}
	if (gpu.image)
	{
		root.dev.destroyImage(gpu.image, nullptr, root.vkDynLoader);
		gpu.image = vk::Image();
	}
	if (gpu.memory)
	{
		root.dev.freeMemory(gpu.memory, nullptr, root.vkDynLoader);
		gpu.memory = vk::DeviceMemory();
	}
}

const char* pipelineSurfaceDebugName(gfx_api::PipelineSurfaceId id)
{
	switch (id)
	{
	case gfx_api::PipelineSurfaceId::SceneColor: return "<scene image>";
	case gfx_api::PipelineSurfaceId::SceneMSAAColor: return "<scene msaa color>";
	case gfx_api::PipelineSurfaceId::SceneDepth: return "<scene depth stencil>";
	case gfx_api::PipelineSurfaceId::ShadowMap: return "<depth map>";
	case gfx_api::PipelineSurfaceId::SwapchainMSAAColor: return "<swapchain msaa color>";
	case gfx_api::PipelineSurfaceId::RangeRingSdf: return "<range ring sdf>";
	case gfx_api::PipelineSurfaceId::RangeRingSdfDepth: return "<range ring sdf depth>";
	case gfx_api::PipelineSurfaceId::RangeRingColor: return "<range ring color>";
	case gfx_api::PipelineSurfaceId::SmokeSlices: return "<smoke slices>";
	case gfx_api::PipelineSurfaceId::SmokeTint: return "<smoke tint>";
	case gfx_api::PipelineSurfaceId::HazeLight: return "<haze light>";
	case gfx_api::PipelineSurfaceId::AtmosphereColor: return "<atmosphere color>";
	default: return "<pipeline surface>";
	}
}

const char* pipelineSurfaceImageKey(gfx_api::PipelineSurfaceId id)
{
	switch (id)
	{
	case gfx_api::PipelineSurfaceId::SceneMSAAColor: return "sceneMSAAColorImage";
	case gfx_api::PipelineSurfaceId::SwapchainMSAAColor: return "swapchainMSAAColorImage";
	case gfx_api::PipelineSurfaceId::SceneDepth: return "sceneDepthStencilImage";
	default: return "pipelineSurfaceImage";
	}
}

} // namespace

void VkRoot::PipelineSurfaceAllocator::destroy(gfx_api::PipelineSurfaceId id, gfx_api::abstract_texture* /*texture*/)
{
	ASSERT_OR_RETURN(, id != gfx_api::PipelineSurfaceId::Count, "Invalid pipeline surface id");
	VkSurfaceGpu& gpu = root._surfaceGpu[static_cast<size_t>(id)];

	// the layout tracker is keyed by texture address, so drop the destroyed
	// image before a replacement at the same address inherits a stale layout
	root._frameLayoutTracker.eraseTexture(gpu.texture.get());

	if (buffering_mechanism::isInitialized())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		for (auto& cascadeView : gpu.cascadeViews)
		{
			frameResources.image_view_to_delete.emplace_back(std::move(cascadeView));
		}
	}
	gpu.cascadeViews.clear();

	// VMA-backed images: release via explicit destroy when buffering may be gone, else unique_ptr dtor.
	if (auto* rendered = dynamic_cast<VkRenderedImage*>(gpu.texture.get()))
	{
		if (!buffering_mechanism::isInitialized())
		{
			rendered->destroy(root.dev, root.allocator, root.vkDynLoader);
		}
	}
	else if (auto* depthMap = dynamic_cast<VkDepthMapImage*>(gpu.texture.get()))
	{
		if (!buffering_mechanism::isInitialized())
		{
			depthMap->destroy(root.dev, root.allocator, root.vkDynLoader);
		}
	}
	gpu.texture.reset();
	destroySurfaceGpuImage(root, gpu);
}

bool VkRoot::PipelineSurfaceAllocator::create(gfx_api::PipelineSurfaceId id, const gfx_api::ResolvedSurfaceSpec& createSpec,
	gfx_api::abstract_texture*& outTexture)
{
	outTexture = nullptr;
	ASSERT_OR_RETURN(false, id != gfx_api::PipelineSurfaceId::Count, "Invalid pipeline surface id");
	VkSurfaceGpu& gpu = root._surfaceGpu[static_cast<size_t>(id)];

	const vk::Format vkFormat = gfx_api::pixelFormatToVkFormat(createSpec.format);
	const vk::SampleCountFlagBits vkSamples = toVkSampleCount(createSpec.samples);
	const vk::Extent2D extent { createSpec.width, createSpec.height };

	try
	{
		switch (createSpec.provisionMode)
		{
		case gfx_api::SurfaceProvisionMode::WsiPresentColor:
			gpu.texture = std::make_unique<VkSwapchainColorSurface>(root, vkFormat);
			break;

		case gfx_api::SurfaceProvisionMode::WsiPresentDepth:
			createDepthStencilImage(root.physicalDevice, root.memprops, root.dev, extent, vkSamples, vkFormat,
				gpu.image, gpu.memory, gpu.view, root.vkDynLoader, "swapchainDepthStencilImage");
			gpu.texture = std::make_unique<VkSwapchainDepthSurface>(root, vkFormat, vkSamples);
			break;

		case gfx_api::SurfaceProvisionMode::Allocate:
			switch (createSpec.storageKind)
			{
			case gfx_api::SurfaceStorageKind::SampledColor2D:
			{
				auto* rendered = new VkRenderedImage(root, createSpec.width, createSpec.height, vkFormat,
					pipelineSurfaceDebugName(id));
				gpu.texture.reset(rendered);
				break;
			}
			case gfx_api::SurfaceStorageKind::StorageColor2D:
			{
				auto* rendered = new VkRenderedImage(root, createSpec.width, createSpec.height, vkFormat,
					pipelineSurfaceDebugName(id),
					vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eStorage);
				gpu.texture.reset(rendered);
				break;
			}
			case gfx_api::SurfaceStorageKind::MsaaColorAttachment:
				createColorAttachmentImage(root.physicalDevice, root.memprops, root.dev, extent, vkSamples, vkFormat,
					gpu.image, gpu.memory, gpu.view, root.vkDynLoader, pipelineSurfaceImageKey(id));
				gpu.texture = std::make_unique<VkAttachmentImage>(gpu.image, gpu.view, vkFormat, createSpec.width, createSpec.height, vkSamples,
					pipelineSurfaceDebugName(id));
				break;
			case gfx_api::SurfaceStorageKind::DepthStencilAttachment:
				createDepthStencilImage(root.physicalDevice, root.memprops, root.dev, extent, vkSamples, vkFormat,
					gpu.image, gpu.memory, gpu.view, root.vkDynLoader, pipelineSurfaceImageKey(id));
				gpu.texture = std::make_unique<VkAttachmentImage>(gpu.image, gpu.view, vkFormat, createSpec.width, createSpec.height, vkSamples,
					pipelineSurfaceDebugName(id));
				break;
			case gfx_api::SurfaceStorageKind::SampledDepthArray:
			{
				auto* depthMap = new VkDepthMapImage(root, createSpec.arrayLayers, createSpec.width, vkFormat,
					pipelineSurfaceDebugName(id));
				gpu.texture.reset(depthMap);
				for (uint32_t i = 0; i < createSpec.arrayLayers; ++i)
				{
					const auto imageViewCreateInfo = vk::ImageViewCreateInfo()
						.setImage(depthMap->object)
						.setViewType(vk::ImageViewType::e2DArray)
						.setFormat(vkFormat)
						.setComponents(vk::ComponentMapping())
						.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eDepth, 0, 1, i, 1));
					auto cascade_view = root.dev.createImageViewUnique(imageViewCreateInfo, nullptr, root.vkDynLoader);
					if (root.debugUtilsExtEnabled)
					{
						std::string imageViewName = "<depth cascade image view: " + std::to_string(i) + ">";
						vk::DebugUtilsObjectNameInfoEXT objectNameInfo;
						objectNameInfo.setObjectType(vk::ObjectType::eImageView);
						objectNameInfo.setObjectHandle(uint64_t(static_cast<VkImageView>(cascade_view.get())));
						objectNameInfo.setPObjectName(imageViewName.c_str());
						root.dev.setDebugUtilsObjectNameEXT(objectNameInfo, root.vkDynLoader);
					}
					gpu.cascadeViews.push_back(std::move(cascade_view));
				}
				break;
			}
			case gfx_api::SurfaceStorageKind::SampledDepth2D:
			{
				// Sample with depth-only aspect (matches ShadowMap cascade views).
				createGPUImageAndViewInternal(root.physicalDevice, root.memprops, root.dev, extent, vkSamples, vkFormat,
					vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled,
					vk::ImageAspectFlagBits::eDepth,
					gpu.image, gpu.memory, gpu.view, root.vkDynLoader, pipelineSurfaceImageKey(id));
				gpu.texture = std::make_unique<VkAttachmentImage>(gpu.image, gpu.view, vkFormat, createSpec.width, createSpec.height, vkSamples,
					pipelineSurfaceDebugName(id));
				break;
			}
			case gfx_api::SurfaceStorageKind::None:
				debug(LOG_ERROR, "Allocate surface %u has storageKind None", static_cast<unsigned>(id));
				return false;
			}
			break;
		}
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_ERROR, "Failed to create pipeline surface %u: %s", static_cast<unsigned>(id), e.what());
		destroy(id, nullptr);
		return false;
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Failed to create pipeline surface %u: %s", static_cast<unsigned>(id), e.what());
		destroy(id, nullptr);
		return false;
	}

	outTexture = gpu.texture.get();
	return outTexture != nullptr;
}

void VkRoot::PipelineSurfaceAllocator::prepareForSurfaceDestroy()
{
	// Defer framebuffer deletes only. Do not flush here — runtime ensure() must not
	// destroy FBs still referenced by in-flight command buffers. Hard-reset paths
	// (after waitForAllIdle) flush via reset* wrappers / destroySwapchain.
	root.clearFramebufferCache();
}

void VkRoot::PipelineSurfaceAllocator::onChanged()
{
	root.clearFramebufferCache();
	root.bumpRenderGraphEpoch();
}

void VkRoot::resetAllPipelineSurfaceSlots()
{
	PipelineSurfaceAllocator alloc(*this);
	_pipelineSurfaces.resetAll(alloc);
	// Hard-reset callers wait idle first. Flush FBs deferred by prepare so they die
	// before deferred attachment views/images are recycled (or before immediate
	// destroy when buffering is already gone).
	flushDeferredFramebufferDeletes();
}

void VkRoot::resetSwapchainPipelineSurfaceSlots()
{
	std::vector<gfx_api::PipelineSurfaceId> ids;
	gfx_api::collectPipelineSurfaceIdsByLifetime(gfx_api::SurfaceLifetimePolicy::SwapchainBound, ids);
	PipelineSurfaceAllocator alloc(*this);
	_pipelineSurfaces.resetIds(alloc, ids);
	// Hard-reset callers wait idle first. Flush FBs deferred by prepare so they die
	// before deferred attachment views/images are recycled (or before immediate
	// destroy when buffering is already gone).
	flushDeferredFramebufferDeletes();
}

bool VkRoot::setupDebugUtilsCallbacks(const std::vector<const char*>& extensions, PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr)
{
	// Verify that the requested extensions included VK_EXT_DEBUG_UTILS_EXTENSION_NAME
	bool requested_debug_utils_extension = std::any_of(extensions.begin(), extensions.end(),
				 [](const char *extensionName) { return (strcmp(extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0);});
	if (!requested_debug_utils_extension)
	{
		return false;
	}

	CreateDebugUtilsMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(static_cast<VkInstance>(inst), "vkCreateDebugUtilsMessengerEXT")));
	if (!CreateDebugUtilsMessenger)
	{
		// Failed to obtain vkCreateDebugReportCallbackEXT
		debug(LOG_INFO, "Could not find symbol: vkCreateDebugUtilsMessengerEXT\n");
		return false;
	}
	DestroyDebugUtilsMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(static_cast<VkInstance>(inst), "vkDestroyDebugUtilsMessengerEXT")));
	if (!DestroyDebugUtilsMessenger)
	{
		// Failed to obtain vkDestroyDebugReportCallbackEXT
		debug(LOG_INFO, "Could not find symbol: vkDestroyDebugUtilsMessengerEXT\n");
		return false;
	}

	VkDebugUtilsMessengerCreateInfoEXT dbgCreateInfo = {};
	dbgCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
	dbgCreateInfo.flags = 0;
	dbgCreateInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
	dbgCreateInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
	dbgCreateInfo.pfnUserCallback = WZDebugUtilsCallback;

	const VkResult err = CreateDebugUtilsMessenger(
												   static_cast<VkInstance>(inst),
												   &dbgCreateInfo,
												   nullptr,
												   &debugUtilsCallback);
	if (err != VK_SUCCESS)
	{
		debug(LOG_ERROR, "vkCreateDebugUtilsMessengerEXT failed with error: %d", (int)err);
		return false;
	}

	return true;
}

bool VkRoot::setupDebugReportCallbacks(const std::vector<const char*>& extensions, PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr)
{
	// Verify that the requested extensions included VK_EXT_DEBUG_REPORT_EXTENSION_NAME
	bool requested_debug_report_extension = std::any_of(extensions.begin(), extensions.end(),
				 [](const char *extensionName) { return (strcmp(extensionName, VK_EXT_DEBUG_REPORT_EXTENSION_NAME) == 0);});
	if (!requested_debug_report_extension)
	{
		return false;
	}

	CreateDebugReportCallback = reinterpret_cast<PFN_vkCreateDebugReportCallbackEXT>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(static_cast<VkInstance>(inst), "vkCreateDebugReportCallbackEXT")));
	if (!CreateDebugReportCallback)
	{
		// Failed to obtain vkCreateDebugReportCallbackEXT
		debug(LOG_INFO, "Could not find symbol: vkCreateDebugReportCallbackEXT\n");
		return false;
	}
	DestroyDebugReportCallback = reinterpret_cast<PFN_vkDestroyDebugReportCallbackEXT>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(static_cast<VkInstance>(inst), "vkDestroyDebugReportCallbackEXT")));
	if (!DestroyDebugReportCallback)
	{
		// Failed to obtain vkDestroyDebugReportCallbackEXT
		debug(LOG_INFO, "Could not find symbol: vkDestroyDebugReportCallbackEXT\n");
		return false;
	}
	dbgBreakCallback = reinterpret_cast<PFN_vkDebugReportMessageEXT>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(static_cast<VkInstance>(inst), "vkDebugReportMessageEXT")));
	if (!dbgBreakCallback)
	{
		// Failed to obtain vkDebugReportMessageEXT
		debug(LOG_INFO, "Could not find symbol: vkDebugReportMessageEXT\n");
		return false;
	}

	VkDebugReportCallbackCreateInfoEXT dbgCreateInfo = {};
	dbgCreateInfo.sType = VK_STRUCTURE_TYPE_DEBUG_REPORT_CREATE_INFO_EXT;
	dbgCreateInfo.pfnCallback = WZDebugReportCallback;
	dbgCreateInfo.flags = VK_DEBUG_REPORT_ERROR_BIT_EXT | VK_DEBUG_REPORT_DEBUG_BIT_EXT | VK_DEBUG_REPORT_FLAG_BITS_MAX_ENUM_EXT |
	VK_DEBUG_REPORT_WARNING_BIT_EXT; // |
	//VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT;

	const VkResult err = CreateDebugReportCallback(
												   static_cast<VkInstance>(inst),
												   &dbgCreateInfo,
												   nullptr,
												   &msgCallback);
	if (err != VK_SUCCESS)
	{
		debug(LOG_ERROR, "vkCreateDebugReportCallbackEXT failed with error: %d", (int)err);
		return false;
	}

	return true;
}

#if defined(VK_EXT_layer_settings)
std::vector<vk::LayerSettingEXT> VkRoot::initLayerSettings()
{
	std::vector<vk::LayerSettingEXT> result;
#ifdef WZ_OS_MAC
	// MoltenVK layer settings
	for (const auto &it : vulkan_mvk_layer_settings)
	{
		if (getenv(it.pSettingName) == nullptr)
		{
			result.push_back(it);
			debug(LOG_3D, "Setting [%s]:%s", it.pLayerName, it.pSettingName);
		}
		else
		{
			// environment variable is already set - log a warning, but allow it to take precedence
			debug(LOG_INFO, "Warning: Environment variable %s is already set, and will *not* be overridden", it.pSettingName);
		}
	}
#endif
	return result;
}
#endif

// Attempts to create a Vulkan instance (vk::Instance) with the specified extensions and layers
// If successful, sets the following variable in VkRoot:
//	- inst (vk::Instance)
bool VkRoot::createVulkanInstance(uint32_t apiVersion, const std::vector<const char*>& extensions, const std::vector<const char*>& _layers, PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr)
{
	appInfo = vk::ApplicationInfo()
	.setPNext(nullptr)
	.setPApplicationName("Warzone2100")
	.setApplicationVersion(1)
	.setPEngineName("Warzone2100")
	.setEngineVersion(1)
	.setApiVersion(apiVersion);

	// Now we can make the Vulkan instance
	instanceCreateInfo = vk::InstanceCreateInfo()
	  .setPNext(nullptr)
	  .setFlags({})
	  .setPpEnabledLayerNames(_layers.data())
	  .setEnabledLayerCount(static_cast<uint32_t>(_layers.size()))
	  .setPApplicationInfo(&appInfo)
	  .setPpEnabledExtensionNames(extensions.data())
	  .setEnabledExtensionCount(static_cast<uint32_t>(extensions.size())
	);

	bool requesting_debug_utils_extension = std::any_of(extensions.begin(), extensions.end(),
				[](const char *extensionName) { return (strcmp(extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0);});
	if (requesting_debug_utils_extension)
	{
		debugUtilsExtEnabled = true;

		// From the VK_EXT_debug_utils docs:
		// "To capture events that occur while creating or destroying an instance an application can link a VkDebugUtilsMessengerCreateInfoEXT structure to the pNext element of the VkInstanceCreateInfo structure given to vkCreateInstance."
		instanceDebugUtilsCallbacksInfo = VkDebugUtilsMessengerCreateInfoEXT{};
		instanceDebugUtilsCallbacksInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
		instanceDebugUtilsCallbacksInfo.flags = 0;
		instanceDebugUtilsCallbacksInfo.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
		instanceDebugUtilsCallbacksInfo.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
		instanceDebugUtilsCallbacksInfo.pfnUserCallback = WZDebugUtilsCallback;
		instanceCreateInfo.setPNext(&instanceDebugUtilsCallbacksInfo);
	}

#if defined(VK_KHR_portability_enumeration)
	bool requesting_portability_enumeration_extension = std::any_of(extensions.begin(), extensions.end(),
				 [](const char *extensionName) { return (strcmp(extensionName, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME) == 0);});
	if (requesting_portability_enumeration_extension)
	{
		// Must set VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR in flags
		instanceCreateInfo.setFlags(vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR);
	}
#endif

	PFN_vkCreateInstance _vkCreateInstance = reinterpret_cast<PFN_vkCreateInstance>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(nullptr, "vkCreateInstance")));
	if (!_vkCreateInstance)
	{
		// Failed to find vkCreateInstance
		debug(LOG_ERROR, "Could not find symbol: vkCreateInstance\n");
		return false;
	}

	debug(LOG_3D, "Using instance apiVersion: %s", VkhInfo::vulkan_apiversion_to_string(instanceCreateInfo.pApplicationInfo->apiVersion).c_str());
	std::string layersAsString;
	std::for_each(_layers.begin(), _layers.end(), [&layersAsString](const char *layer) {
		layersAsString += std::string(layer) + ",";
	});
	debug(LOG_3D, "Using layers: %s", layersAsString.c_str());
	std::string instanceExtensionsAsString;
	std::for_each(extensions.begin(), extensions.end(), [&instanceExtensionsAsString](const char *extension) {
		instanceExtensionsAsString += std::string(extension) + ",";
	});
	debug(LOG_3D, "Using instance extensions: %s", instanceExtensionsAsString.c_str());

#if defined(VK_EXT_layer_settings)
	std::vector<vk::LayerSettingEXT> layerSettings;
	vk::LayerSettingsCreateInfoEXT layerSettingsCreateInfo;
	bool requesting_layer_settings_extension = std::any_of(extensions.begin(), extensions.end(),
				 [](const char *extensionName) { return (strcmp(extensionName, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME) == 0);});
	if (requesting_layer_settings_extension)
	{
		layerSettings = initLayerSettings();
		layerSettingsCreateInfo.settingCount = static_cast<uint32_t>(layerSettings.size());
		layerSettingsCreateInfo.pSettings = layerSettings.data();
		layerSettingsCreateInfo.pNext = instanceCreateInfo.pNext;
		instanceCreateInfo.pNext = &layerSettingsCreateInfo;
		debug(LOG_3D, "Using layer settings, settingCount: %" PRIu32, layerSettingsCreateInfo.settingCount);
	}
#endif

	VkResult result = _vkCreateInstance(reinterpret_cast<const VkInstanceCreateInfo*>(&instanceCreateInfo), nullptr, reinterpret_cast<VkInstance*>(&inst));
	if (result != VK_SUCCESS)
	{
		// vkCreateInstance failed
		debug(LOG_ERROR, "vkCreateInstance failed with error: %s", to_string(vk::Result(result)).c_str());
		return false;
	}

	debugUtilsExtEnabled = requesting_debug_utils_extension;

	// Setup debug callbacks
	if (!debugCallbacksEnabled)
		return true;

	if (!setupDebugUtilsCallbacks(extensions, _vkGetInstanceProcAddr))
	{
		debug(LOG_3D, "Failed to initialize VK_EXT_debug_utils callbacks");
		if (!setupDebugReportCallbacks(extensions, _vkGetInstanceProcAddr))
		{
			debug(LOG_3D, "Failed to initialize VK_EXT_debug_report callbacks");
		}
	}

	return true;
}

struct VulkanDeviceBlocklistEntry
{
	struct VersionRange
	{
		optional<uint32_t> minVersion;
		optional<uint32_t> maxVersion;

		bool isWithinRange(uint32_t version) const;
	};
	optional<uint32_t> vendorID;
	optional<uint32_t> deviceID;
	optional<VersionRange> driverVersion;
	optional<VersionRange> apiVersion;
};

bool VulkanDeviceBlocklistEntry::VersionRange::isWithinRange(uint32_t version) const
{
	if (minVersion.has_value() && version < minVersion.value())
	{
		return false;
	}
	if (maxVersion.has_value() && version > maxVersion.value())
	{
		return false;
	}
	return minVersion.has_value() || maxVersion.has_value();
}

inline constexpr uint32_t kVendorIdAMD = 0x1002;
inline constexpr uint32_t kVendorIdIntel = 0x8086;
inline constexpr uint32_t kVendorIdNvidia = 0x10DE;

constexpr VulkanDeviceBlocklistEntry vulkanDeviceBlocklist[] = {
	// Block old Intel drivers due to crashes (by checking for ones that support < Vulkan 1.2.0 - these should be very old)
	{ kVendorIdIntel, nullopt, nullopt, VulkanDeviceBlocklistEntry::VersionRange{nullopt, /* maxVersion */ (VK_MAKE_VERSION(1, 2, 0))-1} }
	// Block old Nvidia drivers due to crashes (by checking for ones that support < Vulkan 1.2.0 - these should be very old)
	, { kVendorIdNvidia, nullopt, nullopt, VulkanDeviceBlocklistEntry::VersionRange{nullopt, /* maxVersion */ (VK_MAKE_VERSION(1, 2, 0))-1} }
	// Block old AMD drivers due to crashes (by checking for ones that support < Vulkan 1.1.0 - these should be very old)
	, { kVendorIdAMD, nullopt, nullopt, VulkanDeviceBlocklistEntry::VersionRange{nullopt, /* maxVersion */ (VK_MAKE_VERSION(1, 1, 0))-1} }

#if defined(WZ_OS_WIN)
	// Block specific older Windows Nvidia driver version (1892728832 => 451.67.0.0) that crashes when recreating swapchain (in vkDestroySwapchainKHR)
	, { kVendorIdNvidia, nullopt, VulkanDeviceBlocklistEntry::VersionRange{1892728832, 1892728832}, nullopt }
#endif

#if defined(WZ_OS_MAC)
	// Block Vulkan (via MoltenVK) on Intel graphics on macOS (due to crashes)
	, { kVendorIdIntel, nullopt, nullopt, nullopt }
#endif
};

static bool isOnVulkanDeviceBlocklist(const vk::PhysicalDeviceProperties& deviceProperties)
{
	for (const auto& blocklistEntry : vulkanDeviceBlocklist)
	{
		bool matchedAValue = false;

		if (blocklistEntry.vendorID.has_value())
		{
			if (deviceProperties.vendorID != blocklistEntry.vendorID.value())
			{
				continue;
			}
			matchedAValue = true;
		}

		if (blocklistEntry.deviceID.has_value())
		{
			if (deviceProperties.deviceID != blocklistEntry.deviceID.value())
			{
				continue;
			}
			matchedAValue = true;
		}

		if (blocklistEntry.driverVersion.has_value())
		{
			if (!blocklistEntry.driverVersion.value().isWithinRange(deviceProperties.driverVersion))
			{
				continue;
			}
			matchedAValue = true;
		}

		if (blocklistEntry.apiVersion.has_value())
		{
			if (!blocklistEntry.apiVersion.value().isWithinRange(deviceProperties.apiVersion))
			{
				continue;
			}
			matchedAValue = true;
		}

		if (matchedAValue)
		{
			return true;
		}
	}

	return false;
}

// WZ-specific functions for rating / determining requirements
int rateDeviceSuitability(const vk::PhysicalDevice &device, const vk::SurfaceKHR &surface, const WZ_vk::DispatchLoaderDynamic &vkDynLoader)
{
	const auto deviceProperties = device.getProperties(vkDynLoader);
	vk::PhysicalDeviceFeatures deviceFeatures = device.getFeatures(vkDynLoader);

	int score = 0;

	// Discrete GPUs have a significant performance advantage
	if (deviceProperties.deviceType == vk::PhysicalDeviceType::eDiscreteGpu)
	{
		score += 1000000; // picked a number greater than the max seen maxImageDimension2D value: https://vulkan.gpuinfo.org/displaydevicelimit.php?name=maxImageDimension2D
	}

	// Integrated GPUs should still be preferred over CPU types
	if (deviceProperties.deviceType == vk::PhysicalDeviceType::eIntegratedGpu)
	{
		score += 100000; // picked a number greater than the max seen maxImageDimension2D value: https://vulkan.gpuinfo.org/displaydevicelimit.php?name=maxImageDimension2D (but less than the dedicated gpu number above)
	}

	// Maximum possible size of textures affects graphics quality
	score += deviceProperties.limits.maxImageDimension2D;

	// Requires: deviceProperties.apiVersion >= minSupportedVulkanVersion
	if (!VK_VERSION_GREATER_THAN_OR_EQUAL(deviceProperties.apiVersion, minSupportedVulkanVersion))
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Insufficient apiVersion (%s)", deviceProperties.deviceID, deviceProperties.deviceName.data(), VkhInfo::vulkan_apiversion_to_string(deviceProperties.apiVersion).c_str());
		return 0;
	}

	// Requires: limits.maxDescriptorSetUniformBuffers >= minRequired_DescriptorSetUniformBuffers
	if (deviceProperties.limits.maxDescriptorSetUniformBuffers < minRequired_DescriptorSetUniformBuffers)
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Insufficient maxDescriptorSetUniformBuffers (%" PRIu32 ")", deviceProperties.deviceID, deviceProperties.deviceName.data(), deviceProperties.limits.maxDescriptorSetUniformBuffers);
		return 0;
	}

	// Requires: limits.maxDescriptorSetUniformBuffersDynamic >= minRequired_DescriptorSetUniformBuffersDynamic
	if (deviceProperties.limits.maxDescriptorSetUniformBuffersDynamic < minRequired_DescriptorSetUniformBuffersDynamic)
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Insufficient maxDescriptorSetUniformBuffersDynamic (%" PRIu32 ")", deviceProperties.deviceID, deviceProperties.deviceName.data(), deviceProperties.limits.maxDescriptorSetUniformBuffersDynamic);
		return 0;
	}

	// Requires: limits.maxBoundDescriptorSets >= minRequired_BoundDescriptorSets
	if (deviceProperties.limits.maxBoundDescriptorSets < minRequired_BoundDescriptorSets)
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Insufficient maxBoundDescriptorSets (%" PRIu32 ")", deviceProperties.deviceID, deviceProperties.deviceName.data(), deviceProperties.limits.maxBoundDescriptorSets);
		return 0;
	}

	// Requires: limits.maxViewports >= minRequired_Viewports
	if (deviceProperties.limits.maxViewports < minRequired_Viewports)
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Insufficient maxViewports (%" PRIu32 ")", deviceProperties.deviceID, deviceProperties.deviceName.data(), deviceProperties.limits.maxViewports);
		return 0;
	}

	// Requires: limits.maxColorAttachments >= minRequired_ColorAttachments
	if (deviceProperties.limits.maxColorAttachments < minRequired_ColorAttachments)
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Insufficient maxColorAttachments (%" PRIu32 ")", deviceProperties.deviceID, deviceProperties.deviceName.data(), deviceProperties.limits.maxColorAttachments);
		return 0;
	}

	// Requires: samplerAnisotropy
	if (!deviceFeatures.samplerAnisotropy)
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: No samplerAnisotropy support", deviceProperties.deviceID, deviceProperties.deviceName.data());
		return 0;
	}

	// depthBiasClamp - desired, but not required
	if (deviceFeatures.depthBiasClamp)
	{
		score += 10;
	}

	// Ensure device has required queue families
	QueueFamilyIndices indices = findQueueFamilies(device, surface, vkDynLoader);
	if (!indices.isComplete())
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Unable to find a queue family with eGraphics and eCompute, plus a present queue", deviceProperties.deviceID, deviceProperties.deviceName.data());
		return 0;
	}
	if (indices.graphicsFamily.value() == indices.presentFamily.value())
	{
		// For performance reasons: prefer a physical device that supports drawing and presentation in the same queue
		score += 100;
	}

	// Check that device supports `deviceExtensions`
	if (!checkDeviceExtensionSupport(device, deviceExtensions, vkDynLoader))
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Missing required device extension(s)", deviceProperties.deviceID, deviceProperties.deviceName.data());
		return 0;
	}

	// Check that swapchain is suitable
	try {
		SwapChainSupportDetails swapChainSupportDetails = querySwapChainSupport(device, surface, vkDynLoader);
		if (swapChainSupportDetails.formats.empty() || swapChainSupportDetails.presentModes.empty())
		{
			if (swapChainSupportDetails.formats.empty())
			{
				debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Empty swapchain formats?", deviceProperties.deviceID, deviceProperties.deviceName.data());
			}
			if (swapChainSupportDetails.presentModes.empty())
			{
				debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: Empty swapchain presentModes?", deviceProperties.deviceID, deviceProperties.deviceName.data());
			}
			return 0;
		}
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_3D, "Excluding deviceID [%" PRIu32 "] (%s) because: querySwapChainSupport failed with error: %s", deviceProperties.deviceID, deviceProperties.deviceName.data(), e.what());
		return 0;
	}

	if (isOnVulkanDeviceBlocklist(deviceProperties))
	{
		debug(LOG_INFO, "Excluding deviceID [%" PRIu32 "] (\"%s\", apiVersion: %s, driverVersion: %" PRIu32 ", vendorID: %" PRIu32 ") because: on Vulkan blocklist - please update your driver", deviceProperties.deviceID, deviceProperties.deviceName.data(), VkhInfo::vulkan_apiversion_to_string(deviceProperties.apiVersion).c_str(), deviceProperties.driverVersion, deviceProperties.vendorID);
		return 0;
	}

	if (deviceProperties.deviceType == vk::PhysicalDeviceType::eCpu && deviceProperties.vendorID == 0x10005)
	{
		if (strncmp("llvmpipe", deviceProperties.deviceName, strlen("llvmpipe")) == 0)
		{
			// allow llvmpipe, but prioritize it last
			score = std::min<int>(1, score);
		}
	}

	return score;
}

// General function that uses WZ-specific functions
vk::PhysicalDevice VkRoot::pickPhysicalDevice()
{
	ASSERT(inst, "Instance is null");
	ASSERT(surface, "Surface is null");

	const auto physicalDevices = inst.enumeratePhysicalDevices(vkDynLoader);
	if (physicalDevices.empty())
	{
		throw std::runtime_error("No physical devices with Vulkan support detected");
	}

	// Use an ordered map to automatically sort candidates by increasing score
	std::multimap<int, vk::PhysicalDevice> candidates;

	for (const auto& device : physicalDevices)
	{
		int score = rateDeviceSuitability(device, surface, vkDynLoader);
		candidates.insert(std::make_pair(score, device));
	}

	// Check if the best candidate is suitable at all
	if (candidates.rbegin()->first > 0)
	{
		return candidates.rbegin()->second;
	}
	else
	{
		throw std::runtime_error("Failed to find a suitable GPU!");
	}
}

void VkRoot::handleWindowSizeChange(unsigned int oldWidth, unsigned int oldHeight, unsigned int newWidth, unsigned int newHeight)
{
	(void)oldWidth;
	(void)oldHeight;
	(void)newWidth;
	(void)newHeight;
	_screenFrameCoordinator.markDrawableSizeDirty();
	// Do not recreate swapchain here (causes validation issues on some screens).
	// finishScreenFrame() detects the mismatch and recreates safely.
}

std::pair<uint32_t, uint32_t> VkRoot::getDrawableDimensions()
{
	return {swapchainSize.width, swapchainSize.height};
}

bool VkRoot::shouldDraw()
{
	// check for > 1 here because we use 1,1 in place of a 0,0 swapchain size to avoid other issues
	return static_cast<bool>(swapchain)
		&& swapchainSize.width > 1
		&& swapchainSize.height > 1;
}

void VkRoot::shutdown()
{
	closeQueueDebugLabels();
	// No labels without a device (_initialize() enables them again)
	debugQueueLabelsEnabled = false;
	debugCmdLabelsEnabled = false;
	_screenFrameOpen = false;
	destroySwapchainAndSwapchainSpecificStuff(true);
	// ShadowMap and other non-swapchain surfaces after swapchain/buffering teardown (GPU idle, FBs flushed).
	resetAllPipelineSurfaceSlots();

	destroyGpuTimingQueryPool();
	destroyGpuPassTimingQueryPool();
	destroyPerfQueryPool();

	if (dev)
	{
		for (auto& pipelineInfo : createdPipelines)
		{
			for (auto& pipeline : pipelineInfo.renderPassPSO)
			{
				if (pipeline)
				{
					delete pipeline;
				}
			}
		}
		createdPipelines.clear();
		currentComputePSO = nullptr;
		for (auto& entry : createdComputePipelines)
		{
			delete entry.pso;
		}
		createdComputePipelines.clear();

		// ShadowMap was reset above; swapchain/scene surfaces were reset in destroySwapchain.
		// destroy default depth map texture
		if (pDefaultDepthMapTexture)
		{
			pDefaultDepthMapTexture->destroy(dev, allocator, vkDynLoader);
			delete pDefaultDepthMapTexture;
			pDefaultDepthMapTexture = nullptr;
		}
	}
	else
	{
		ASSERT(createdPipelines.empty(), "No device, but createdPipelines is not empty??");
	}

	// destroy allocator
	if (allocator != VK_NULL_HANDLE)
	{
		vmaDestroyAllocator(allocator);
		allocator = VK_NULL_HANDLE;
	}

	// destroy logical device
	if (dev)
	{
		dev.destroy(nullptr, vkDynLoader);
		dev = vk::Device();
	}

	// destroy surface
	if (surface)
	{
		inst.destroySurfaceKHR(surface, nullptr, vkDynLoader);
		surface = vk::SurfaceKHR();
	}

#if defined(WZ_DEBUG_GFX_API_LEAKS)
	if (!debugLiveTextures.empty())
	{
		// Some textures were not properly freed before Vulkan context shutdown
		for (auto texture : debugLiveTextures)
		{
			debug(LOG_ERROR, "Texture resource not cleaned up: %p (name: %s)", (const void*)texture, texture->debugName.c_str());
		}
		ASSERT(debugLiveTextures.empty(), "There are %zu textures that were not cleaned up.", debugLiveTextures.size());
	}
#endif

	// destroy instance
	if (inst)
	{
		// destroy debug callback
		if (debugUtilsCallback)
		{
			DestroyDebugUtilsMessenger(static_cast<VkInstance>(inst), debugUtilsCallback, nullptr);
			debugUtilsCallback = 0;
		}
		if (msgCallback)
		{
			DestroyDebugReportCallback(static_cast<VkInstance>(inst), msgCallback, nullptr);
			msgCallback = 0;
		}

		inst.destroy(nullptr, vkDynLoader);
		inst = vk::Instance();
	}
}

// Generally-speaking, this should only be used in very specific cases where whole chunks of the swapchain etc setup are being torn down / recreated
void VkRoot::waitForAllIdle()
{
	if (!dev)
	{
		// Logical device is null - return
		return;
	}

	if (graphicsQueue)
	{
		graphicsQueue.waitIdle(vkDynLoader);
	}
	if (presentQueue && presentQueue != graphicsQueue)
	{
		presentQueue.waitIdle(vkDynLoader);
	}
	dev.waitIdle(vkDynLoader);
}

void VkRoot::finalizeActiveRecording()
{
	if (!dev || !buffering_mechanism::isInitialized())
	{
		hasActivePass = false;
		_activePassTargetsSwapchain = false;
		frameHasDrawCommands = false;
		currentPSO = nullptr;
		currentRenderPassId = INVALID_RENDER_PASS_ID;
		return;
	}

	auto& frameResources = buffering_mechanism::get_current_resources();

	if (hasActivePass && isComputePassActive())
	{
		if (frameResources.drawCmdBufferBegun)
		{
			perfSamplePassEnd(frameResources.drawCmdBuffer());
			frameResources.endDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::Pass);
		}
		setComputePassActive(false);
		_activePassDesc = nullptr;
		currentComputePSO = nullptr;
	}
	else if (hasActivePass)
	{
		if (frameResources.drawCmdBufferBegun)
		{
			frameResources.drawCmdBuffer().endRenderPass(vkDynLoader);
		}
		_activeDynamicFramebuffer = vk::Framebuffer();

		if (_activePassTargetsSwapchain)
		{
			_frameLayoutTracker.noteSwapchainWrite();
			if (auto* swapchainColor = getPipelineSurface(gfx_api::PipelineSurfaceId::SwapchainColor))
			{
				setImageLayout(swapchainColor, vk::ImageLayout::eColorAttachmentOptimal);
			}
		}
	}

	hasActivePass = false;
	_activePassTargetsSwapchain = false;
	frameHasDrawCommands = false;
	currentPSO = nullptr;
	currentRenderPassId = INVALID_RENDER_PASS_ID;

	if (frameResources.drawCmdBufferBegun)
	{
		writeGpuTimingEndIfOpen(frameResources.drawCmdBuffer());
	}
	frameResources.endDrawCmdBufferIfRecording();
	frameResources.endCopyCmdBufferIfRecording();
	frameResources.streamedVertexBufferAllocator.unmapAutomappedMemory();
	frameResources.uniformBufferAllocator.unmapAutomappedMemory();
}

// Texture and buffer uploads are recorded into the current ring slot's copy command
// buffer, with pixel data in that slot's staging allocator. Both are destroyed by
// buffering_mechanism::destroy(), and uploads are never re-recorded, so discarding
// them leaves images permanently in VK_IMAGE_LAYOUT_UNDEFINED. Submit them first.
// The subsequent waitForAllIdle() guarantees completion before teardown.
void VkRoot::submitPendingTransferWork()
{
	if (!buffering_mechanism::isInitialized() || !graphicsQueue)
	{
		return;
	}

	auto& frameResources = buffering_mechanism::get_current_resources();
	if (!frameResources.copyCmdBufferBegun)
	{
		return;
	}

	frameResources.sealTransferStream(vkDynLoader);

	const auto cmdBuffers = std::array<vk::CommandBuffer, 1> { frameResources.copyCmdBuffer() };
	auto submitInfo = vk::SubmitInfo()
		.setCommandBufferCount(static_cast<uint32_t>(cmdBuffers.size()))
		.setPCommandBuffers(cmdBuffers.data());
	graphicsQueue.submit(submitInfo, frameResources.previousSubmission, vkDynLoader);
	frameResources.copyCmdBufferSubmittedSincePoolReset = true;
	frameResources.transferWorkRecorded = false;
}

void VkRoot::destroySwapchainAndSwapchainSpecificStuff(bool doDestroySwapchain)
{
	if (!dev)
	{
		// Logical device is null - return
		return;
	}

	submitPendingTransferWork();
	finalizeActiveRecording();
	waitForAllIdle();
	_screenshotReadback.shutdown();
	destroyDynamicRenderPasses();
	flushDeferredFramebufferDeletes();

	if (pDefaultTexture)
	{
		delete pDefaultTexture;
		pDefaultTexture = nullptr;
	}
	if (pDefaultArrayTexture)
	{
		delete pDefaultArrayTexture;
		pDefaultArrayTexture = nullptr;
	}

	resetSwapchainPipelineSurfaceSlots();

	buffering_mechanism::destroy(dev, vkDynLoader);

	resetImageLayoutTracker();

	for (auto& imgview : swapchainImageView)
	{
		dev.destroyImageView(imgview, nullptr, vkDynLoader);
	}
	swapchainImageView.clear();
	swapchainImages.clear();

	if(doDestroySwapchain && swapchain)
	{
		dev.destroySwapchainKHR(swapchain, nullptr, vkDynLoader);
		swapchain = vk::SwapchainKHR();
	}

	// Swapchain resources are gone; mark the drawable invalid so shouldDraw() and game
	// code skip recording until createSwapchain() restores a live swapchain.
	swapchainSize = vk::Extent2D{1, 1};
	_screenFrameCoordinator.presentation().invalidateCachedExtentLimits();
	_screenFrameCoordinator.markDrawableSizeDirty();
	setRenderGraphExecuting(false);
}

// recreate surface + swapchain
void VkRoot::handleSurfaceLost()
{
	debug(LOG_3D, "handleSurfaceLost()");

	destroySwapchainAndSwapchainSpecificStuff(true);

	// destroy surface
	if (surface)
	{
		inst.destroySurfaceKHR(surface, nullptr, vkDynLoader);
		surface = vk::SurfaceKHR();
	}

	if (!createSurface())
	{
		debug(LOG_FATAL, "createSurface() failed");
		WZ_THROW_VK_RESULT_EXCEPTION(vk::Result::eErrorInitializationFailed, "createSurface() failed");
	}

	debugInfo.Output_SurfaceInformation(physicalDevice, surface, vkDynLoader);

	auto newSurfaceQueueFamilyIndices = findQueueFamilies(physicalDevice, surface, vkDynLoader);
	if (!newSurfaceQueueFamilyIndices.isComplete())
	{
		debug(LOG_FATAL, "Failed to get new graphics and presentation queue indices");
		WZ_THROW_VK_RESULT_EXCEPTION(vk::Result::eIncomplete, "Failed to get new graphics and presentation queue indices");
	}
	if ((newSurfaceQueueFamilyIndices.graphicsFamily.value() != queueFamilyIndices.graphicsFamily.value())
		|| (newSurfaceQueueFamilyIndices.presentFamily.value() != queueFamilyIndices.presentFamily.value()))
	{
		// If the graphicsFamily or presentFamily queue indicies do not match what was previously used
		// to create the current logical device, we probably(?) can't reuse it - fail out for now
		debug(LOG_FATAL, "New graphics and presentation queue indices do not match those used to create the logical device");
		WZ_THROW_VK_RESULT_EXCEPTION(vk::Result::eErrorUnknown, "New graphics and presentation queue indices do not match those used to create the logical device");
	}

	try {
		createSwapchain(false);
	}
	catch (const vk::SystemError &e) {
		// Encountered an unrecoverable error trying to create the swapchain
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "createSwapchain() failed - unrecoverable Vulkan error: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		throw;
	}
	catch (const std::exception &e) {
		// Encountered some other exception (possibly bad_alloc, etc)
		debug(LOG_ERROR, "createSwapchain() failed with an exception: %s", e.what());
		throw;
	}

	try {
		rebuildPipelinesIfNecessary();
	}
	catch (const vk::SystemError &e)
	{
		// Encountered an unrecoverable error trying to rebuild pipelines
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "rebuildPipelinesIfNecessary() failed: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		errorHandlingDepth.pop_back();
		throw;
	}
}

// throws a vk::SystemError on an unrecoverable error (like OOM)
void VkRoot::createNewSwapchainAndSwapchainSpecificStuff(const vk::Result& reason)
{
	// ensure we don't end up in endless recursion because of failures
	if (errorHandlingDepth.size() > maxErrorHandlingDepth)
	{
		std::stringstream reasonsStr;
		for (const auto& _reason : errorHandlingDepth)
		{
			reasonsStr << to_string(_reason) << ";";
		}
		debug(LOG_FATAL, "createNewSwapchainAndSwapchainSpecificStuff failed with recursive depth: %zu; [%s]", errorHandlingDepth.size(), reasonsStr.str().c_str());
		WZ_THROW_VK_RESULT_EXCEPTION(vk::Result::eErrorUnknown, "Recursion limit");
	}
	errorHandlingDepth.push_back(reason);

	try {
		destroySwapchainAndSwapchainSpecificStuff(false);
	}
	catch (const vk::SystemError &e)
	{
		// Encountered an unrecoverable error trying to destroy swapchain resources
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "destroySwapchainAndSwapchainSpecificStuff() failed - unrecoverable Vulkan error: %s - %s", vk::to_string(resultErr).c_str(), e.what());
		errorHandlingDepth.pop_back();
		throw;
	}

	try {
		createSwapchain(true);
	}
	catch (const vk::SystemError &e)
	{
		// Encountered an unrecoverable error trying to create the swapchain
		auto resultErr = static_cast<vk::Result>(e.code().value());
		if (resultErr == vk::Result::eSuboptimalKHR)
		{
			debug(LOG_3D, "createSwapchain() failed with error: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		}
		else
		{
			debug(LOG_ERROR, "createSwapchain() failed - unrecoverable Vulkan error: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		}
		errorHandlingDepth.pop_back();
		throw;
	}
	catch (const std::exception &e)
	{
		// Encountered some other exception (possibly bad_alloc, etc)
		debug(LOG_ERROR, "createSwapchain() failed with an exception: %s", e.what());
		errorHandlingDepth.pop_back();
		throw;
	}

	try {
		rebuildPipelinesIfNecessary();
	}
	catch (const vk::SystemError &e)
	{
		// Encountered an unrecoverable error trying to rebuild pipelines
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "rebuildPipelinesIfNecessary() failed: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		errorHandlingDepth.pop_back();
		throw;
	}

	errorHandlingDepth.pop_back();
}

vk::SurfaceFormatKHR chooseSwapSurfaceFormat(const std::vector<vk::SurfaceFormatKHR>& availableFormats)
{
	const auto desiredFormats = std::array<vk::SurfaceFormatKHR, 4> {
		vk::SurfaceFormatKHR{ vk::Format::eA2B10G10R10UnormPack32, vk::ColorSpaceKHR::eSrgbNonlinear },
		vk::SurfaceFormatKHR{ vk::Format::eA2R10G10B10UnormPack32, vk::ColorSpaceKHR::eSrgbNonlinear },
		vk::SurfaceFormatKHR{ vk::Format::eB8G8R8A8Unorm, vk::ColorSpaceKHR::eSrgbNonlinear },
		vk::SurfaceFormatKHR{ vk::Format::eR8G8B8A8Unorm, vk::ColorSpaceKHR::eSrgbNonlinear }
	};

	if(availableFormats.size() == 1
	   && availableFormats[0].format == vk::Format::eUndefined)
	{
		// don't appear to be any preferred formats, so create one
		vk::SurfaceFormatKHR format;
		format.colorSpace = vk::ColorSpaceKHR::eSrgbNonlinear;
		format.format = vk::Format::eB8G8R8A8Unorm;
		return format;
	}
	else
	{

		for (const auto& desiredFormat : desiredFormats)
		{
			for (const auto& availableFormat : availableFormats)
			{
				if(availableFormat.format == desiredFormat.format && availableFormat.colorSpace == desiredFormat.colorSpace)
				{
					return availableFormat;
				}
			}
		}


		for (const auto& desiredFormat : desiredFormats)
		{
			for (const auto& availableFormat : availableFormats)
			{
				if(availableFormat.format == desiredFormat.format)
				{
					debug(LOG_3D, "Desired format + colorSpace is not supported. Selecting desired format (%s) with colorSpace: %s", to_string(desiredFormat.format).c_str(), to_string(availableFormat.colorSpace).c_str());
					return availableFormat;
				}
			}
		}
	}

	debug(LOG_3D, "Desired format is not supported. Selecting format: %s - %s", to_string(availableFormats[0].format).c_str(), to_string(availableFormats[0].colorSpace).c_str());
	return availableFormats[0];
}

std::string to_string(gfx_api::context::swap_interval_mode swapMode)
{
	switch (swapMode)
	{
		case gfx_api::context::swap_interval_mode::immediate:
			return "immediate";
		case gfx_api::context::swap_interval_mode::vsync:
			return "vsync";
		case gfx_api::context::swap_interval_mode::adaptive_vsync:
			return "adaptive vsync";
	}
	return "n/a";
}

bool findBestAvailablePresentModeForSwapMode(const std::vector<vk::PresentModeKHR>& availablePresentModes, gfx_api::context::swap_interval_mode swapMode, vk::PresentModeKHR& outputPresentMode)
{
	std::vector<vk::PresentModeKHR> presentModes;
	switch (swapMode)
	{
		case gfx_api::context::swap_interval_mode::immediate:
			// If vsync is disabled, prefer VK_PRESENT_MODE_IMMEDIATE_KHR; fallback to VK_PRESENT_MODE_MAILBOX_KHR
			presentModes = { vk::PresentModeKHR::eImmediate, vk::PresentModeKHR::eMailbox };
			break;
		case gfx_api::context::swap_interval_mode::vsync:
			presentModes = { vk::PresentModeKHR::eFifo };
			break;
		case gfx_api::context::swap_interval_mode::adaptive_vsync:
			presentModes = { vk::PresentModeKHR::eFifoRelaxed };
			break;
	}

	for (const auto& presentMode : presentModes)
	{
		if(std::find(availablePresentModes.begin(), availablePresentModes.end(), presentMode) != availablePresentModes.end())
		{
			// presentMode was found - return it
			outputPresentMode = presentMode;
			return true;
		}
	}

	// VK_PRESENT_MODE_FIFO_KHR is *required* to be supported, so fall back to it
	if(std::find(availablePresentModes.begin(), availablePresentModes.end(), vk::PresentModeKHR::eFifo) == availablePresentModes.end())
	{
		// vk::PresentModeKHR::eFifo is unsupported??
		debug(LOG_FATAL, "vk::PresentModeKHR::eFifo does not appear to be supported?? Aborting.");
		abort();
	}
	outputPresentMode = vk::PresentModeKHR::eFifo;
	return false;
}

gfx_api::context::swap_interval_mode from_vk_presentmode(vk::PresentModeKHR presentMode)
{
	switch (presentMode)
	{
		case vk::PresentModeKHR::eImmediate:
		case vk::PresentModeKHR::eMailbox:
			return gfx_api::context::swap_interval_mode::immediate;
		case vk::PresentModeKHR::eFifo:
			return gfx_api::context::swap_interval_mode::vsync;
		case vk::PresentModeKHR::eFifoRelaxed:
			return gfx_api::context::swap_interval_mode::adaptive_vsync;
		default:
			debug(LOG_ERROR, "Unhandled vk::PresentModeKHR value: %s", to_string(presentMode).c_str());
	}
	return gfx_api::context::swap_interval_mode::vsync; // prevent warning
}

bool VkRoot::setSwapInterval(gfx_api::context::swap_interval_mode newSwapMode, const SetSwapIntervalCompletionHandler& completionHandler)
{
	ASSERT(physicalDevice, "Physical device is null");
	ASSERT(surface, "Surface is null");

	SwapChainSupportDetails swapChainSupport = querySwapChainSupport(physicalDevice, surface, vkDynLoader);
	vk::PresentModeKHR desiredPresentMode = vk::PresentModeKHR::eFifo;
	if (!findBestAvailablePresentModeForSwapMode(swapChainSupport.presentModes, newSwapMode, desiredPresentMode))
	{
		// unable to find a best available presentation mode for the desired swap mode, so return false
		debug(LOG_WARNING, "Unable to find best available presentation mode for swapmode: %s", to_string(newSwapMode).c_str());
		return false;
	}

	if (swapchain && (desiredPresentMode == presentMode))
	{
		// nothing to do - already in this mode
		debug(LOG_3D, "Ignoring request to set presentation mode to current presentation mode: %s", to_string(desiredPresentMode).c_str());
		return true;
	}

	// queue swap-mode change
	queuedSwapModeChange = { newSwapMode, completionHandler };
	return true;
}

gfx_api::context::swap_interval_mode VkRoot::getSwapInterval() const
{
	return from_vk_presentmode(presentMode);
}

static uint32_t getVKSuggestedDefaultDepthBufferResolution(const vk::PhysicalDeviceProperties &physicalDeviceProperties, const vk::PhysicalDeviceMemoryProperties& memprops);

// throws a vk::SystemError on an unrecoverable error (like OOM)
void VkRoot::createSwapchain(bool allowHandleSurfaceLost)
{
	ASSERT(backend_impl, "Backend implementation is null");
	ASSERT(physicalDevice, "Physical device is null");
	ASSERT(surface, "Surface is null");
	ASSERT(dev, "Logical device is null");
	ASSERT(allocator != VK_NULL_HANDLE, "Allocator is null");
	ASSERT(graphicsQueue, "Graphics queue not initialized");
	ASSERT(presentQueue, "Presentation queue not initialized");
	ASSERT(queueFamilyIndices.isComplete(), "Did not receive complete indices from findQueueFamilies");

	debug(LOG_3D, "createSwapchain()");

	currentSwapchainIndex = 0;
	SwapChainSupportDetails swapChainSupport;
	try {
		swapChainSupport = querySwapChainSupport(physicalDevice, surface, vkDynLoader);
	}
	catch (const vk::SurfaceLostKHRError &e)
	{
		if (allowHandleSurfaceLost)
		{
			debug(LOG_INFO, "Querying swapchain support failed with ErrorSurfaceLostKHR - must recreate surface + swapchain: %s", e.what());
			// recreate surface + swapchain
			handleSurfaceLost(); // will throw if unsuccessful
		}
		else
		{
			debug(LOG_ERROR, "Querying swapchain support failed with error: %s", e.what());
			throw;
		}
	}
	catch (const vk::SystemError &e)
	{
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "Querying swapchain support failed with error: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		throw;
	}

	_screenFrameCoordinator.presentation().updateCachedExtentLimits(swapChainSupport.capabilities);

	if (!findBestAvailablePresentModeForSwapMode(swapChainSupport.presentModes, swapMode, presentMode))
	{
		debug(LOG_WARNING, "Unable to find best available presentation mode for swapmode: %s", to_string(swapMode).c_str());

		// VK_PRESENT_MODE_FIFO_KHR is *required* to be supported, so fall back to it
		if(std::find(swapChainSupport.presentModes.begin(), swapChainSupport.presentModes.end(), vk::PresentModeKHR::eFifo) == swapChainSupport.presentModes.end())
		{
			// vk::PresentModeKHR::eFifo is unsupported??
			debug(LOG_FATAL, "vk::PresentModeKHR::eFifo does not appear to be supported?? Aborting.");
			WZ_THROW_VK_RESULT_EXCEPTION(vk::Result::eErrorUnknown, "vk::PresentModeKHR::eFifo does not appear to be supported??");
		}
		presentMode = vk::PresentModeKHR::eFifo;
		swapMode = from_vk_presentmode(presentMode);
	}
	debug(LOG_3D, "Using present mode: %s", to_string(presentMode).c_str());

	int w, h;
	backend_impl->getDrawableSize(&w, &h);
	ASSERT(w > 0 && h > 0, "getDrawableSize returned: %d x %d", w, h);
	const uint32_t drawableW = static_cast<uint32_t>(w);
	const uint32_t drawableH = static_cast<uint32_t>(h);
	// clamp drawableSize to VkSurfaceCapabilitiesKHR minImageExtent / maxImageExtent
	// see: https://bugzilla.libsdl.org/show_bug.cgi?id=4671
	swapchainSize = _screenFrameCoordinator.presentation().clampDrawableToSwapchainExtent(drawableW, drawableH);
	if (swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		debug(LOG_3D, "swapchain dimensions: %" PRIu32" x %" PRIu32"", swapchainSize.width, swapchainSize.height);
	}
	if (drawableW != swapchainSize.width || drawableH != swapchainSize.height)
	{
		debug(LOG_3D, "Clamped drawableSize (%" PRIu32" x %" PRIu32") to minImageExtent (%" PRIu32" x %" PRIu32") & maxImageExtent (%" PRIu32" x %" PRIu32"): swapchainSize (%" PRIu32" x %" PRIu32")",
			drawableW, drawableH,
			swapChainSupport.capabilities.minImageExtent.width, swapChainSupport.capabilities.minImageExtent.height,
			swapChainSupport.capabilities.maxImageExtent.width, swapChainSupport.capabilities.maxImageExtent.height,
			swapchainSize.width, swapchainSize.height);
	}

	// pick swapchain image count (triple-buffering, if possible)
	uint32_t swapchainDesiredImageCount = std::max<uint32_t>(3, swapChainSupport.capabilities.minImageCount);
	if (swapChainSupport.capabilities.maxImageCount > 0) // maxImageCount may be 0, in which case there is no defined upper limit
	{
		swapchainDesiredImageCount = std::min<uint32_t>(swapchainDesiredImageCount, swapChainSupport.capabilities.maxImageCount);
	}
	ASSERT(swapchainDesiredImageCount >= 2, "swapchainDesiredImageCount: %" PRIu32, swapchainDesiredImageCount);
	if (swapchainDesiredImageCount != 3)
	{
		debug(LOG_3D, "Clamped swapchainDesiredImageCount: %" PRIu32" (minImageCount: %" PRIu32", maxImageCount: %" PRIu32")",
			  swapchainDesiredImageCount, swapChainSupport.capabilities.minImageCount, swapChainSupport.capabilities.maxImageCount);
	}

	// pick surface format
	surfaceFormat = chooseSwapSurfaceFormat(swapChainSupport.formats);
	debug(LOG_3D, "Using surface format: %s - %s", to_string(surfaceFormat.format).c_str(), to_string(surfaceFormat.colorSpace).c_str());

	// pick compositeAlpha
	vk::CompositeAlphaFlagBitsKHR compositeAlphaMode = vk::CompositeAlphaFlagBitsKHR::eOpaque;
	if (swapChainSupport.capabilities.supportedCompositeAlpha & vk::CompositeAlphaFlagBitsKHR::eOpaque)
	{
		compositeAlphaMode = vk::CompositeAlphaFlagBitsKHR::eOpaque;
	}
	else if (swapChainSupport.capabilities.supportedCompositeAlpha & vk::CompositeAlphaFlagBitsKHR::eInherit)
	{
		compositeAlphaMode = vk::CompositeAlphaFlagBitsKHR::eInherit;
	}
	else
	{
		debug(LOG_INFO, "Unable to find expected supportedCompositeAlpha option (value is: %s) - will attempt opaque", to_string(swapChainSupport.capabilities.supportedCompositeAlpha).c_str());
	}
	debug(LOG_3D, "Using supportedCompositeAlpha: %s", to_string(compositeAlphaMode).c_str());

	const vk::ImageUsageFlags desiredScreenshotUsage =
		vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc;
	_swapchainSupportsScreenshotReadback =
		(swapChainSupport.capabilities.supportedUsageFlags & desiredScreenshotUsage) == desiredScreenshotUsage;
	if (!_swapchainSupportsScreenshotReadback)
	{
		debug(LOG_WARNING, "Swapchain does not support TRANSFER_SRC; Vulkan screenshots disabled");
	}

	vk::SwapchainCreateInfoKHR createSwapchainInfo = vk::SwapchainCreateInfoKHR()
		.setSurface(surface)
		.setMinImageCount(swapchainDesiredImageCount)
		.setPresentMode(presentMode)
		.setImageUsage(_swapchainSupportsScreenshotReadback
			? desiredScreenshotUsage
			: vk::ImageUsageFlagBits::eColorAttachment)
		.setImageArrayLayers(1)
		.setCompositeAlpha(compositeAlphaMode)
		.setClipped(true)
		.setImageExtent(swapchainSize)
		.setImageFormat(surfaceFormat.format)
		.setImageColorSpace(surfaceFormat.colorSpace)
		.setImageSharingMode(vk::SharingMode::eExclusive)
		.setOldSwapchain(swapchain);

	// Handle separate graphicsFamily and presentFamily indices (i.e. separate graphics and presentation queues)
	uint32_t queueFamilyIndicesU32[] = {queueFamilyIndices.graphicsFamily.value(), queueFamilyIndices.presentFamily.value()};
	if (queueFamilyIndices.graphicsFamily != queueFamilyIndices.presentFamily)
	{
		debug(LOG_3D, "Using separate graphics (%" PRIu32") and presentation (%" PRIu32") queue families", queueFamilyIndices.graphicsFamily.value(), queueFamilyIndices.presentFamily.value());
		createSwapchainInfo.setImageSharingMode(vk::SharingMode::eConcurrent);
		createSwapchainInfo.setQueueFamilyIndexCount(2);
		createSwapchainInfo.setPQueueFamilyIndices(queueFamilyIndicesU32);
	}

#if WZ_VK_PRESENT_TIMING_EXT
	vk::SwapchainCreateFlagsKHR presentTimingFlags;
	const bool usePresentTimingEXT = hasPresentTimingEXT && queryPresentTimingSurfaceSupport(presentTimingFlags);
	if (usePresentTimingEXT)
	{
		createSwapchainInfo.setFlags(createSwapchainInfo.flags | presentTimingFlags);
	}
#endif

	try {
		swapchain = dev.createSwapchainKHR(createSwapchainInfo, nullptr, vkDynLoader);
		refreshDurationSwapchain = vk::SwapchainKHR(); // re-query for the new swapchain (handles can be reused)
	}
	// Potential future TODO: Handle surface lost?
	catch (const vk::SystemError &e) {
		// Expected possibilities: vk::OutOfHostMemoryError, vk::OutOfDeviceMemoryError, vk::InitializationFailedError, surface lost, device lost, etc
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "vk::Device::createSwapchainKHR: failed with error: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		throw;
	}

	if (createSwapchainInfo.oldSwapchain)
	{
		dev.destroySwapchainKHR(createSwapchainInfo.oldSwapchain, nullptr, vkDynLoader);
	}

	presentTimingMode = hasDisplayTiming ? PresentTimingMode::DisplayTimingGOOGLE : PresentTimingMode::None;
#if WZ_VK_PRESENT_TIMING_EXT
	presentTimingOutstanding = 0;
	presentTimingResults.clear();
	refreshDurationCounter = UINT64_MAX;
	if (usePresentTimingEXT)
	{
		setupPresentTimingSwapchain();
	}
#endif
	logPresentTimingMode();

	// createSwapchainImageViews
	swapchainImages = dev.getSwapchainImagesKHR(swapchain, vkDynLoader);
	debug(LOG_3D, "Requested swapchain minImageCount: %" PRIu32", received: %zu", swapchainDesiredImageCount, swapchainImages.size());
	try {
		std::transform(swapchainImages.begin(), swapchainImages.end(), std::back_inserter(swapchainImageView),
				   [&](const vk::Image& img) {
					   return dev.createImageView(
												  vk::ImageViewCreateInfo()
												  .setImage(img)
												  .setFormat(surfaceFormat.format)
												  .setViewType(vk::ImageViewType::e2D)
												  .setComponents(vk::ComponentMapping())
												  .setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1))
												  , nullptr, vkDynLoader);
				   });
	}
	catch (const vk::SystemError &e) {
		// Documented possibilities: vk::OutOfHostMemoryError, vk::OutOfDeviceMemoryError, vk::InvalidOpaqueCaptureAddressError
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "vkCreateImageView(swapchainImages): %s: %s", vk::to_string(resultErr).c_str(), e.what());
		throw;
	}
	//

	try {
		buffering_mechanism::init(dev, allocator, swapchainImages.size(), queueFamilyIndices.graphicsFamily.value(), vkDynLoader);
	}
	catch (const vk::SystemError &e) {
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "buffering_mechanism init: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		throw;
	}
	for (auto& frameResources : buffering_mechanism::perFrameResources)
	{
		frameResources->debugLabelsEnabled = debugCmdLabelsEnabled;
	}

	depthStencilAttachmentFormat = findDepthStencilFormat(physicalDevice, vkDynLoader);
	sceneColorVkFormat = findSceneColorBufferFormat(physicalDevice, vkDynLoader, hdrSceneEnabled());
	debug(LOG_3D, "Using depth buffer format: %s", to_string(depthStencilAttachmentFormat).c_str());
	debug(LOG_3D, "Using scene color format: %s", to_string(sceneColorVkFormat).c_str());

	if (depthMapSize == 0)
	{
		depthMapSize = getVKSuggestedDefaultDepthBufferResolution(physDeviceProps, memprops);
	}

	if (!syncPipelineSurfaces())
	{
		throw vk::OutOfDeviceMemoryError("syncPipelineSurfaces failed");
	}

	try {
		setupSwapchainImages();
	}
	catch (const vk::SystemError& e)
	{
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "Failed to setup swapchain images: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		throw;
	}

	// End acquireSwapchainForFrameDraw() owns the first image for this swapchain.
	if (buffering_mechanism::isInitialized())
	{
		buffering_mechanism::get_current_resources().swapchainImageAcquired = false;
	}
	currentSwapchainIndex = 0;

	// create defaultTexture (2x2, all initialized to 0)
	const size_t defaultTexture_width = 2;
	const size_t defaultTexture_height = 2;
	pDefaultTexture = new VkTexture(*this, 1, defaultTexture_width, defaultTexture_height, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, "<default_texture>");
	pDefaultArrayTexture = new VkTextureArray(*this, 1, 1, defaultTexture_width, defaultTexture_height, gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8, "<default_array_texture>");

	iV_Image defaultTexture;
	defaultTexture.allocate(defaultTexture_width, defaultTexture_height, 4, true);
	if (!pDefaultTexture->upload(0, defaultTexture))
	{
		debug(LOG_ERROR, "Failed to upload default texture??");
	}
	if (!pDefaultArrayTexture->upload_layer(0, 0, defaultTexture))
	{
		debug(LOG_ERROR, "Failed to upload default array texture??");
	}
	pDefaultArrayTexture->flush();

	_screenFrameCoordinator.presentation().syncDrawableSize(w, h);
}

static optional<uint32_t> getVKLargestDeviceLocalMemoryHeapIndex(const vk::PhysicalDeviceMemoryProperties& memprops)
{
	optional<uint32_t> largestDeviceLocalMemoryHeap;
	for (uint32_t i = 0; i < memprops.memoryTypeCount; ++i)
	{
		if ((memprops.memoryTypes[i].propertyFlags & vk::MemoryPropertyFlagBits::eDeviceLocal) == vk::MemoryPropertyFlagBits::eDeviceLocal)
		{
			auto currHeapIndex = memprops.memoryTypes[i].heapIndex;
			if (currHeapIndex >= memprops.memoryHeapCount)
			{
				continue;
			}
			if (largestDeviceLocalMemoryHeap.has_value())
			{
				if (currHeapIndex != largestDeviceLocalMemoryHeap.value()
					&& (memprops.memoryHeaps[currHeapIndex].size > memprops.memoryHeaps[largestDeviceLocalMemoryHeap.value()].size))
				{
					largestDeviceLocalMemoryHeap = currHeapIndex;
				}
			}
			else
			{
				largestDeviceLocalMemoryHeap = currHeapIndex;
			}
		}
	}
	return largestDeviceLocalMemoryHeap;
}

static uint32_t getVKSuggestedDefaultDepthBufferResolution(const vk::PhysicalDeviceProperties &physicalDeviceProperties, const vk::PhysicalDeviceMemoryProperties& memprops)
{
	optional<uint32_t> largestDeviceLocalMemoryHeap = getVKLargestDeviceLocalMemoryHeapIndex(memprops);
	ASSERT_OR_RETURN(2048, largestDeviceLocalMemoryHeap.has_value(), "Couldn't find the largest device local memory heap?");

	auto largestDeviceLocalMemoryHeapSize = memprops.memoryHeaps[largestDeviceLocalMemoryHeap.value()].size;

	if (physicalDeviceProperties.deviceType == vk::PhysicalDeviceType::eDiscreteGpu)
	{
		if ((largestDeviceLocalMemoryHeapSize / 1048576) >= 8192) // If >= 8 GiB device-local memory on a discrete GPU
		{
			return 4096;
		}
		else
		{
			return 2048;
		}
	}
	else if (physicalDeviceProperties.vendorID == 4203) // Apple GPU
	{
		if ((largestDeviceLocalMemoryHeapSize / 1048576) >= 16384) // If >= 16 GiB device-local memory on an Apple GPU
		{
			return 4096;
		}
		else
		{
			return 2048;
		}
	}

	return 2048;
}

bool VkRoot::canUseVulkanInstanceAPI(uint32_t minVulkanAPICoreVersion) const
{
	ASSERT(inst, "Instance is null");
	return VK_VERSION_GREATER_THAN_OR_EQUAL(appInfo.apiVersion, minVulkanAPICoreVersion);
}

bool VkRoot::canUseVulkanDeviceAPI(uint32_t minVulkanAPICoreVersion) const
{
	ASSERT(physicalDevice, "Physical device is null");
	return VK_VERSION_GREATER_THAN_OR_EQUAL(appInfo.apiVersion, minVulkanAPICoreVersion) && VK_VERSION_GREATER_THAN_OR_EQUAL(physDeviceProps.apiVersion, minVulkanAPICoreVersion);
}

bool VkRoot::_initialize(const gfx_api::backend_Impl_Factory& impl, int32_t antialiasing, swap_interval_mode requestedSwapMode, optional<float> /*mipLodBias*/, uint32_t _depthMapResolution)
{
	debug(LOG_3D, "VkRoot::initialize()");

	frameNum = 1;
	swapMode = requestedSwapMode;
	depthMapSize = _depthMapResolution;

	// obtain backend_Vulkan_Impl from impl
	backend_impl = impl.createVulkanBackendImpl();
	if (!backend_impl)
	{
		debug(LOG_ERROR, "Failed to get Vulkan backend implementation");
		return false;
	}

	SetVKImplicitLayerEnvironmentVariables(backend_impl->allowImplicitLayers());

	PFN_vkGetInstanceProcAddr _vkGetInstanceProcAddr = backend_impl->getVkGetInstanceProcAddr();
	if(!_vkGetInstanceProcAddr)
	{
		debug(LOG_ERROR, "backend_impl->getVkGetInstanceProcAddr() failed\n");
		return false;
	}

	uint32_t instanceVersion;
	PFN_vkEnumerateInstanceVersion _vkEnumerateInstanceVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(reinterpret_cast<void*>(_vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion")));
	if (_vkEnumerateInstanceVersion)
	{
		const VkResult enumResult = _vkEnumerateInstanceVersion(&instanceVersion);
		if (enumResult == VK_SUCCESS)
		{
			debug(LOG_3D, "vkEnumerateInstanceVersion: %s", VkhInfo::vulkan_apiversion_to_string(instanceVersion).c_str());
		}
		else
		{
			debug(LOG_3D, "vkEnumerateInstanceVersion failed with error: %s\n", to_string(vk::Result(enumResult)).c_str());
			instanceVersion = VK_API_VERSION_1_0;
		}
	}
	else
	{
		debug(LOG_3D, "Could not find symbol: vkEnumerateInstanceVersion\n");
		instanceVersion = VK_API_VERSION_1_0;
	}
	uint32_t requestedInstanceApiVersion = std::min(
			(uint32_t)VK_MAKE_VERSION(VK_VERSION_MAJOR(instanceVersion), VK_VERSION_MINOR(instanceVersion), 0),
			maxRequestableInstanceVulkanVersion
	); // cap requestedInstanceApiVersion to maxRequestableInstanceVulkanVersion

	try {
		debugInfo.Output_GlobalInstanceExtensions(_vkGetInstanceProcAddr);
	}
	catch (const vk::SystemError& e)
	{
		// catch any weird errors that debugInfo didn't handle
		debug(LOG_INFO, "Output_GlobalInstanceExtensions failed: %s", e.what());
	}

	try {
		debugInfo.Output_InstanceLayerProperties(_vkGetInstanceProcAddr);
	}
	catch (const vk::SystemError& e)
	{
		// catch any weird errors that debugInfo didn't handle
		debug(LOG_INFO, "Output_InstanceLayerProperties failed: %s", e.what());
	}

	instanceExtensions.clear();

	// Get required extensions (from backend implementation)
	if (!backend_impl->getRequiredInstanceExtensions(instanceExtensions))
	{
		debug(LOG_ERROR, "backend_impl->getRequiredInstanceExtensions failed");
		return false;
	}

	layers.clear();

// validationLayer handling
	if (validationLayer)
	{
		// determine if validation layers are available
		if (checkValidationLayerSupport(_vkGetInstanceProcAddr))
		{
			layers = validationLayers;
			debug(LOG_INFO, "Vulkan: Enabling validation layers (--gfxdebug) for development / bug-catching purposes (this will impact performance)");
		}
		else
		{
			debug(LOG_ERROR, "Vulkan: debug/validation layers requested, but not available - disabling");
			validationLayer = false;
		}
	}
// end validationLayer handling

	if (validationLayer || debugCallbacksEnabled)
	{
		// determine if desired debug extensions are available
		std::vector<const char*> supportedDebugExtensions;
		if (findSupportedInstanceExtensions(debugAdditionalExtensions, supportedDebugExtensions, _vkGetInstanceProcAddr) && !supportedDebugExtensions.empty())
		{
			instanceExtensions.insert(std::end(instanceExtensions), supportedDebugExtensions.begin(), supportedDebugExtensions.end());
		}
		else
		{
			debug(LOG_ERROR, "Failed to retrieve any supported debug extensions");
			validationLayer = false;
			debugCallbacksEnabled = false;
		}
	}

	// add other optional instance extensions
	std::vector<const char *> optionalInstanceExtensionsToCheck;
	for (const auto& optionalInstanceExtensionPair : optionalInstanceExtensions)
	{
		uint32_t minInstanceExtensionCoreVersion = std::get<0>(optionalInstanceExtensionPair);
		if (minInstanceExtensionCoreVersion != 0 && requestedInstanceApiVersion >= minInstanceExtensionCoreVersion)
		{
			// Vulkan instance version is sufficient for this extension to be promoted to core, so ignore
			// (the rest of the code should check and use the core version; see: canUseVulkanInstanceAPI / canUseVulkanDeviceAPI)
			const char * extensionName = std::get<1>(optionalInstanceExtensionPair);
			debug(LOG_3D, "Vulkan instance version is sufficient for this extension to be promoted to core: %s", extensionName);
		}
		else
		{
			// must check for extension availability
			optionalInstanceExtensionsToCheck.push_back(std::get<1>(optionalInstanceExtensionPair));
		}
	}
	if (!optionalInstanceExtensionsToCheck.empty())
	{
		std::string checkInstanceExtensionsAsString;
		std::for_each(optionalInstanceExtensionsToCheck.begin(), optionalInstanceExtensionsToCheck.end(), [&checkInstanceExtensionsAsString](const char* extension) {
			checkInstanceExtensionsAsString += std::string(extension) + ",";
			});
		debug(LOG_3D, "Checking for optional instance extensions: %s", checkInstanceExtensionsAsString.c_str());
		std::vector<const char*> supportedOptionalInstanceExtensions;
		if (!findSupportedInstanceExtensions(optionalInstanceExtensionsToCheck, supportedOptionalInstanceExtensions, _vkGetInstanceProcAddr))
		{
			debug(LOG_ERROR, "Failed to retrieve supported optional instance extensions");
			return false;
		}
		instanceExtensions.insert(std::end(instanceExtensions), supportedOptionalInstanceExtensions.begin(), supportedOptionalInstanceExtensions.end());
	}

	if (!createVulkanInstance(requestedInstanceApiVersion, instanceExtensions, layers, _vkGetInstanceProcAddr))
	{
		debug(LOG_ERROR, "createVulkanInstance failed");
		return false;
	}

	// Setup dynamic Vulkan loader
#if VK_HEADER_VERSION >= 357
	vkDynLoader.init(static_cast<VkInstance>(inst), _vkGetInstanceProcAddr);
#else
	vkDynLoader.init(static_cast<VkInstance>(inst), _vkGetInstanceProcAddr, VK_NULL_HANDLE, nullptr);
#endif

	// NOTE: From this point on, vkDynLoader *must* be initialized!
	ASSERT(vkDynLoader.vkGetInstanceProcAddr != nullptr, "vkDynLoader does not appear to be initialized");
	if (debugUtilsExtEnabled)
	{
		ASSERT(vkDynLoader.vkSetDebugUtilsObjectNameEXT != nullptr, "VK_EXT_debug_utils is enabled, but vkSetDebugUtilsObjectNameEXT is null??");
	}

	try {
		debugInfo.Output_PhysicalDevices(inst, appInfo, instanceExtensions, vkDynLoader);
	}
	catch (const vk::SystemError& e)
	{
		// catch any weird errors that debugInfo didn't handle
		debug(LOG_INFO, "Output_PhysicalDevices failed: %s", e.what());
	}

	if (!createSurface())
	{
		debug(LOG_ERROR, "createSurface() failed");
		return false;
	}

	// pick physical device (and get properties)
	try
	{
		physicalDevice = pickPhysicalDevice();
	}
	catch (const std::exception& e)
	{
		// failed to find a physical device that supports Vulkan
		debug(LOG_ERROR, "pickPhysicalDevice failed: %s", e.what());
		return false;
	}
	physDeviceProps = physicalDevice.getProperties(vkDynLoader);
	debug(LOG_INFO, "Picking device: %s", physDeviceProps.deviceName.data());
	debug(LOG_INFO, "- apiVersion: %s", VkhInfo::vulkan_apiversion_to_string(physDeviceProps.apiVersion).c_str());
	debug(LOG_INFO, "- driverVersion: %" PRIu32, physDeviceProps.driverVersion);
	debug(LOG_INFO, "- vendorID: %" PRIu32, physDeviceProps.vendorID);
	debug(LOG_INFO, "- deviceID: %" PRIu32, physDeviceProps.deviceID);
	debug(LOG_INFO, "- deviceType: %s", to_string(physDeviceProps.deviceType).c_str());
	formattedRendererInfoString = calculateFormattedRendererInfoString(); // must be called after physDeviceProps is populated
	physDeviceFeatures = physicalDevice.getFeatures(vkDynLoader);
	memprops = physicalDevice.getMemoryProperties(vkDynLoader);

	hasPortabilitySubset = checkDeviceExtensionSupport(physicalDevice, {"VK_KHR_portability_subset"}, vkDynLoader);
#if 0 // this is not a "stable" extension yet
	if (hasPortabilitySubset && canUseVulkanDeviceAPI((uint32_t)VK_MAKE_VERSION(1, 1, 0))) // vkGetPhysicalDeviceFeatures2 is core Vulkan 1.1+
	{
		vk::StructureChain<vk::PhysicalDeviceFeatures2, vk::PhysicalDevicePortabilitySubsetFeaturesKHR> features2;
		physicalDevice.getFeatures2(&features2.get(), vkDynLoader);
		physDevicePortabilitySubsetFeatures = features2.get<vk::PhysicalDevicePortabilitySubsetFeaturesKHR>();
		debug(LOG_3D, "- samplerMipLodBias: %s", (physDevicePortabilitySubsetFeatures.samplerMipLodBias) ? "true" : "false");
	}
	else
	{
		physDevicePortabilitySubsetFeatures = vk::PhysicalDevicePortabilitySubsetFeaturesKHR();
	}
#endif

	if (!initPixelFormatsSupport())
	{
		debug(LOG_ERROR, "initPixelFormatsSupport failed");
		return false;
	}
	debug(LOG_3D, "Using depth buffer / shadow map format: %s", to_string(depthBufferFormat).c_str());

	// convert antialiasing to vk::SampleCountFlagBits
	if (antialiasing >= 64)
	{
		msaaSamples = vk::SampleCountFlagBits::e64;
	}
	else if (antialiasing >= 32)
	{
		msaaSamples = vk::SampleCountFlagBits::e32;
	}
	else if (antialiasing >= 16)
	{
		msaaSamples = vk::SampleCountFlagBits::e16;
	}
	else if (antialiasing >= 8)
	{
		msaaSamples = vk::SampleCountFlagBits::e8;
	}
	else if (antialiasing >= 4)
	{
		msaaSamples = vk::SampleCountFlagBits::e4;
	}
	else if (antialiasing >= 2)
	{
		msaaSamples = vk::SampleCountFlagBits::e2;
	}
	else
	{
		msaaSamples = vk::SampleCountFlagBits::e1;
	}
	vk::SampleCountFlagBits maxUsableSampleCount = getMaxUsableSampleCount(physDeviceProps);
	if (static_cast<std::underlying_type<vk::SampleCountFlagBits>::type>(maxUsableSampleCount) < static_cast<std::underlying_type<vk::SampleCountFlagBits>::type>(msaaSamples))
	{
		msaaSamples = maxUsableSampleCount;
	}
	debug(LOG_3D, "Using sample count: %s", to_string(msaaSamples).c_str());

	try {
		debugInfo.Output_SurfaceInformation(physicalDevice, surface, vkDynLoader);
	}
	catch (const vk::SystemError& e)
	{
		// catch any weird errors that debugInfo didn't handle
		debug(LOG_INFO, "Output_SurfaceInformation failed: %s", e.what());
	}

	if (!getQueueFamiliesInfo())
	{
		debug(LOG_ERROR, "getQueueFamiliesInfo() failed");
		return false;
	}

	if (!createLogicalDevice())
	{
		debug(LOG_ERROR, "createLogicalDevice() failed");
		return false;
	}

	if (!createAllocator())
	{
		debug(LOG_ERROR, "createAllocator() failed");
		return false;
	}

	getQueues();

	hasGpuTimestampSupport = initGpuTimestampSupport();
	debug(LOG_3D, "* GPU timestamp query support: %s", hasGpuTimestampSupport ? "true" : "false");
	initDebugLabelSupport();

	ASSERT(renderPasses.empty(), "Non-empty renderPasses vector?");
	renderPasses.clear();

	try {
		createSwapchain(true);
	}
	catch (const vk::SystemError &e) {
		// Encountered an unrecoverable error trying to create the swapchain
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_ERROR, "createSwapchain() failed - unrecoverable Vulkan error: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		return false;
	}
	catch (const std::exception &e) {
		// Encountered some other exception (possibly bad_alloc, etc)
		debug(LOG_ERROR, "createSwapchain() failed with an exception: %s", e.what());
		return false;
	}

	if (depthMapSize == 0)
	{
		depthMapSize = getVKSuggestedDefaultDepthBufferResolution(physDeviceProps, memprops);
		if (!syncPipelineSurfaces())
		{
			debug(LOG_ERROR, "syncPipelineSurfaces failed after defaulting depthMapSize");
			return false;
		}
	}

	pDefaultDepthMapTexture = new VkDepthMapImage(*this, 1, 4, depthBufferFormat, "<default depth map>");
	const auto imageMemoryBarriers_TransitionDefaultDepthImage = std::array<vk::ImageMemoryBarrier, 1> {
		vk::ImageMemoryBarrier()
			.setImage(pDefaultDepthMapTexture->object)
			.setSubresourceRange(vk::ImageSubresourceRange(vkImageAspectForFormat(depthBufferFormat), 0, 1, 0, 1))
			.setOldLayout(vk::ImageLayout::eUndefined)
			.setNewLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
			.setDstAccessMask(vk::AccessFlagBits::eShaderRead)
	};
	auto& frameResources = buffering_mechanism::get_current_resources();
	frameResources.ensureTransferRecordingBegun(vkDynLoader);
	frameResources.copyCmdBuffer().pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eAllGraphics,
		vk::DependencyFlags(), nullptr, nullptr, imageMemoryBarriers_TransitionDefaultDepthImage, vkDynLoader);

	return true;
}

gfx_api::pixel_format_usage::flags VkRoot::getPixelFormatUsageSupport(gfx_api::pixel_format format) const
{
	gfx_api::pixel_format_usage::flags retVal = gfx_api::pixel_format_usage::none;
	ASSERT_OR_RETURN(retVal, physicalDevice, "Physical device is null");

	vk::Format vulkan_format = get_format(format);
	// TODO: Handle error getting format?

	bool checkTransferDstBit = canUseVulkanDeviceAPI((uint32_t)VK_MAKE_VERSION(1, 1, 0));

	// [sampled_image support]
	// NOTE:
	//	- For WZ, the following feature bits are required for sampled_image usage:
	//		- VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT (of course)
	//		- VK_FORMAT_FEATURE_BLIT_SRC_BIT (may not technically be needed yet? but is generally available when the former and latter ones are)
	//		- VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT (needed for many textures - we don't currently differentiate)
	//	- And if Vulkan >= 1.1, check VK_FORMAT_FEATURE_TRANSFER_DST_BIT to verify we can actually copy from the staging buffer to the image
	vk::FormatFeatureFlags sampledImageFormatFlags = vk::FormatFeatureFlagBits::eSampledImage | vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
	if (checkTransferDstBit)
	{
		sampledImageFormatFlags |= vk::FormatFeatureFlagBits::eTransferDst;
	}
	if (checkFormatSupport(physicalDevice, vulkan_format, vk::ImageTiling::eOptimal, sampledImageFormatFlags, vkDynLoader))
	{
		retVal |= gfx_api::pixel_format_usage::sampled_image;
	}

	// [storage_image support]
	// Storage images are created optimal-tiled (VkRenderedImage / create_storage_texture).
	if (checkFormatSupport(physicalDevice, vulkan_format, vk::ImageTiling::eOptimal, vk::FormatFeatureFlagBits::eStorageImage, vkDynLoader))
	{
		retVal |= gfx_api::pixel_format_usage::storage_image;
	}

	// [depth_stencil_attachment support]
	//	- Following feature bits are required:
	//		- VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT
	if (checkFormatSupport(physicalDevice, vulkan_format, vk::ImageTiling::eOptimal, vk::FormatFeatureFlagBits::eDepthStencilAttachment, vkDynLoader))
	{
		retVal |= gfx_api::pixel_format_usage::depth_stencil_attachment;
	}

	return retVal;
}

bool VkRoot::initPixelFormatsSupport()
{
	ASSERT_OR_RETURN(false, backend_impl != nullptr, "Backend implementation is null");
	ASSERT_OR_RETURN(false, inst, "Instance is null");
	ASSERT_OR_RETURN(false, physicalDevice, "Physical device is null");

	// set any existing entries to false
	for (size_t i = 0; i < texture2DFormatsSupport.size(); i++)
	{
		texture2DFormatsSupport[i] = gfx_api::pixel_format_usage::none;
	}
	texture2DFormatsSupport.resize(static_cast<size_t>(gfx_api::MAX_PIXEL_FORMAT) + 1, gfx_api::pixel_format_usage::none);

	#define PIXEL_FORMAT_SUPPORT_SET(x) \
	texture2DFormatsSupport[static_cast<size_t>(x)] = getPixelFormatUsageSupport(x);

	// these uncompressed formats should be mandatory
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG8_UNORM)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R8_UNORM)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R16_UNORM)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG16_UNORM)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT)

	// RGB8 is optional
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8)

	// S3TC
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM) // DXT1
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM) // DXT3
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM) // DXT5
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB)

	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R_BC4_UNORM)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG_BC5_UNORM)

	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB)

	// ETC2
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_R11_EAC)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RG11_EAC)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB)

	// ASTC (LDR)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM)
	PIXEL_FORMAT_SUPPORT_SET(gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB)

	// DEPTH FORMAT
	// - find the best available depth format
	try {
		depthBufferFormat = findDepthBufferFormat(physicalDevice, vkDynLoader);
	}
	catch (const std::exception& e)
	{
		debug(LOG_ERROR, "Failed to get a supported depth buffer format: %s", e.what());
		return false;
	}

	return true;
}

bool VkRoot::createSurface()
{
	ASSERT(backend_impl, "Backend implementation is null");
	ASSERT(inst, "Instance is null");

	VkSurfaceKHR _surface = VK_NULL_HANDLE;
	if (!backend_impl->createWindowSurface(static_cast<VkInstance>(inst), &_surface))
	{
		debug(LOG_ERROR, "backend_impl->createWindowSurface() failed");
		return false;
	}
	surface = vk::SurfaceKHR{ _surface };
	return true;
}

bool VkRoot::getQueueFamiliesInfo()
{
	ASSERT(physicalDevice, "Physical device is null");
	ASSERT(surface, "Surface is null");

	queueFamilyIndices = findQueueFamilies(physicalDevice, surface, vkDynLoader);
	ASSERT_OR_RETURN(false, queueFamilyIndices.isComplete(), "Did not receive complete indices from findQueueFamilies (need eGraphics|eCompute and a present queue)");
	graphicsQueueSupportsCompute = true;

	// check for optional features of queue family
	const auto queuesFamilies = physicalDevice.getQueueFamilyProperties(vkDynLoader);
	uint32_t graphicsFamilyIdx = queueFamilyIndices.graphicsFamily.value();
	queueSupportsTimestamps = false;
	if (graphicsFamilyIdx < queuesFamilies.size())
	{
		queueSupportsTimestamps = (queuesFamilies[graphicsFamilyIdx].timestampValidBits > 0);
	}
	else
	{
		debug(LOG_INFO, "Failed to determine queue (%" PRIu32")'s timestampValidBits", graphicsFamilyIdx);
	}

	return true;
}

bool VkRoot::createLogicalDevice()
{
	ASSERT(physicalDevice, "Physical device is null");
	ASSERT(surface, "Surface is null");

	ASSERT_OR_RETURN(false, queueFamilyIndices.isComplete(), "Did not receive complete indices from findQueueFamilies");

	// determine extensions to use
	enabledDeviceExtensions = deviceExtensions;
	auto supportedOptionalExtensions = findSupportedDeviceExtensions(physicalDevice, optionalDeviceExtensions, vkDynLoader);
	enabledDeviceExtensions.insert(std::end(enabledDeviceExtensions), supportedOptionalExtensions.begin(), supportedOptionalExtensions.end());
	auto deviceExtensionEnabled = [this](const char *name) {
		return std::any_of(enabledDeviceExtensions.begin(), enabledDeviceExtensions.end(), [name](const char *extension) {
			return strcmp(extension, name) == 0;
		});
	};
	hasDisplayTiming = deviceExtensionEnabled(VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME);

#if WZ_VK_PRESENT_TIMING_EXT
	// VK_EXT_present_timing needs VK_KHR_present_id2, VK_KHR_calibrated_timestamps and (on the instance)
	// VK_KHR_get_surface_capabilities2, and the presentTiming and presentId2 features
	hasSurfaceCapabilities2 = std::any_of(instanceExtensions.begin(), instanceExtensions.end(), [](const char *extension) {
		return strcmp(extension, VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME) == 0;
	});
	hasPresentTimingEXT = hasSurfaceCapabilities2
		&& deviceExtensionEnabled(VK_EXT_PRESENT_TIMING_EXTENSION_NAME)
		&& deviceExtensionEnabled(VK_KHR_PRESENT_ID_2_EXTENSION_NAME)
		&& deviceExtensionEnabled(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)
		&& canUseVulkanDeviceAPI((uint32_t)VK_MAKE_VERSION(1, 1, 0)) // for vkGetPhysicalDeviceFeatures2
		&& vkDynLoader.vkGetPhysicalDeviceFeatures2 != nullptr;
	if (hasPresentTimingEXT)
	{
		VkPhysicalDevicePresentId2FeaturesKHR presentId2Features = {};
		presentId2Features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR;
		VkPhysicalDevicePresentTimingFeaturesEXT presentTimingFeatures = {};
		presentTimingFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT;
		presentTimingFeatures.pNext = &presentId2Features;
		VkPhysicalDeviceFeatures2 features2 = {};
		features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
		features2.pNext = &presentTimingFeatures;
		vkDynLoader.vkGetPhysicalDeviceFeatures2(static_cast<VkPhysicalDevice>(physicalDevice), &features2);
		hasPresentTimingEXT = presentTimingFeatures.presentTiming && presentId2Features.presentId2;
	}
	if (!hasPresentTimingEXT)
	{
		for (const char *unused : {VK_EXT_PRESENT_TIMING_EXTENSION_NAME, VK_KHR_PRESENT_ID_2_EXTENSION_NAME, VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME})
		{
			enabledDeviceExtensions.erase(std::remove_if(enabledDeviceExtensions.begin(), enabledDeviceExtensions.end(), [unused](const char *extension) {
				return strcmp(extension, unused) == 0;
			}), enabledDeviceExtensions.end());
		}
	}
	VkPhysicalDevicePresentId2FeaturesKHR enablePresentId2 = {};
	enablePresentId2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR;
	enablePresentId2.presentId2 = VK_TRUE;
	VkPhysicalDevicePresentTimingFeaturesEXT enablePresentTiming = {};
	enablePresentTiming.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT;
	enablePresentTiming.pNext = &enablePresentId2;
	enablePresentTiming.presentTiming = VK_TRUE;
	const void *deviceCreatePNext = hasPresentTimingEXT ? &enablePresentTiming : nullptr;
#else
	const void *deviceCreatePNext = nullptr;
#endif

	// create logical device
	std::vector<vk::DeviceQueueCreateInfo> queueCreateInfos;
	debug(LOG_3D, "Using queue family indicies: <graphics: %" PRIu32">, <presentation: %" PRIu32">", queueFamilyIndices.graphicsFamily.value(), queueFamilyIndices.presentFamily.value());
	std::set<uint32_t> uniqueQueueFamilies = {queueFamilyIndices.graphicsFamily.value(), queueFamilyIndices.presentFamily.value()};
	float queuePriority = 1.0f;
	for (uint32_t queueFamily : uniqueQueueFamilies)
	{
		auto queueCreateInfo = vk::DeviceQueueCreateInfo()
			.setQueueFamilyIndex(queueFamily)
			.setQueueCount(1)
			.setPQueuePriorities(&queuePriority);

		queueCreateInfos.push_back(queueCreateInfo);
	}

	ASSERT(physDeviceFeatures.samplerAnisotropy, "samplerAnisotropy is required, but not available");
	const auto enabledFeatures = vk::PhysicalDeviceFeatures()
								.setSamplerAnisotropy(true)
								.setDepthBiasClamp(physDeviceFeatures.depthBiasClamp)
								// optional - enabled if supported (not a device requirement)
								.setTessellationShader(physDeviceFeatures.tessellationShader);
	debug(LOG_3D, "With features config: samplerAnisotropy(%d), depthBiasClamp(%d), tessellationShader(%d)", (int)enabledFeatures.samplerAnisotropy, (int)enabledFeatures.depthBiasClamp, (int)enabledFeatures.tessellationShader);

	std::string layersAsString;
	std::for_each(layers.begin(), layers.end(), [&layersAsString](const char *layer) {
		layersAsString += std::string(layer) + ",";
	});
	debug(LOG_3D, "Using layers: %s", layersAsString.c_str());
	std::string deviceExtensionsAsString;
	std::for_each(enabledDeviceExtensions.begin(), enabledDeviceExtensions.end(), [&deviceExtensionsAsString](const char *extension) {
		deviceExtensionsAsString += std::string(extension) + ",";
	});
	debug(LOG_3D, "Using device extensions: %s", deviceExtensionsAsString.c_str());

	const auto deviceCreateInfo = vk::DeviceCreateInfo()
		.setPNext(deviceCreatePNext)
		.setEnabledExtensionCount(static_cast<uint32_t>(enabledDeviceExtensions.size()))
		.setPpEnabledExtensionNames(enabledDeviceExtensions.data())
		.setPEnabledFeatures(&enabledFeatures)
		.setQueueCreateInfoCount(static_cast<uint32_t>(queueCreateInfos.size()))
		.setPQueueCreateInfos(queueCreateInfos.data());

	try {
		dev = physicalDevice.createDevice(deviceCreateInfo, nullptr, vkDynLoader);
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_ERROR, "vk::PhysicalDevice::createDevice: failed with error: %s", e.what());
		// TODO: Any cleanup here?
		return false;
	}
	catch (std::exception& e)
	{
		debug(LOG_ERROR, "vk::PhysicalDevice::createDevice: failed with unexpected exception: %s", e.what());
		// TODO: Any cleanup here?
		return false;
	}

	if(!dev)
	{
		debug(LOG_ERROR, "Empty device!");
		// TODO: Any cleanup here?
		return false;
	}

	// Now that the vk::Device is created, re-init the dynamic loader with the device
	// This uses vkGetDeviceProcAddr to potentially obtain device-specific function pointers
	// that bypass dynamic dispatch logic (for increased performance)
	// See: https://stackoverflow.com/a/35504844
	vkDynLoader.init(static_cast<VkInstance>(inst), vkDynLoader.vkGetInstanceProcAddr, static_cast<VkDevice>(dev), vkDynLoader.vkGetDeviceProcAddr);

	return true;
}

bool VkRoot::createAllocator()
{
	ASSERT(physicalDevice, "Physical device is null");
	ASSERT(dev, "Logical device is null");

	VmaAllocatorCreateInfo allocatorInfo = {};
	allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_EXTERNALLY_SYNCHRONIZED_BIT;
	allocatorInfo.physicalDevice = physicalDevice;
	allocatorInfo.device = dev;
	allocatorInfo.instance = inst;
	// According to vk_mem_alloc.h:
	// vulkanApiVersion "must match the Vulkan version used by the application and supported on the selected physical device,
	// so it must be no higher than `VkApplicationInfo::apiVersion` passed to `vkCreateInstance`
	// and no higher than `VkPhysicalDeviceProperties::apiVersion` found on the physical device used."
	allocatorInfo.vulkanApiVersion = std::min(instanceCreateInfo.pApplicationInfo->apiVersion, physDeviceProps.apiVersion);
	debug(LOG_3D, "Using VMA allocator vulkanApiVersion: %s", VkhInfo::vulkan_apiversion_to_string(allocatorInfo.vulkanApiVersion).c_str());

	bool enabled_VK_KHR_get_memory_requirements2 = std::find_if(enabledDeviceExtensions.begin(), enabledDeviceExtensions.end(),
														 [](const char *extensionName) { return (strcmp(extensionName, VK_KHR_GET_MEMORY_REQUIREMENTS_2_EXTENSION_NAME) == 0);}) != enabledDeviceExtensions.end();
	bool enabled_VK_KHR_dedicated_allocation = std::find_if(enabledDeviceExtensions.begin(), enabledDeviceExtensions.end(),
																[](const char *extensionName) { return (strcmp(extensionName, VK_KHR_DEDICATED_ALLOCATION_EXTENSION_NAME) == 0);}) != enabledDeviceExtensions.end();
	if (enabled_VK_KHR_get_memory_requirements2 && enabled_VK_KHR_dedicated_allocation)
	{
		allocatorInfo.flags |= VMA_ALLOCATOR_CREATE_KHR_DEDICATED_ALLOCATION_BIT;
	}

	VmaVulkanFunctions vulkanFunctions = {};
	vulkanFunctions.vkGetInstanceProcAddr = vkDynLoader.vkGetInstanceProcAddr;
	vulkanFunctions.vkGetDeviceProcAddr = vkDynLoader.vkGetDeviceProcAddr;
	vulkanFunctions.vkGetPhysicalDeviceProperties = vkDynLoader.vkGetPhysicalDeviceProperties;
	vulkanFunctions.vkGetPhysicalDeviceMemoryProperties = vkDynLoader.vkGetPhysicalDeviceMemoryProperties;
	vulkanFunctions.vkAllocateMemory = vkDynLoader.vkAllocateMemory;
	vulkanFunctions.vkFreeMemory = vkDynLoader.vkFreeMemory;
	vulkanFunctions.vkMapMemory = vkDynLoader.vkMapMemory;
	vulkanFunctions.vkUnmapMemory = vkDynLoader.vkUnmapMemory;
	vulkanFunctions.vkFlushMappedMemoryRanges = vkDynLoader.vkFlushMappedMemoryRanges;
	vulkanFunctions.vkInvalidateMappedMemoryRanges = vkDynLoader.vkInvalidateMappedMemoryRanges;
	vulkanFunctions.vkBindBufferMemory = vkDynLoader.vkBindBufferMemory;
	vulkanFunctions.vkBindImageMemory = vkDynLoader.vkBindImageMemory;
	vulkanFunctions.vkGetBufferMemoryRequirements = vkDynLoader.vkGetBufferMemoryRequirements;
	vulkanFunctions.vkGetImageMemoryRequirements = vkDynLoader.vkGetImageMemoryRequirements;
	vulkanFunctions.vkCreateBuffer = vkDynLoader.vkCreateBuffer;
	vulkanFunctions.vkDestroyBuffer = vkDynLoader.vkDestroyBuffer;
	vulkanFunctions.vkCreateImage = vkDynLoader.vkCreateImage;
	vulkanFunctions.vkDestroyImage = vkDynLoader.vkDestroyImage;
	vulkanFunctions.vkCmdCopyBuffer = vkDynLoader.vkCmdCopyBuffer;
#if VMA_DEDICATED_ALLOCATION || VMA_VULKAN_VERSION >= 1001000
	vulkanFunctions.vkGetBufferMemoryRequirements2KHR = vkDynLoader.vkGetBufferMemoryRequirements2KHR;
	vulkanFunctions.vkGetImageMemoryRequirements2KHR = vkDynLoader.vkGetImageMemoryRequirements2KHR;
#endif
#if VMA_BIND_MEMORY2 || VMA_VULKAN_VERSION >= 1001000
	vulkanFunctions.vkBindBufferMemory2KHR = vkDynLoader.vkBindBufferMemory2KHR;
	vulkanFunctions.vkBindImageMemory2KHR = vkDynLoader.vkBindImageMemory2KHR;
#endif
#if VMA_GET_PHYSICAL_DEVICE_PROPERTIES2
	vulkanFunctions.vkGetPhysicalDeviceMemoryProperties2KHR = vkDynLoader.vkGetPhysicalDeviceMemoryProperties2KHR;
	vulkanFunctions.vkGetPhysicalDeviceProperties2KHR = vkDynLoader.vkGetPhysicalDeviceProperties2KHR;
#endif

// Vulkan 1.1
#if VMA_VULKAN_VERSION >= 1001000
	if(allocatorInfo.vulkanApiVersion >= VK_MAKE_VERSION(1, 1, 0))
	{
		vulkanFunctions.vkGetBufferMemoryRequirements2KHR = vkDynLoader.vkGetBufferMemoryRequirements2;
		vulkanFunctions.vkGetImageMemoryRequirements2KHR = vkDynLoader.vkGetImageMemoryRequirements2;
		vulkanFunctions.vkBindBufferMemory2KHR = vkDynLoader.vkBindBufferMemory2;
		vulkanFunctions.vkBindImageMemory2KHR = vkDynLoader.vkBindImageMemory2;
	}
#endif

#if VMA_VULKAN_VERSION >= 1001000
	if(allocatorInfo.vulkanApiVersion >= VK_MAKE_VERSION(1, 1, 0))
	{
		vulkanFunctions.vkGetPhysicalDeviceMemoryProperties2KHR = vkDynLoader.vkGetPhysicalDeviceMemoryProperties2;
		vulkanFunctions.vkGetPhysicalDeviceProperties2KHR = vkDynLoader.vkGetPhysicalDeviceProperties2;
	}
#endif

// Vulkan 1.3
#if VMA_VULKAN_VERSION >= 1003000
	if(allocatorInfo.vulkanApiVersion >= VK_MAKE_VERSION(1, 3, 0))
	{
		vulkanFunctions.vkGetDeviceBufferMemoryRequirements = vkDynLoader.vkGetDeviceBufferMemoryRequirements;
		vulkanFunctions.vkGetDeviceImageMemoryRequirements = vkDynLoader.vkGetDeviceImageMemoryRequirements;
	}
#endif

	allocatorInfo.pVulkanFunctions = &vulkanFunctions;

	VkResult result = vmaCreateAllocator(&allocatorInfo, &allocator);
	if (result != VK_SUCCESS)
	{
		debug(LOG_ERROR, "vmaCreateAllocator failed with error: %s", to_string(static_cast<vk::Result>(result)).c_str());
	}
	return result == VK_SUCCESS;
}

void VkRoot::getQueues()
{
	ASSERT(queueFamilyIndices.isComplete(), "Did not receive complete indices from findQueueFamilies");
	ASSERT(dev, "Logical device is null");
	graphicsQueue = dev.getQueue(queueFamilyIndices.graphicsFamily.value(), 0, vkDynLoader);
	presentQueue = dev.getQueue(queueFamilyIndices.presentFamily.value(), 0, vkDynLoader);
}

void VkRoot::draw(const std::size_t& offset, const std::size_t& count, const gfx_api::primitive_type&)
{
	ASSERT(!isComputePassActive(), "draw during a compute pass");
	ASSERT_OR_RETURN(, renderGraphExecuting() && hasActivePass,
		"draw() called outside render graph record callback");

	ASSERT(offset <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "offset (%zu) exceeds uint32_t max", offset);
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "count (%zu) exceeds uint32_t max", count);
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->draw(static_cast<uint32_t>(count), 1, static_cast<uint32_t>(offset), 0, vkDynLoader);
}

void VkRoot::draw_instanced(const std::size_t& offset, const std::size_t &count, const gfx_api::primitive_type &primitive, std::size_t instance_count)
{
	ASSERT(!isComputePassActive(), "draw_instanced during a compute pass");
	ASSERT(offset <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "offset (%zu) exceeds uint32_t max", offset);
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "count (%zu) exceeds uint32_t max", count);
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->draw(static_cast<uint32_t>(count), static_cast<uint32_t>(instance_count), static_cast<uint32_t>(offset), 0, vkDynLoader);
}

void VkRoot::draw_elements(const std::size_t& offset, const std::size_t& count, const gfx_api::primitive_type&, const gfx_api::index_type&)
{
	ASSERT(!isComputePassActive(), "draw_elements during a compute pass");
	ASSERT_OR_RETURN(, renderGraphExecuting() && hasActivePass,
		"draw_elements() called outside render graph record callback");
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	ASSERT(offset <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "offset (%zu) exceeds uint32_t max", offset);
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "count (%zu) exceeds uint32_t max", count);
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->drawIndexed(static_cast<uint32_t>(count), 1, static_cast<uint32_t>(offset) >> 2, 0, 0, vkDynLoader);
}

void VkRoot::draw_elements_instanced(const std::size_t& offset, const std::size_t &count, const gfx_api::primitive_type &primitive, const gfx_api::index_type& index, std::size_t instance_count)
{
	ASSERT(!isComputePassActive(), "draw_elements_instanced during a compute pass");
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	ASSERT(offset <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "offset (%zu) exceeds uint32_t max", offset);
	ASSERT(count <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "count (%zu) exceeds uint32_t max", count);
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->drawIndexed(static_cast<uint32_t>(count), static_cast<uint32_t>(instance_count), static_cast<uint32_t>(offset) >> 2, 0, 0, vkDynLoader);
}

void VkRoot::bind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset)
{
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	std::vector<vk::Buffer> buffers;
	std::vector<VkDeviceSize> offsets;
	buffers.reserve(vertex_buffers_offset.size());
	offsets.reserve(vertex_buffers_offset.size());
	for (const auto &input : vertex_buffers_offset)
	{
		// null vertex buffers are not supported
		ASSERT(std::get<0>(input) != nullptr, "bind_vertex_buffers called with null vertex buffer");
		ASSERT(static_cast<const VkBuf *>(std::get<0>(input))->usage == gfx_api::buffer::usage::vertex_buffer, "bind_vertex_buffers called with non-vertex-buffer");
		buffers.push_back(static_cast<const VkBuf *>(std::get<0>(input))->object);
		offsets.push_back(std::get<1>(input));
	}
	ASSERT(first <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "first (%zu) exceeds uint32_t max", first);
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindVertexBuffers(static_cast<uint32_t>(first), buffers, offsets, vkDynLoader);
}

void VkRoot::unbind_vertex_buffers(const std::size_t& first, const std::vector<std::tuple<gfx_api::buffer*, std::size_t>>& vertex_buffers_offset)
{
	// ?
}

void VkRoot::disable_all_vertex_buffers()
{
	// ?
}

void VkRoot::bind_streamed_vertex_buffers(const void* data, const std::size_t size)
{
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	ASSERT(size > 0, "bind_streamed_vertex_buffers called with size 0");
	ASSERT(size <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "size (%zu) exceeds uint32_t max", size);
	auto& frameResources = buffering_mechanism::get_current_resources();
	const auto streamedMemory = frameResources.streamedVertexBufferAllocator.alloc(static_cast<uint32_t>(size), 16);
	const auto mappedPtr = frameResources.streamedVertexBufferAllocator.mapMemory(streamedMemory);
	ASSERT(mappedPtr != nullptr, "Failed to map memory");
	memcpy(mappedPtr, data, size);
	frameResources.streamedVertexBufferAllocator.unmapMemory(streamedMemory);
	const auto buffers = std::array<vk::Buffer, 1> { streamedMemory.buffer };
	const auto offsets = std::array<vk::DeviceSize, 1> { streamedMemory.offset };
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindVertexBuffers(0, buffers, offsets, vkDynLoader);
}

// throws a vk::SystemError on an unrecoverable error (like OOM)
void VkRoot::setupSwapchainImages()
{
	const auto buffers = dev.allocateCommandBuffers(
		vk::CommandBufferAllocateInfo()
		.setCommandPool(buffering_mechanism::perFrameResources[0]->pool)
		.setCommandBufferCount(1)
		.setLevel(vk::CommandBufferLevel::ePrimary)
		, vkDynLoader
	);
	vk::CommandBuffer internalCommandBuffer = buffers[0];
	internalCommandBuffer.begin(
		vk::CommandBufferBeginInfo()
		.setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit)
		, vkDynLoader
	);

	const vk::Image swapchainMsaaImage = _surfaceGpu[static_cast<size_t>(gfx_api::PipelineSurfaceId::SwapchainMSAAColor)].image;
	if (swapchainMsaaImage)
	{
		const auto imageMemoryBarriers_ColorImage = std::array<vk::ImageMemoryBarrier, 1> {
			vk::ImageMemoryBarrier()
				.setOldLayout(vk::ImageLayout::eUndefined)
				.setNewLayout(vk::ImageLayout::eColorAttachmentOptimal)
				.setImage(swapchainMsaaImage)
				.setSubresourceRange(vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1))
				.setDstAccessMask(vk::AccessFlagBits::eColorAttachmentRead | vk::AccessFlagBits::eColorAttachmentWrite)
		};
		internalCommandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eAllCommands,
			vk::DependencyFlagBits(), nullptr, nullptr, imageMemoryBarriers_ColorImage, vkDynLoader);
	}

	const vk::Image swapchainDepthImage = _surfaceGpu[static_cast<size_t>(gfx_api::PipelineSurfaceId::SwapchainDepth)].image;
	if (swapchainDepthImage)
	{
		const auto imageMemoryBarriers_DepthStencilImage = std::array<vk::ImageMemoryBarrier, 1> {
			vk::ImageMemoryBarrier()
				.setOldLayout(vk::ImageLayout::eUndefined)
				.setNewLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal)
				.setImage(swapchainDepthImage)
				.setSubresourceRange(vk::ImageSubresourceRange(vkImageAspectForFormat(depthStencilAttachmentFormat), 0, 1, 0, 1))
				.setDstAccessMask(vk::AccessFlagBits::eDepthStencilAttachmentRead | vk::AccessFlagBits::eDepthStencilAttachmentWrite)
		};
		internalCommandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eAllCommands, vk::PipelineStageFlagBits::eAllCommands,
			vk::DependencyFlagBits(), nullptr, nullptr, imageMemoryBarriers_DepthStencilImage, vkDynLoader);
	}

	internalCommandBuffer.end(vkDynLoader);

	try {
		graphicsQueue.submit(
			vk::SubmitInfo()
			.setCommandBufferCount(1)
			.setPCommandBuffers(&internalCommandBuffer),
			vk::Fence()
			, vkDynLoader);
	}
	catch (const vk::OutOfHostMemoryError& e)
	{
		debug(LOG_ERROR, "vk::Queue::submit: OutOfHostMemoryError: %s", e.what());
		throw;
	}
	catch (const vk::OutOfDeviceMemoryError& e)
	{
		debug(LOG_ERROR, "vk::Queue::submit: OutOfDeviceMemoryError: %s", e.what());
		throw;
	}
	catch (const vk::DeviceLostError& e)
	{
		debug(LOG_ERROR, "vk::Queue::submit: DeviceLostError: %s", e.what());
		throw;
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_FATAL, "vk::Queue::submit: unhandled error: %s", e.what());
		throw;
	}

	try {
		graphicsQueue.waitIdle(vkDynLoader);
	}
	catch (const vk::OutOfHostMemoryError& e)
	{
		debug(LOG_ERROR, "vk::Queue::waitIdle: OutOfHostMemoryError: %s", e.what());
		throw;
	}
	catch (const vk::OutOfDeviceMemoryError& e)
	{
		debug(LOG_ERROR, "vk::Queue::waitIdle: OutOfDeviceMemoryError: %s", e.what());
		throw;
	}
	catch (const vk::DeviceLostError& e)
	{
		debug(LOG_ERROR, "vk::Queue::waitIdle: DeviceLostError: %s", e.what());
		throw;
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_FATAL, "vk::Queue::waitIdle: unhandled error: %s", e.what());
		throw;
	}
}

gfx_api::pixel_format gfx_api::vkFormatToPixelFormat(::vk::Format format)
{
	switch (format)
	{
	case ::vk::Format::eR8G8B8A8Unorm:
		return gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	case ::vk::Format::eB8G8R8A8Unorm:
		return gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8;
	case ::vk::Format::eR8G8B8Unorm:
		return gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8;
	case ::vk::Format::eA2B10G10R10UnormPack32:
		return gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32;
	case ::vk::Format::eR16G16B16A16Sfloat:
		return gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT;
	case ::vk::Format::eB10G11R11UfloatPack32:
		return gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32;
	case ::vk::Format::eR8G8B8A8Srgb:
		return gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8;
	case ::vk::Format::eR8G8B8Srgb:
		return gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8;
	case ::vk::Format::eD24UnormS8Uint:
		return gfx_api::pixel_format::FORMAT_D24_UNORM_S8;
	case ::vk::Format::eD32SfloatS8Uint:
		return gfx_api::pixel_format::FORMAT_D32_SFLOAT_S8_UINT;
	case ::vk::Format::eD32Sfloat:
		return gfx_api::pixel_format::FORMAT_D32_SFLOAT;
	default:
		debug(LOG_WARNING, "Unhandled vk::Format for pixel_format mapping: %s", to_string(format).c_str());
		return gfx_api::pixel_format::invalid;
	}
}

::vk::Format gfx_api::pixelFormatToVkFormat(gfx_api::pixel_format format)
{
	switch (format)
	{
	case gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8:
		return ::vk::Format::eR8G8B8A8Unorm;
	case gfx_api::pixel_format::FORMAT_BGRA8_UNORM_PACK8:
		return ::vk::Format::eB8G8R8A8Unorm;
	case gfx_api::pixel_format::FORMAT_RGB8_UNORM_PACK8:
		return ::vk::Format::eR8G8B8Unorm;
	case gfx_api::pixel_format::FORMAT_RG8_UNORM:
		return ::vk::Format::eR8G8Unorm;
	case gfx_api::pixel_format::FORMAT_R8_UNORM:
		return ::vk::Format::eR8Unorm;
	case gfx_api::pixel_format::FORMAT_R16_UNORM:
		return ::vk::Format::eR16Unorm;
	case gfx_api::pixel_format::FORMAT_RG16_UNORM:
		return ::vk::Format::eR16G16Unorm;
	case gfx_api::pixel_format::FORMAT_A2B10G10R10_UNORM_PACK32:
		return ::vk::Format::eA2B10G10R10UnormPack32;
	case gfx_api::pixel_format::FORMAT_R16G16B16A16_SFLOAT:
		return ::vk::Format::eR16G16B16A16Sfloat;
	case gfx_api::pixel_format::FORMAT_B10G11R11_UFLOAT_PACK32:
		return ::vk::Format::eB10G11R11UfloatPack32;
	case gfx_api::pixel_format::FORMAT_RGBA8_SRGB_PACK8:
		return ::vk::Format::eR8G8B8A8Srgb;
	case gfx_api::pixel_format::FORMAT_RGB8_SRGB_PACK8:
		return ::vk::Format::eR8G8B8Srgb;
	case gfx_api::pixel_format::FORMAT_RGB_BC1_SRGB:
		return ::vk::Format::eBc1RgbSrgbBlock;
	case gfx_api::pixel_format::FORMAT_RGBA_BC2_SRGB:
		return ::vk::Format::eBc2SrgbBlock;
	case gfx_api::pixel_format::FORMAT_RGBA_BC3_SRGB:
		return ::vk::Format::eBc3SrgbBlock;
	case gfx_api::pixel_format::FORMAT_RGBA_BPTC_SRGB:
		return ::vk::Format::eBc7SrgbBlock;
	case gfx_api::pixel_format::FORMAT_RGB8_ETC2_SRGB:
		return ::vk::Format::eEtc2R8G8B8SrgbBlock;
	case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC_SRGB:
		return ::vk::Format::eEtc2R8G8B8A8SrgbBlock;
	case gfx_api::pixel_format::FORMAT_ASTC_4x4_SRGB:
		return ::vk::Format::eAstc4x4SrgbBlock;
	case gfx_api::pixel_format::FORMAT_D24_UNORM_S8:
		return ::vk::Format::eD24UnormS8Uint;
	case gfx_api::pixel_format::FORMAT_D32_SFLOAT_S8_UINT:
		return ::vk::Format::eD32SfloatS8Uint;
	case gfx_api::pixel_format::FORMAT_D32_SFLOAT:
		return ::vk::Format::eD32Sfloat;
	case gfx_api::pixel_format::FORMAT_RGB_BC1_UNORM:
		return ::vk::Format::eBc1RgbUnormBlock;
	case gfx_api::pixel_format::FORMAT_RGBA_BC2_UNORM:
		return ::vk::Format::eBc2UnormBlock;
	case gfx_api::pixel_format::FORMAT_RGBA_BC3_UNORM:
		return ::vk::Format::eBc3UnormBlock;
	case gfx_api::pixel_format::FORMAT_R_BC4_UNORM:
		return ::vk::Format::eBc4UnormBlock;
	case gfx_api::pixel_format::FORMAT_RG_BC5_UNORM:
		return ::vk::Format::eBc5UnormBlock;
	case gfx_api::pixel_format::FORMAT_RGBA_BPTC_UNORM:
		return ::vk::Format::eBc7UnormBlock;
	case gfx_api::pixel_format::FORMAT_RGB8_ETC2:
		return ::vk::Format::eEtc2R8G8B8UnormBlock;
	case gfx_api::pixel_format::FORMAT_RGBA8_ETC2_EAC:
		return ::vk::Format::eEtc2R8G8B8A8UnormBlock;
	case gfx_api::pixel_format::FORMAT_R11_EAC:
		return ::vk::Format::eEacR11UnormBlock;
	case gfx_api::pixel_format::FORMAT_RG11_EAC:
		return ::vk::Format::eEacR11G11UnormBlock;
	case gfx_api::pixel_format::FORMAT_ASTC_4x4_UNORM:
		return ::vk::Format::eAstc4x4UnormBlock;
	case gfx_api::pixel_format::FORMAT_RGB8_ETC1:
		// Not supported!
	default:
		debug(LOG_FATAL, "Unsupported format: %d", (int)format);
	}
	throw;
}

vk::Format VkRoot::get_format(const gfx_api::pixel_format& format) const
{
	return gfx_api::pixelFormatToVkFormat(format);
}

bool VkRoot::textureFormatIsSupported(gfx_api::pixel_format_target target, gfx_api::pixel_format format, gfx_api::pixel_format_usage::flags usage)
{
	size_t formatIdx = static_cast<size_t>(format);
	ASSERT_OR_RETURN(false, formatIdx < texture2DFormatsSupport.size(), "Invalid format index: %zu", formatIdx);
	return (texture2DFormatsSupport[formatIdx] & usage) == usage;
}

bool VkRoot::supportsTessellationShaders() const
{
	// enabled at device creation whenever the physical device supports it
	return physDeviceFeatures.tessellationShader;
}

vk::PipelineStageFlags VkRoot::textureSamplingStages() const
{
	// Vertex, fragment and compute all sample VkTexture / VkTextureArray.
	// Tessellation evaluation does too, when the device feature is enabled
	// (that stage is invalid in a barrier otherwise).
	vk::PipelineStageFlags stages = vk::PipelineStageFlagBits::eVertexShader
		| vk::PipelineStageFlagBits::eFragmentShader
		| vk::PipelineStageFlagBits::eComputeShader;
	if (supportsTessellationShaders())
	{
		// (only valid in a barrier with the tessellationShader feature enabled)
		stages |= vk::PipelineStageFlagBits::eTessellationEvaluationShader;
	}
	return stages;
}

bool VkRoot::supportsInstancedRendering()
{
	return true;
}

gfx_api::texture* VkRoot::create_texture(const std::size_t& mipmap_count, const std::size_t& width, const std::size_t& height, const gfx_api::pixel_format& internal_format, const std::string& filename)
{
	auto result = new VkTexture(*this, mipmap_count, width, height, internal_format, filename);
	return result;
}

gfx_api::texture_array* VkRoot::create_texture_array(const std::size_t& mipmap_count, const std::size_t& layer_count, const std::size_t& width, const std::size_t& height, const gfx_api::pixel_format& internal_format, const std::string& filename)
{
	auto result = new VkTextureArray(*this, mipmap_count, layer_count, width, height, internal_format, filename);
	return result;
}

gfx_api::buffer* VkRoot::create_buffer_object(const gfx_api::buffer::usage &usage, const buffer_storage_hint& hint /*= buffer_storage_hint::static_draw*/, const std::string& debugName /*= ""*/)
{
	return new VkBuf(dev, usage, *this, debugName);
}

std::vector<vk::DescriptorSet> VkRoot::allocateDescriptorSet(vk::DescriptorSetLayout arg, vk::DescriptorType descriptorType, uint32_t numDescriptors)
{
	const auto descriptorSet = std::array<vk::DescriptorSetLayout, 1>{ arg };
	buffering_mechanism::get_current_resources().numalloc++;
	return dev.allocateDescriptorSets(
		vk::DescriptorSetAllocateInfo()
			.setDescriptorPool(buffering_mechanism::get_current_resources().getDescriptorPool(1, descriptorType, numDescriptors))
			.setPSetLayouts(descriptorSet.data())
			.setDescriptorSetCount(static_cast<uint32_t>(descriptorSet.size()))
	, vkDynLoader);
}

std::vector<vk::DescriptorSet> VkRoot::allocateDescriptorSets(std::vector<vk::DescriptorSetLayout> args, vk::DescriptorType descriptorType, uint32_t numDescriptors)
{
	buffering_mechanism::get_current_resources().numalloc++;
	return dev.allocateDescriptorSets(
		vk::DescriptorSetAllocateInfo()
			.setDescriptorPool(buffering_mechanism::get_current_resources().getDescriptorPool(static_cast<uint32_t>(args.size()), descriptorType, numDescriptors))
			.setPSetLayouts(args.data())
			.setDescriptorSetCount(static_cast<uint32_t>(args.size()))
	, vkDynLoader);
}

vk::IndexType VkRoot::to_vk(const gfx_api::index_type& index)
{
	switch (index)
	{
	case gfx_api::index_type::u16:
		return vk::IndexType::eUint16;
	case gfx_api::index_type::u32:
		return vk::IndexType::eUint32;
	}
	debug(LOG_FATAL, "Unsupported index_type");
	return vk::IndexType::eNoneNV;
}

void VkRoot::bind_index_buffer(gfx_api::buffer& index_buffer, const gfx_api::index_type& index)
{
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	auto& casted_buf = static_cast<VkBuf&>(index_buffer);
	ASSERT(casted_buf.usage == gfx_api::buffer::usage::index_buffer, "Passed gfx_api::buffer is not an index buffer");
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindIndexBuffer(casted_buf.object, 0, to_vk(index), vkDynLoader);
}

void VkRoot::unbind_index_buffer(gfx_api::buffer&)
{
	// ?
}

void VkRoot::bind_textures(const std::vector<gfx_api::texture_input>& attribute_descriptions, const std::vector<gfx_api::abstract_texture*>& textures)
{
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	ASSERT(textures.size() <= attribute_descriptions.size(), "Received more textures than expected");
	ASSERT(textures.size() <= std::numeric_limits<uint32_t>::max(), "Too many textures: %zu", textures.size());

	const auto set = allocateDescriptorSet(currentPSO->textures_set_layout, vk::DescriptorType::eCombinedImageSampler, static_cast<uint32_t>(textures.size()));

	uint32_t i = 0;
	auto image_descriptor = std::vector<vk::DescriptorImageInfo>{};
	image_descriptor.reserve(textures.size());
	for (auto* texture : textures)
	{
		vk::ImageView imageView;
		vk::ImageLayout imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal;
		if (texture != nullptr)
		{
			auto texture_type = static_cast<VulkanBackendInternalTextureType>(texture->backend_internal_value());
			auto target_type = attribute_descriptions.at(i).target;
			switch (texture_type)
			{
				case VulkanBackendInternalTextureType::Texture:
					ASSERT(target_type == gfx_api::pixel_format_target::texture_2d, "Unexpected target type: (%d)", static_cast<int>(target_type));
					imageView = static_cast<VkTexture*>(texture)->view.get();
					break;
				case VulkanBackendInternalTextureType::TextureArray:
					ASSERT(target_type == gfx_api::pixel_format_target::texture_2d_array, "Unexpected target type: (%d)", static_cast<int>(target_type));
					imageView = static_cast<VkTextureArray*>(texture)->view.get();
					break;
				case VulkanBackendInternalTextureType::DepthMap:
					ASSERT(target_type == gfx_api::pixel_format_target::depth_map, "Unexpected target type: (%d)", static_cast<int>(target_type));
					imageView = static_cast<VkDepthMapImage*>(texture)->view.get();
					break;
				case VulkanBackendInternalTextureType::RenderedImage:
					ASSERT(target_type == gfx_api::pixel_format_target::texture_2d, "Unexpected target type: (%d)", static_cast<int>(target_type));
					imageView = static_cast<VkRenderedImage*>(texture)->view.get();
					break;
				case VulkanBackendInternalTextureType::AttachmentImage:
				{
					ASSERT(target_type == gfx_api::pixel_format_target::texture_2d, "Unexpected target type: (%d)", static_cast<int>(target_type));
					const auto* attachmentImage = static_cast<VkAttachmentImage*>(texture);
					imageView = attachmentImage->view;
					switch (attachmentImage->imageFormat)
					{
					case vk::Format::eD16Unorm:
					case vk::Format::eX8D24UnormPack32:
					case vk::Format::eD32Sfloat:
					case vk::Format::eD16UnormS8Uint:
					case vk::Format::eD24UnormS8Uint:
					case vk::Format::eD32SfloatS8Uint:
						imageLayout = vk::ImageLayout::eDepthStencilReadOnlyOptimal;
						break;
					default:
						break;
					}
					break;
				}
				case VulkanBackendInternalTextureType::SwapchainColorSurface:
				case VulkanBackendInternalTextureType::SwapchainDepthSurface:
					debug(LOG_FATAL, "Swapchain pipeline surfaces are not shader-sampled");
					break;
				case VulkanBackendInternalTextureType::Invalid:
					debug(LOG_FATAL, "Invalid internal texture type??");
					break;
			}
		}

		if (!imageView)
		{
			switch (attribute_descriptions.at(i).target)
			{
				case gfx_api::pixel_format_target::texture_2d:
					imageView = pDefaultTexture->view.get();
					break;
				case gfx_api::pixel_format_target::depth_map:
					imageView = pDefaultDepthMapTexture->view.get();
					break;
				case gfx_api::pixel_format_target::texture_2d_array:
					imageView = pDefaultArrayTexture->view.get();
					break;
			}
		}

		switch (attribute_descriptions.at(i).target)
		{
			case gfx_api::pixel_format_target::texture_2d:
			case gfx_api::pixel_format_target::texture_2d_array:
				// use the default: vk::ImageLayout::eShaderReadOnlyOptimal
				break;
			case gfx_api::pixel_format_target::depth_map:
				imageLayout = vk::ImageLayout::eDepthStencilReadOnlyOptimal;
				break;
		}

		image_descriptor.emplace_back(vk::DescriptorImageInfo()
			.setImageView(imageView)
			.setImageLayout(imageLayout));
		i++;
	}
	i = 0;
	const bool writeLightData = currentPSO->hasLightDataBindings && lightDataBuffers.valid();
	const auto lightBufferInfo = std::array<vk::DescriptorBufferInfo, 2>{
		vk::DescriptorBufferInfo()
			.setBuffer(lightDataBuffers.lightsBuffer)
			.setOffset(lightDataBuffers.lightsOffset)
			.setRange(lightDataBuffers.lightsRange),
		vk::DescriptorBufferInfo()
			.setBuffer(lightDataBuffers.indicesBuffer)
			.setOffset(lightDataBuffers.indicesOffset)
			.setRange(lightDataBuffers.indicesRange)
	};
	// Sized up front: the entries below point into image_descriptor, which must not grow again
	auto write_info = std::vector<vk::WriteDescriptorSet>{};
	write_info.reserve(textures.size() + (writeLightData ? lightBufferInfo.size() : 0));
	for (auto* texture : textures)
	{
		(void)texture; // silence unused variable warning
		write_info.emplace_back(
			vk::WriteDescriptorSet()
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eCombinedImageSampler)
				.setDstSet(set[0])
				.setPImageInfo(&image_descriptor[i])
				.setDstBinding(i)
		);
		i++;
	}
	if (writeLightData)
	{
		const uint32_t lightBindings[] = {lightDataStorageBinding, lightIndexStorageBinding};
		for (size_t b = 0; b < lightBufferInfo.size(); ++b)
		{
			write_info.emplace_back(
				vk::WriteDescriptorSet()
					.setDescriptorCount(1)
					.setDescriptorType(vk::DescriptorType::eStorageBuffer)
					.setDstSet(set[0])
					.setPBufferInfo(&lightBufferInfo[b])
					.setDstBinding(lightBindings[b])
			);
		}
	}
	dev.updateDescriptorSets(write_info, nullptr, vkDynLoader);
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindDescriptorSets(vk::PipelineBindPoint::eGraphics, currentPSO->layout, currentPSO->textures_first_set, set, nullptr, vkDynLoader);
}

void VkRoot::set_constants(const void* buffer, const std::size_t& size)
{
	set_uniforms_set(0, buffer, size);
}

void VkRoot::set_uniforms_set(const size_t& uniform_set, const void* buffer, size_t size)
{
	if (isComputePassActive())
	{
		ASSERT_OR_RETURN(, currentComputePSO != nullptr, "currentComputePSO == NULL");
		ASSERT(size <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "size (%zu) exceeds uint32_t max", size);
		const auto stagingMemory = buffering_mechanism::get_current_resources().uniformBufferAllocator.alloc(static_cast<uint32_t>(size), physDeviceProps.limits.minUniformBufferOffsetAlignment);
		void* mapped = buffering_mechanism::get_current_resources().uniformBufferAllocator.mapMemory(stagingMemory);
		memcpy(reinterpret_cast<uint8_t*>(mapped), buffer, size);
		const auto bufferInfo = vk::DescriptorBufferInfo(stagingMemory.buffer, 0, size);
		auto sets = allocateDescriptorSet(currentComputePSO->cbuffer_set_layout[uniform_set], vk::DescriptorType::eUniformBufferDynamic, 1);
		const auto descriptorWrite = std::array<vk::WriteDescriptorSet, 1>{
			vk::WriteDescriptorSet()
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eUniformBufferDynamic)
				.setDstBinding(0)
				.setPBufferInfo(&bufferInfo)
				.setDstSet(sets[0])
		};
		dev.updateDescriptorSets(descriptorWrite, nullptr, vkDynLoader);
		const auto dynamicOffsets = std::array<uint32_t, 1>{ stagingMemory.offset };
		buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindDescriptorSets(
			vk::PipelineBindPoint::eCompute, currentComputePSO->layout, static_cast<uint32_t>(uniform_set), sets[0], dynamicOffsets, vkDynLoader);
		return;
	}
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	ASSERT(size <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "size (%zu) exceeds uint32_t max", size);
	const auto stagingMemory = buffering_mechanism::get_current_resources().uniformBufferAllocator.alloc(static_cast<uint32_t>(size), physDeviceProps.limits.minUniformBufferOffsetAlignment);
	void * pDynamicUniformBufferMapped = buffering_mechanism::get_current_resources().uniformBufferAllocator.mapMemory(stagingMemory);
	memcpy(reinterpret_cast<uint8_t*>(pDynamicUniformBufferMapped), buffer, size);

	bindUniformBufferRange(uniform_set, stagingMemory.buffer, stagingMemory.offset, size);
}

void VkRoot::bindUniformBufferRange(const size_t& uniform_set, vk::Buffer buffer, uint32_t offset, size_t size)
{
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	const auto bufferInfo = vk::DescriptorBufferInfo(buffer, 0, size);

	vk::DescriptorSet descSet;
	auto perFrame_perPSO_dynamicUniformDescriptorSets = buffering_mechanism::get_current_resources().perPSO_dynamicUniformBufferDescriptorSets.find(currentPSO);
	if ((perFrame_perPSO_dynamicUniformDescriptorSets != buffering_mechanism::get_current_resources().perPSO_dynamicUniformBufferDescriptorSets.end())
		&& (perFrame_perPSO_dynamicUniformDescriptorSets->second.size() > uniform_set))
	{
		auto &uniformSetDescriptorSets = perFrame_perPSO_dynamicUniformDescriptorSets->second[uniform_set];
		if (uniformSetDescriptorSets.has_value() && uniformSetDescriptorSets.value().first == bufferInfo)
		{
			descSet = uniformSetDescriptorSets.value().second;
		}
	}

	if (!descSet)
	{
		auto sets = allocateDescriptorSet(currentPSO->cbuffer_set_layout[uniform_set], vk::DescriptorType::eUniformBufferDynamic, 1);
		descSet = sets[0];
		const auto descriptorWrite = std::array<vk::WriteDescriptorSet, 1>{
			vk::WriteDescriptorSet()
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eUniformBufferDynamic)
				.setDstBinding(0)
				.setPBufferInfo(&bufferInfo)
				.setDstSet(descSet)
		};
		dev.updateDescriptorSets(descriptorWrite, nullptr, vkDynLoader);
		if (perFrame_perPSO_dynamicUniformDescriptorSets == buffering_mechanism::get_current_resources().perPSO_dynamicUniformBufferDescriptorSets.end())
		{
			auto result = buffering_mechanism::get_current_resources().perPSO_dynamicUniformBufferDescriptorSets.insert(perFrameResources_t::PerPSODynamicUniformBufferDescriptorSets::value_type(currentPSO, std::vector<optional<perFrameResources_t::DynamicUniformBufferDescriptorSets>>()));
			perFrame_perPSO_dynamicUniformDescriptorSets = result.first;
		}
		perFrame_perPSO_dynamicUniformDescriptorSets->second.resize(currentPSO->cbuffer_set_layout.size());
		perFrame_perPSO_dynamicUniformDescriptorSets->second[uniform_set] = perFrameResources_t::DynamicUniformBufferDescriptorSets( bufferInfo, descSet);
	}
	const auto dynamicOffsets = std::array<uint32_t, 1> { offset };
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindDescriptorSets(vk::PipelineBindPoint::eGraphics, currentPSO->layout, static_cast<uint32_t>(uniform_set), descSet, dynamicOffsets, vkDynLoader);
}

void VkRoot::upload_light_data(const void* lights, size_t lightBytes, const void* indices, size_t indexBytes)
{
	ASSERT_OR_RETURN(, buffering_mechanism::isInitialized(), "Buffering mechanism is not initialized");
	ASSERT_OR_RETURN(, lightBytes <= static_cast<size_t>(std::numeric_limits<uint32_t>::max())
		&& indexBytes <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "light data exceeds uint32_t max");

	auto& lightAllocator = buffering_mechanism::get_current_resources().lightDataBufferAllocator;
	const auto alignment = physDeviceProps.limits.minStorageBufferOffsetAlignment;

	// A descriptor's range can't be empty
	const auto lightsRange = std::max<uint32_t>(static_cast<uint32_t>(lightBytes), sizeof(glm::vec4));
	const auto indicesRange = std::max<uint32_t>(static_cast<uint32_t>(indexBytes), sizeof(glm::vec4));

	const auto lightsMemory = lightAllocator.alloc(lightsRange, alignment);
	memcpy(lightAllocator.mapMemory(lightsMemory), lights, lightBytes);
	const auto indicesMemory = lightAllocator.alloc(indicesRange, alignment);
	memcpy(lightAllocator.mapMemory(indicesMemory), indices, indexBytes);

	lightDataBuffers = LightDataBuffers{
		lightsMemory.buffer, lightsMemory.offset, lightsRange,
		indicesMemory.buffer, indicesMemory.offset, indicesRange
	};
}

gfx_api::frame_uniform_allocation VkRoot::upload_frame_uniform_raw(const void* data, size_t size)
{
	ASSERT_OR_RETURN({}, buffering_mechanism::isInitialized(), "Buffering mechanism is not initialized");
	ASSERT_OR_RETURN({}, size <= static_cast<size_t>(std::numeric_limits<uint32_t>::max()), "size (%zu) exceeds uint32_t max", size);
	const auto stagingMemory = buffering_mechanism::get_current_resources().uniformBufferAllocator.alloc(static_cast<uint32_t>(size), physDeviceProps.limits.minUniformBufferOffsetAlignment);
	void * pDynamicUniformBufferMapped = buffering_mechanism::get_current_resources().uniformBufferAllocator.mapMemory(stagingMemory);
	memcpy(reinterpret_cast<uint8_t*>(pDynamicUniformBufferMapped), data, size);

	frameUniforms.push_back(FrameUniform{stagingMemory.buffer, stagingMemory.offset, static_cast<uint32_t>(size)});

	gfx_api::frame_uniform_allocation result;
	result.handle = frameUniforms.size(); // one based, so a zero handle stays invalid
	result.offset = stagingMemory.offset;
	result.size = static_cast<uint32_t>(size);
	result.generation = frameUniformGeneration();
	return result;
}

void VkRoot::set_frame_uniform_at(size_t slot, const gfx_api::frame_uniform_allocation& allocation, std::type_index type)
{
	if (isComputePassActive())
	{
		ASSERT_OR_RETURN(, currentComputePSO != nullptr, "currentComputePSO == NULL");
		ASSERT_OR_RETURN(, slot < currentComputePSO->cbuffer_set_layout.size(), "Uniform set %zu is out of range", slot);
		if (allocation.generation == 0 || !allocation.valid() || allocation.generation != frameUniformGeneration()
			|| allocation.handle == 0 || allocation.handle > frameUniforms.size())
		{
			return;
		}
		const auto& uploaded = frameUniforms[static_cast<size_t>(allocation.handle) - 1];
		const auto bufferInfo = vk::DescriptorBufferInfo(uploaded.buffer, 0, uploaded.size);
		auto sets = allocateDescriptorSet(currentComputePSO->cbuffer_set_layout[slot], vk::DescriptorType::eUniformBufferDynamic, 1);
		const auto descriptorWrite = std::array<vk::WriteDescriptorSet, 1>{
			vk::WriteDescriptorSet()
				.setDescriptorCount(1)
				.setDescriptorType(vk::DescriptorType::eUniformBufferDynamic)
				.setDstBinding(0)
				.setPBufferInfo(&bufferInfo)
				.setDstSet(sets[0])
		};
		dev.updateDescriptorSets(descriptorWrite, nullptr, vkDynLoader);
		const auto dynamicOffsets = std::array<uint32_t, 1>{ uploaded.offset };
		buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindDescriptorSets(
			vk::PipelineBindPoint::eCompute, currentComputePSO->layout, static_cast<uint32_t>(slot), sets[0], dynamicOffsets, vkDynLoader);
		return;
	}
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	ASSERT_OR_RETURN(, slot < currentPSO->cbuffer_set_layout.size(), "Uniform set %zu is out of range (have %zu)", slot, currentPSO->cbuffer_set_layout.size());
	ASSERT(slot >= currentPSO->uniformBlockTypes.size() || currentPSO->uniformBlockTypes[slot] == type,
		"Uniform set %zu holds %s, not %s", slot, currentPSO->uniformBlockTypes[slot].name(), type.name());

	// Nothing was uploaded for this block this frame, which is the ordinary case for a transport that does not declare it.
	// (Generations start at one, so this cannot be a stale reference.)
	if (allocation.generation == 0)
	{
		return;
	}

	// A reference from an earlier frame points into storage the frame rotation has since reused.
	if (!allocation.valid() || allocation.generation != frameUniformGeneration()
		|| allocation.handle == 0 || allocation.handle > frameUniforms.size())
	{
		// Deliberately bind nothing: leaving the previous descriptor in place would draw whatever
		// another pipeline last put on this set (which might still look plausible)
		ASSERT(false, "Uniform set %zu was given a frame uniform from generation %" PRIu32 " (current is %" PRIu32 ")",
			slot, allocation.generation, frameUniformGeneration());
		return;
	}

	const auto& uploaded = frameUniforms[static_cast<size_t>(allocation.handle) - 1];
	bindUniformBufferRange(slot, uploaded.buffer, uploaded.offset, uploaded.size);
}

void VkRoot::set_uniforms(const size_t& first, const std::vector<std::tuple<const void*, size_t>>& uniform_blocks)
{
	if (isComputePassActive())
	{
		ASSERT_OR_RETURN(, currentComputePSO != nullptr, "currentComputePSO == NULL");
		for (size_t i = 0, e = uniform_blocks.size(); i < e && (first + i) < currentComputePSO->cbuffer_set_layout.size(); ++i)
		{
			auto* buffer = std::get<0>(uniform_blocks[i]);
			if (buffer == nullptr)
			{
				continue;
			}
			set_uniforms_set(first + i, buffer, std::get<1>(uniform_blocks[i]));
		}
		return;
	}
	ASSERT_OR_RETURN(, currentPSO != nullptr, "currentPSO == NULL");
	for (size_t i = 0, e = uniform_blocks.size(); i < e && (first + i) < currentPSO->cbuffer_set_layout.size(); ++i)
	{
		auto* buffer = std::get<0>(uniform_blocks[i]);
		if (buffer == nullptr)
		{
			continue;
		}
		set_uniforms_set((first + i), buffer, std::get<1>(uniform_blocks[i]));
	}
}

void VkRoot::bind_pipeline(gfx_api::pipeline_state_object* pso, bool /*notextures*/)
{
	ASSERT(!isComputePassActive(), "bind_pipeline during a compute pass");
	ASSERT_OR_RETURN(, renderGraphExecuting() && hasActivePass,
		"bind_pipeline() called outside render graph record callback");

	VkPSOId* newPSOId = static_cast<VkPSOId*>(pso);
	// lookup PSO
	auto& pipelineInfo = createdPipelines[newPSOId->psoID];
	VkPSO* newPSO = pipelineInfo.renderPassPSO[currentRenderPassId];
	if (!newPSO)
	{
		// Must build this pipeline for a different render pass
		reportPipelineBuiltOnFirstUse(pipelineInfo.createInfo, static_cast<size_t>(currentRenderPassId));
		auto& renderPass = renderPasses[currentRenderPassId];
		newPSO = new VkPSO(dev, physDeviceProps.limits, pipelineInfo.createInfo, renderPass.rp, renderPass.rp_compat_info, renderPass.msaaSamples, vkDynLoader, *this);
		pipelineInfo.renderPassPSO[currentRenderPassId] = newPSO;
	}
	if (currentPSO != newPSO)
	{
		currentPSO = newPSO;
		buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->bindPipeline(vk::PipelineBindPoint::eGraphics, currentPSO->object, vkDynLoader);
	}
}

// throws a vk::SystemError on an unrecoverable error (like OOM)
VkRoot::SwapchainAcquireStatus VkRoot::tryAcquireSwapchainImage()
{
	vk::ResultValue<uint32_t> acquireNextImageResult = vk::ResultValue<uint32_t>(vk::Result::eNotReady, 0);
	try {
		acquireNextImageResult = dev.acquireNextImageKHR(swapchain, -1, buffering_mechanism::get_current_resources().imageAcquireSemaphore, vk::Fence(), vkDynLoader);
	}
	catch (const vk::OutOfDateKHRError&)
	{
		debug(LOG_3D, "vk::Device::acquireNextImageKHR: ErrorOutOfDateKHR");
		return SwapchainAcquireStatus::OutOfDate;
	}
	catch (const vk::SurfaceLostKHRError&)
	{
		debug(LOG_3D, "vk::Device::acquireNextImageKHR: ErrorSurfaceLostKHR");
		return SwapchainAcquireStatus::SurfaceLost;
	}
	catch (const vk::DeviceLostError& e)
	{
		debug(LOG_ERROR, "vk::Device::acquireNextImageKHR: DeviceLostError: %s", e.what());
		throw;
	}
	catch (const vk::SystemError& e)
	{
		debug(LOG_ERROR, "vk::Device::acquireNextImageKHR: unhandled error: %s", e.what());
		throw;
	}

	if (acquireNextImageResult.result == vk::Result::eSuboptimalKHR)
	{
		debug(LOG_3D, "vk::Device::acquireNextImageKHR returned eSuboptimalKHR");
		// Do not consume the image index - coordinator decides defer vs recreate+retry.
		return SwapchainAcquireStatus::Suboptimal;
	}

	if (acquireNextImageResult.result != vk::Result::eSuccess)
	{
		debug(LOG_ERROR, "vk::Device::acquireNextImageKHR: unexpected result: %s",
			vk::to_string(acquireNextImageResult.result).c_str());
		WZ_THROW_VK_RESULT_EXCEPTION(acquireNextImageResult.result, "acquireNextImageKHR unexpected result");
	}

	currentSwapchainIndex = acquireNextImageResult.value;
	buffering_mechanism::get_current_resources().swapchainImageAcquired = true;
	_frameLayoutTracker.beginFrame();
	return SwapchainAcquireStatus::Success;
}

void VkRoot::rebindOpenScreenFrameResources()
{
	ASSERT(_screenFrameOpen, "rebindOpenScreenFrameResources requires an open screen frame");
	ASSERT(buffering_mechanism::isInitialized(), "rebindOpenScreenFrameResources: buffering not initialized");

	auto& frameResources = buffering_mechanism::get_current_resources();
	frameHasDrawCommands = false;
	ASSERT(!hasActivePass, "Active pass at open-screen-frame rebind");

	frameResources.ensureTransferRecordingBegun(vkDynLoader);
	_framebufferCache.releaseAll();
}

gfx_api::abstract_texture* VkRoot::getPipelineSurface(gfx_api::PipelineSurfaceId id)
{
	return _pipelineSurfaces.get(id);
}

uint64_t VkRoot::pipelineSurfaceGeneration(gfx_api::PipelineSurfaceId id) const
{
	return _pipelineSurfaces.generation(id);
}

gfx_api::PipelineSurfaceUsage VkRoot::pipelineSurfaceUsage(gfx_api::PipelineSurfaceId id) const
{
	return _pipelineSurfaces.usage(id);
}

const gfx_api::ResolvedSurfaceSpec& VkRoot::resolvedPipelineSurface(gfx_api::PipelineSurfaceId id) const
{
	return _pipelineSurfaces.spec(id);
}

bool VkRoot::isSceneMSAAEnabled() const
{
	return msaaSamples != vk::SampleCountFlagBits::e1;
}

bool VkRoot::isSwapchainMSAAEnabled() const
{
	return msaaSamplesSwapchain != vk::SampleCountFlagBits::e1;
}

bool VkRoot::isMultisampledColorAttachment(gfx_api::abstract_texture* texture) const
{
	if (auto* attachmentImage = dynamic_cast<VkAttachmentImage*>(texture))
	{
		return attachmentImage->samples != vk::SampleCountFlagBits::e1;
	}
	return false;
}

gfx_api::pixel_format VkRoot::getDepthStencilFormat() const
{
	if (depthStencilAttachmentFormat != vk::Format::eUndefined)
	{
		const gfx_api::pixel_format fmt = gfx_api::vkFormatToPixelFormat(depthStencilAttachmentFormat);
		if (fmt != gfx_api::pixel_format::invalid)
		{
			return fmt;
		}
	}
	return surfaceCapabilities().depthStencilFormat;
}

gfx_api::PipelineSurfaceSyncInputs VkRoot::pipelineSurfaceSyncInputs() const
{
	gfx_api::PipelineSurfaceSyncInputs inputs;
	const uint32_t w = swapchainSize.width;
	const uint32_t h = swapchainSize.height;
	if (w > 0 && h > 0)
	{
		inputs.drawableW = w;
		inputs.drawableH = h;
		const uint32_t scalePercent = getSceneRenderScalePercent();
		inputs.sceneW = std::max((w * scalePercent) / 100u, 2u);
		inputs.sceneH = std::max((h * scalePercent) / 100u, 2u);
	}
	inputs.shadowMapSize = depthMapSize;
	inputs.numShadowCascades = static_cast<uint32_t>(std::min<size_t>(depthPassCount, WZ_MAX_SHADOW_CASCADES));
	inputs.sceneMsaaSamples = static_cast<uint32_t>(msaaSamples);
	inputs.swapchainMsaaSamples = static_cast<uint32_t>(msaaSamplesSwapchain);
	inputs.presentColorFormat = gfx_api::vkFormatToPixelFormat(surfaceFormat.format);
	if (inputs.presentColorFormat == gfx_api::pixel_format::invalid)
	{
		inputs.presentColorFormat = gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	}
	inputs.fsr1SceneUpscale = (getSceneUpscalingMode() == gfx_api::context::scene_upscaling_mode::fsr1);
	inputs.sceneDynamicResolution = sceneDynamicResolutionEnabled();
	inputs.smaa = smaaEnabled();
	inputs.hdrScene = gfx_api::is_float_format(surfaceCapabilities().sceneColorFormat);
	inputs.effects = storedSceneEffectSurfaces();
	inputs.prepassNeeds = gfx_api::prepassNeeds(inputs.effects);
	return inputs;
}

gfx_api::SurfaceCapabilityHints VkRoot::surfaceCapabilities() const
{
	gfx_api::SurfaceCapabilityHints caps;
	caps.sceneColorFormat = (sceneColorVkFormat != vk::Format::eUndefined)
		? gfx_api::vkFormatToPixelFormat(sceneColorVkFormat)
		: gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	if (caps.sceneColorFormat == gfx_api::pixel_format::invalid)
	{
		caps.sceneColorFormat = gfx_api::pixel_format::FORMAT_RGBA8_UNORM_PACK8;
	}
	// Surfaces after the tonemap use the scene format. Under HDR they hold the tonemap output, since SMAA
	// and FSR need display range input.
	caps.displayColorFormat = caps.sceneColorFormat;
	caps.depthStencilFormat = (depthStencilAttachmentFormat != vk::Format::eUndefined)
		? gfx_api::vkFormatToPixelFormat(depthStencilAttachmentFormat)
		: gfx_api::pixel_format::FORMAT_D24_UNORM_S8;
	if (caps.depthStencilFormat == gfx_api::pixel_format::invalid)
	{
		caps.depthStencilFormat = gfx_api::pixel_format::FORMAT_D24_UNORM_S8;
	}
	caps.depthSampledFormat = (depthBufferFormat != vk::Format::eUndefined)
		? gfx_api::vkFormatToPixelFormat(depthBufferFormat)
		: gfx_api::pixel_format::FORMAT_D24_UNORM_S8;
	if (caps.depthSampledFormat == gfx_api::pixel_format::invalid)
	{
		caps.depthSampledFormat = gfx_api::pixel_format::FORMAT_D24_UNORM_S8;
	}
	// (Vulkan requires RGBA16F to render as a color attachment)
	caps.halfFloatColor = true;
	return caps;
}

bool VkRoot::ensurePipelineSurfaces(const gfx_api::ResolvedSurfaceTable& specs)
{
	PipelineSurfaceAllocator alloc(*this);
	return _pipelineSurfaces.ensure(specs, alloc);
}

void VkRoot::purgeFrameResources()
{
	_framebufferCache.purgeUnused([this](uint64_t framebufferHandle) {
		deferDestroyFramebuffer(vk::Framebuffer(gfx_api::vk::decodeHandle<VkFramebuffer>(framebufferHandle)));
	});
}

void VkRoot::resetImageLayoutTracker()
{
	// (the persistent surfaces outlive a swapchain recreate, and keep their contents: a pass reading what an earlier
	// frame wrote to one transitions it from its tracked layout, where Undefined would let the driver discard it)
	std::vector<gfx_api::PipelineSurfaceId> persistent;
	gfx_api::collectPipelineSurfaceIdsByLifetime(gfx_api::SurfaceLifetimePolicy::Persistent, persistent);
	std::vector<gfx_api::abstract_texture*> keep;
	for (gfx_api::PipelineSurfaceId id : persistent)
	{
		if (gfx_api::abstract_texture* texture = _pipelineSurfaces.get(id))
		{
			keep.push_back(texture);
		}
	}
	_frameLayoutTracker.resetKeeping(keep);
}

void VkRoot::setImageLayout(gfx_api::abstract_texture* texture, vk::ImageLayout layout)
{
	setImageLayout(gfx_api::layoutSubresourceKey(texture), layout);
}

void VkRoot::setImageLayout(const gfx_api::LayoutSubresourceKey& subresource, vk::ImageLayout layout)
{
	ASSERT(!uploadOwnedTextureLayout(subresource).has_value(),
		"Upload-owned textures track their own layout and must not enter the frame layout tracker");
	_frameLayoutTracker.set(subresource, layout);
}

optional<vk::ImageLayout> VkRoot::uploadOwnedTextureLayout(const gfx_api::LayoutSubresourceKey& subresource) const
{
	if (subresource.texture == nullptr)
	{
		return nullopt;
	}
	switch (static_cast<VulkanBackendInternalTextureType>(subresource.texture->backend_internal_value()))
	{
		case VulkanBackendInternalTextureType::Texture:
		{
			const auto* texture = static_cast<const VkTexture*>(subresource.texture);
			ASSERT(subresource.arrayLayer == 0, "VkTexture has a single layer (asked for layer %" PRIu32 ")", subresource.arrayLayer);
			const bool levelInitialized = (subresource.mipLevel < texture->mipLevelInitialized.size())
				&& texture->mipLevelInitialized[subresource.mipLevel];
			return (levelInitialized) ? vk::ImageLayout::eShaderReadOnlyOptimal : vk::ImageLayout::eUndefined;
		}
		case VulkanBackendInternalTextureType::TextureArray:
		{
			const auto* textureArray = static_cast<const VkTextureArray*>(subresource.texture);
			if (textureArray->transitionedToTransferDstFormat)
			{
				return vk::ImageLayout::eTransferDstOptimal;
			}
			return (textureArray->contentsInitialized) ? vk::ImageLayout::eShaderReadOnlyOptimal : vk::ImageLayout::eUndefined;
		}
		default:
			return nullopt;
	}
}

vk::ImageLayout VkRoot::getImageLayout(gfx_api::abstract_texture* texture) const
{
	return getImageLayout(gfx_api::layoutSubresourceKey(texture));
}

vk::ImageLayout VkRoot::getImageLayout(const gfx_api::LayoutSubresourceKey& subresource) const
{
	return _frameLayoutTracker.get(subresource);
}

vk::Image VkRoot::getVkImageHandle(gfx_api::abstract_texture* texture) const
{
	ASSERT_OR_RETURN(vk::Image(), texture != nullptr, "Null texture for layout transition");
	if (auto* renderedImage = dynamic_cast<VkRenderedImage*>(texture))
	{
		return renderedImage->object;
	}
	if (auto* depthImage = dynamic_cast<VkDepthMapImage*>(texture))
	{
		return depthImage->object;
	}
	if (auto* attachmentImage = dynamic_cast<VkAttachmentImage*>(texture))
	{
		return attachmentImage->image;
	}
	if (auto* vkTexture = dynamic_cast<VkTexture*>(texture))
	{
		return vkTexture->object;
	}
	if (auto* vkTextureArray = dynamic_cast<VkTextureArray*>(texture))
	{
		return vkTextureArray->object;
	}
	if (dynamic_cast<VkSwapchainColorSurface*>(texture) != nullptr)
	{
		ASSERT_OR_RETURN(vk::Image(), currentSwapchainIndex < swapchainImages.size(),
			"Swapchain image index out of range");
		return swapchainImages[currentSwapchainIndex];
	}
	if (dynamic_cast<VkSwapchainDepthSurface*>(texture) != nullptr)
	{
		return _surfaceGpu[static_cast<size_t>(gfx_api::PipelineSurfaceId::SwapchainDepth)].image;
	}
	debug(LOG_FATAL, "Unsupported texture type for layout transition");
	return vk::Image();
}

vk::ImageAspectFlags VkRoot::getVkImageAspect(gfx_api::abstract_texture* texture) const
{
	if (dynamic_cast<VkDepthMapImage*>(texture) != nullptr)
	{
		return vkImageAspectForFormat(depthBufferFormat);
	}
	if (auto* swapchainDepth = dynamic_cast<VkSwapchainDepthSurface*>(texture))
	{
		return vkImageAspectForFormat(swapchainDepth->imageFormat);
	}
	if (auto* attachmentImage = dynamic_cast<VkAttachmentImage*>(texture))
	{
		const vk::ImageAspectFlags aspect = vkImageAspectForFormat(attachmentImage->imageFormat);
		if (aspect != vk::ImageAspectFlagBits::eColor)
		{
			return aspect;
		}
	}
	return vk::ImageAspectFlagBits::eColor;
}

void VkRoot::transitionImageLayout(vk::CommandBuffer cmdBuffer,
	const gfx_api::LayoutSubresourceKey& subresource, vk::ImageLayout oldLayout, vk::ImageLayout newLayout,
	vk::PipelineStageFlags srcStage, vk::PipelineStageFlags dstStage,
	vk::AccessFlags srcAccess, vk::AccessFlags dstAccess)
{
	ASSERT_OR_RETURN(, subresource.texture != nullptr, "Null texture for layout transition");
	if (oldLayout == newLayout)
	{
		return;
	}

	const auto barrier = vk::ImageMemoryBarrier()
		.setImage(getVkImageHandle(subresource.texture))
		.setOldLayout(oldLayout)
		.setNewLayout(newLayout)
		.setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
		.setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
		.setSubresourceRange(vk::ImageSubresourceRange(
			getVkImageAspect(subresource.texture),
			subresource.mipLevel, 1,
			subresource.arrayLayer, 1))
		.setSrcAccessMask(srcAccess)
		.setDstAccessMask(dstAccess);

	cmdBuffer.pipelineBarrier(srcStage, dstStage, vk::DependencyFlags(), nullptr, nullptr, barrier, vkDynLoader);
	ASSERT(!uploadOwnedTextureLayout(subresource).has_value(),
		"Upload-owned textures track their own layout and must not enter the frame layout tracker");
	_frameLayoutTracker.setAfterBarrier(subresource, newLayout, dstStage, dstAccess);
}

void VkRoot::transitionImageLayout(vk::CommandBuffer cmdBuffer, gfx_api::abstract_texture* texture, vk::ImageLayout oldLayout,
	vk::ImageLayout newLayout, vk::PipelineStageFlags srcStage, vk::PipelineStageFlags dstStage,
	vk::AccessFlags srcAccess, vk::AccessFlags dstAccess)
{
	transitionImageLayout(cmdBuffer, gfx_api::layoutSubresourceKey(texture),
		oldLayout, newLayout, srcStage, dstStage, srcAccess, dstAccess);
}

void VkRoot::transitionImageLayout(vk::CommandBuffer cmdBuffer, gfx_api::abstract_texture* texture, vk::ImageLayout newLayout,
	vk::PipelineStageFlags srcStage, vk::PipelineStageFlags dstStage, vk::AccessFlags srcAccess, vk::AccessFlags dstAccess)
{
	transitionImageLayout(cmdBuffer, texture, getImageLayout(texture), newLayout, srcStage, dstStage, srcAccess, dstAccess);
}

void VkRoot::emitPrePassBarriers(const gfx_api::ExecutionBatch& batch,
	const std::vector<gfx_api::CompiledPass>& compiledPasses)
{
	_barrierEmitter.emitBatch(batch, compiledPasses);
}

void VkRoot::applyCompiledPostPassLayouts(const gfx_api::CompiledPass& pass)
{
	_frameLayoutTracker.applyPostPassUpdates(pass);
#if defined(DEBUG)
	for (const gfx_api::LayoutStateUpdate& update : pass.postPassLayoutUpdates)
	{
		if (update.texture == nullptr)
		{
			continue;
		}
		const vk::ImageLayout vkLayout = gfx_api::vk::toVkImageLayout(update.layout);
		const vk::ImageLayout trackedLayout = _frameLayoutTracker.get(gfx_api::layoutSubresourceKey(
			update.texture, update.arrayLayer, update.mipLevel));
		ASSERT(trackedLayout == vkLayout,
			"FrameLayoutTracker mismatch after post-pass update for texture %p (expected %d, got %d)",
			static_cast<void*>(update.texture), static_cast<int>(vkLayout), static_cast<int>(trackedLayout));
	}
#endif
}

void VkRoot::ensureRenderPassPSOCapacity(size_t requiredCount)
{
	for (auto& pipelineInfo : createdPipelines)
	{
		if (pipelineInfo.renderPassPSO.size() < requiredCount)
		{
			pipelineInfo.renderPassPSO.resize(requiredCount, nullptr);
		}
	}
}

void VkRoot::destroyRenderPassIndexedPSOs(size_t fromIndex)
{
	for (auto& pipelineInfo : createdPipelines)
	{
		for (size_t i = fromIndex; i < pipelineInfo.renderPassPSO.size(); ++i)
		{
			if (pipelineInfo.renderPassPSO[i] != nullptr)
			{
				delete pipelineInfo.renderPassPSO[i];
				pipelineInfo.renderPassPSO[i] = nullptr;
			}
		}
		if (pipelineInfo.renderPassPSO.size() > fromIndex)
		{
			pipelineInfo.renderPassPSO.resize(fromIndex);
		}
	}
}

vk::Format VkRoot::getAttachmentVkFormat(gfx_api::abstract_texture* texture) const
{
	ASSERT_OR_RETURN(vk::Format::eUndefined, texture != nullptr, "Null attachment texture");
	if (auto* renderedImage = dynamic_cast<VkRenderedImage*>(texture))
	{
		return renderedImage->imageFormat;
	}
	if (auto* depthImage = dynamic_cast<VkDepthMapImage*>(texture))
	{
		return depthImage->depthMapFormat;
	}
	if (auto* attachmentImage = dynamic_cast<VkAttachmentImage*>(texture))
	{
		return attachmentImage->imageFormat;
	}
	if (auto* swapchainColor = dynamic_cast<VkSwapchainColorSurface*>(texture))
	{
		return swapchainColor->imageFormat;
	}
	if (auto* swapchainDepth = dynamic_cast<VkSwapchainDepthSurface*>(texture))
	{
		return swapchainDepth->imageFormat;
	}
	debug(LOG_FATAL, "Unsupported attachment texture type for dynamic pass");
	return vk::Format::eUndefined;
}

vk::SampleCountFlagBits VkRoot::getAttachmentVkSamples(gfx_api::abstract_texture* texture) const
{
	ASSERT_OR_RETURN(vk::SampleCountFlagBits::e1, texture != nullptr, "Null attachment texture");
	if (auto* attachmentImage = dynamic_cast<VkAttachmentImage*>(texture))
	{
		return attachmentImage->samples;
	}
	if (auto* swapchainDepth = dynamic_cast<VkSwapchainDepthSurface*>(texture))
	{
		return swapchainDepth->samples;
	}
	return vk::SampleCountFlagBits::e1;
}

vk::ImageView VkRoot::getAttachmentImageView(const gfx_api::AttachmentDesc& attachment) const
{
	ASSERT_OR_RETURN(vk::ImageView(), attachment.texture != nullptr, "Null attachment texture");
	if (auto* renderedImage = dynamic_cast<VkRenderedImage*>(attachment.texture))
	{
		return renderedImage->view.get();
	}
	if (auto* depthImage = dynamic_cast<VkDepthMapImage*>(attachment.texture))
	{
		if (attachment.pipelineSurfaceId.has_value()
			&& attachment.pipelineSurfaceId.value() == gfx_api::PipelineSurfaceId::ShadowMap)
		{
			const auto& cascadeViews =
				_surfaceGpu[static_cast<size_t>(gfx_api::PipelineSurfaceId::ShadowMap)].cascadeViews;
			ASSERT_OR_RETURN(vk::ImageView(), attachment.arrayLayer < cascadeViews.size(),
				"Shadow cascade arrayLayer %u out of range (%zu)", attachment.arrayLayer, cascadeViews.size());
			return cascadeViews[attachment.arrayLayer].get();
		}
		return depthImage->view.get();
	}
	if (auto* attachmentImage = dynamic_cast<VkAttachmentImage*>(attachment.texture))
	{
		return attachmentImage->view;
	}
	if (dynamic_cast<VkSwapchainColorSurface*>(attachment.texture) != nullptr)
	{
		ASSERT_OR_RETURN(vk::ImageView(), !swapchainImageView.empty(), "No swapchain image views");
		ASSERT_OR_RETURN(vk::ImageView(), currentSwapchainIndex < swapchainImageView.size(),
			"Swapchain index out of range");
		return swapchainImageView[currentSwapchainIndex];
	}
	if (dynamic_cast<VkSwapchainDepthSurface*>(attachment.texture) != nullptr)
	{
		return _surfaceGpu[static_cast<size_t>(gfx_api::PipelineSurfaceId::SwapchainDepth)].view;
	}
	debug(LOG_FATAL, "Unsupported attachment texture type for dynamic pass");
	return vk::ImageView();
}

size_t VkRoot::getOrCreatePassRenderPassId(const gfx_api::vk::PassLayoutKey& key)
{
	return _renderPassLayoutCache.getOrCreate(key);
}

void VkRoot::applyViewport(vk::CommandBuffer cmdBuffer, uint32_t width, uint32_t height, float minDepth, float maxDepth)
{
	const auto viewports = std::array<vk::Viewport, 1> {
		vk::Viewport()
			.setWidth(static_cast<float>(width))
			.setHeight(static_cast<float>(height))
			.setMinDepth(minDepth)
			.setMaxDepth(maxDepth)
	};
	cmdBuffer.setViewport(0, viewports, vkDynLoader);
	const auto scissors = std::array<vk::Rect2D, 1> {
		vk::Rect2D().setExtent(vk::Extent2D(width, height))
	};
	cmdBuffer.setScissor(0, scissors, vkDynLoader);
}

void VkRoot::deferDestroyFramebuffer(vk::Framebuffer framebuffer)
{
	if (!framebuffer || !buffering_mechanism::isInitialized())
	{
		return;
	}
	// Vulkan: do not destroy framebuffers (or other objects referenced by recorded
	// commands) until the command buffer has been ended and the GPU is done.
	buffering_mechanism::get_current_resources().fbo_to_delete.emplace_back(framebuffer);
}

void VkRoot::flushDeferredFramebufferDeletes()
{
	if (!dev || !buffering_mechanism::isInitialized())
	{
		return;
	}
	for (auto& frameResources : buffering_mechanism::perFrameResources)
	{
		for (auto fbo : frameResources->fbo_to_delete)
		{
			dev.destroyFramebuffer(fbo, nullptr, vkDynLoader);
		}
		frameResources->fbo_to_delete.clear();
	}
}

void VkRoot::clearFramebufferCache()
{
	_framebufferCache.clear([this](uint64_t framebufferHandle) {
		deferDestroyFramebuffer(vk::Framebuffer(gfx_api::vk::decodeHandle<VkFramebuffer>(framebufferHandle)));
	});
}

void VkRoot::destroyDynamicRenderPasses()
{
	bumpRenderGraphEpoch();
	invalidateWarmEntries();
	clearFramebufferCache();

	if (!dev)
	{
		_renderPassLayoutCache.clear();
		return;
	}

	for (size_t i = 0; i < renderPasses.size(); ++i)
	{
		if (renderPasses[i].rp)
		{
			dev.destroyRenderPass(renderPasses[i].rp, nullptr, vkDynLoader);
			renderPasses[i].rp = vk::RenderPass();
		}
	}
	renderPasses.clear();
	destroyRenderPassIndexedPSOs(0);
	_renderPassLayoutCache.clear();
}

optional<std::pair<uint32_t, uint32_t>> VkRoot::getRenderTargetDimensions(gfx_api::abstract_texture* texture)
{
	if (texture == nullptr)
	{
		return nullopt;
	}
	if (auto* renderedImage = dynamic_cast<VkRenderedImage*>(texture))
	{
		if (renderedImage->width > 0 && renderedImage->height > 0)
		{
			return std::make_pair(renderedImage->width, renderedImage->height);
		}
	}
	if (auto* depthImage = dynamic_cast<VkDepthMapImage*>(texture))
	{
		if (depthImage->mapSize > 0)
		{
			return std::make_pair(depthImage->mapSize, depthImage->mapSize);
		}
	}
	if (auto* attachmentImage = dynamic_cast<VkAttachmentImage*>(texture))
	{
		if (attachmentImage->width > 0 && attachmentImage->height > 0)
		{
			return std::make_pair(attachmentImage->width, attachmentImage->height);
		}
	}
	if (dynamic_cast<VkSwapchainColorSurface*>(texture) != nullptr
		|| dynamic_cast<VkSwapchainDepthSurface*>(texture) != nullptr)
	{
		if (swapchainSize.width > 0 && swapchainSize.height > 0)
		{
			return std::make_pair(swapchainSize.width, swapchainSize.height);
		}
	}
	if (texture == getPipelineSurface(gfx_api::PipelineSurfaceId::SceneColor)
		&& swapchainSize.width > 0 && swapchainSize.height > 0)
	{
		return std::make_pair(swapchainSize.width, swapchainSize.height);
	}
	return nullopt;
}

bool VkRoot::recreateSwapchain(const vk::Result& reason)
{
	try {
		createNewSwapchainAndSwapchainSpecificStuff(reason);

		if (queuedSwapModeChange.has_value())
		{
			if (queuedSwapModeChange.value().completionHandler)
			{
				queuedSwapModeChange.value().completionHandler();
			}
			queuedSwapModeChange.reset();
		}
		return true;
	}
	catch (const vk::SystemError& e)
	{
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug((resultErr == vk::Result::eSuboptimalKHR) ? LOG_3D : LOG_INFO, "createNewSwapchainAndSwapchainSpecificStuff failed: %s", vk::to_string(resultErr).c_str());
		if (resultErr == vk::Result::eSuboptimalKHR)
		{
			// wait for a future go-around, and hopefully it can be recreated (skip drawing in the interim)
			swapchainSize.width = 1;
			swapchainSize.height = 1;
		}
		else
		{
			queuedSwapModeChange.reset();
			handleUnrecoverableError(resultErr);
		}
	}
	return false;
}

gfx_api::vk::TransferRecorder VkRoot::transferRecorder() const
{
	return gfx_api::vk::TransferRecorder(
		const_cast<perFrameResources_t&>(buffering_mechanism::get_current_resources()),
		gfx_api::vk::TransferRecordingContext{ vkDynLoader });
}

// MARK: perFrameResources_t screen-frame commit

void perFrameResources_t::flushMappedAllocators()
{
	uniformBufferAllocator.flushAutomappedMemory();
	uniformBufferAllocator.unmapAutomappedMemory();
	streamedVertexBufferAllocator.flushAutomappedMemory();
	streamedVertexBufferAllocator.unmapAutomappedMemory();

	// Stays mapped until the ring slot is cleaned, so it is flushed but *not* unmapped here
	lightDataBufferAllocator.flushAutomappedMemory();
}

void perFrameResources_t::ensureTransferRecordingBegun(const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	if (copyCmdBufferBegun)
	{
		return;
	}

	if (copyCmdBufferSubmittedSincePoolReset)
	{
		const auto fences = std::array<vk::Fence, 1>{ previousSubmission };
		auto waitResult = dev.waitForFences(fences, VK_TRUE, UINT64_MAX, vkDynLoader);
		if (waitResult == vk::Result::eTimeout)
		{
			debug(LOG_ERROR, "ensureTransferRecordingBegun: waitForFences resulted in vk::Result::eTimeout");
			handleUnrecoverableError(vk::Result::eTimeout);
		}
		cmdCopy.reset(vk::CommandBufferResetFlagBits::eReleaseResources, vkDynLoader);
		// Reset last (see buffering_mechanism::swap)
		dev.resetFences(fences, vkDynLoader);
		copyCmdBufferSubmittedSincePoolReset = false;
	}

	cmdCopy.begin(
		vk::CommandBufferBeginInfo().setFlags(vk::CommandBufferUsageFlagBits::eOneTimeSubmit),
		vkDynLoader);
	copyCmdBufferBegun = true;
	if (debugLabelsEnabled)
	{
		cmdCopy.insertDebugUtilsLabelEXT(vk::DebugUtilsLabelEXT().setPLabelName("Uploads"), vkDynLoader);
	}
}

void perFrameResources_t::sealTransferStream(const WZ_vk::DispatchLoaderDynamic& vkDynLoader)
{
	const auto memoryBarriers = std::array<vk::MemoryBarrier, 1> {
		vk::MemoryBarrier()
			.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
			.setDstAccessMask(vk::AccessFlagBits::eIndexRead | vk::AccessFlagBits::eVertexAttributeRead | vk::AccessFlagBits::eUniformRead)
	};

	copyCmdBuffer().pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
		vk::PipelineStageFlagBits::eDrawIndirect | vk::PipelineStageFlagBits::eVertexInput | vk::PipelineStageFlagBits::eVertexShader,
		vk::DependencyFlagBits(), memoryBarriers, nullptr, nullptr, vkDynLoader);

	copyCmdBuffer().end(vkDynLoader);
	copyCmdBufferBegun = false;
}

void perFrameResources_t::submitCommandBuffers(const FrameQueueSubmitParams& submit, ScreenFramePipelineState& state)
{
	const auto executableCmdBuffer = std::array<vk::CommandBuffer, 2>{
		copyCmdBuffer(),
		drawCmdBuffer(),
	};
	const vk::PipelineStageFlags waitStage = vk::PipelineStageFlagBits::eColorAttachmentOutput;

	auto submitInfo = vk::SubmitInfo()
		.setCommandBufferCount(state.submitDrawBuffer ? static_cast<uint32_t>(executableCmdBuffer.size()) : 1)
		.setPCommandBuffers(executableCmdBuffer.data());

	if (state.submitDrawBuffer)
	{
		ASSERT(submit.renderFinishedSemaphore != nullptr, "submitDrawBuffer requires renderFinishedSemaphore");
		submitInfo
			.setWaitSemaphoreCount(1)
			.setPWaitSemaphores(&imageAcquireSemaphore)
			.setPWaitDstStageMask(&waitStage)
			.setSignalSemaphoreCount(1)
			.setPSignalSemaphores(submit.renderFinishedSemaphore);
	}

	try {
		submit.graphicsQueue.submit(submitInfo, previousSubmission, submit.vkDynLoader);
		state.submittedQueueWork = true;
		copyCmdBufferSubmittedSincePoolReset = true;
		transferWorkRecorded = false;
		if (state.submitDrawBuffer)
		{
			swapchainImageAcquired = false;
		}
	}
	catch (const vk::OutOfHostMemoryError& e)
	{
		debug(LOG_ERROR, "vk::Queue::submit: OutOfHostMemoryError: %s", e.what());
		handleUnrecoverableError(vk::Result::eErrorOutOfHostMemory);
	}
	catch (const vk::OutOfDeviceMemoryError& e)
	{
		debug(LOG_ERROR, "vk::Queue::submit: OutOfDeviceMemoryError: %s", e.what());
		handleUnrecoverableError(vk::Result::eErrorOutOfDeviceMemory);
	}
	catch (const vk::DeviceLostError& e)
	{
		debug(LOG_ERROR, "vk::Queue::submit: DeviceLostError: %s", e.what());
		handleUnrecoverableError(vk::Result::eErrorDeviceLost);
	}
	catch (const vk::SystemError& e)
	{
		auto resultErr = static_cast<vk::Result>(e.code().value());
		debug(LOG_FATAL, "vk::Queue::submit: %s: %s", vk::to_string(resultErr).c_str(), e.what());
		handleUnrecoverableError(resultErr);
	}
}

void VkRoot::sealAndSubmitTransferGraphics(ScreenFramePipelineState& state)
{
	auto& frameResources = buffering_mechanism::get_current_resources();
	state.hadDrawCmdBufferRecording = frameResources.drawCmdBufferBegun;

	sealActivePassForFrameFinish();
	sealDrawCommandBufferForPresent();
	frameHasDrawCommands = false;

	state.hasCopyWork = frameResources.transferWorkRecorded;
	state.submitDrawBuffer = !state.mustSkipDrawing && state.hadDrawCmdBufferRecording && frameResources.swapchainImageAcquired;
	state.shouldPresent = state.submitDrawBuffer;

	if (frameResources.transferWorkRecorded || state.submitDrawBuffer)
	{
		frameResources.sealTransferStream(vkDynLoader);

		const bool drawSkippedButRecorded = state.hadDrawCmdBufferRecording && !state.submitDrawBuffer;
		const bool ringSlotWillAdvance = state.submitDrawBuffer
			|| (state.hasCopyWork && !drawSkippedButRecorded
				&& !state.mustSkipDrawing && !state.swapchainRecreatePending);
		if (ringSlotWillAdvance)
		{
			frameResources.flushMappedAllocators();
		}

		FrameQueueSubmitParams submitParams{
			graphicsQueue,
			vkDynLoader,
			state.submitDrawBuffer
				? &buffering_mechanism::get_swapchain_resources(currentSwapchainIndex).renderFinishedSemaphore
				: nullptr,
		};
		frameResources.submitCommandBuffers(submitParams, state);

		if (state.submitDrawBuffer && perfSample.queriesReset && perfSample.frameNum == frameNum)
		{
			perfSample.submitted = true;
		}

		if (state.submitDrawBuffer)
		{
			_screenshotReadback.markCurrentCaptureSubmitted(
				static_cast<uint32_t>(buffering_mechanism::get_current_frame_num()));
		}
		else
		{
			_screenshotReadback.cancelPendingSubmit();
		}
	}
	else
	{
		_screenshotReadback.cancelPendingSubmit();
	}
}

void VkRoot::sealActivePassForFrameFinish()
{
	if (!hasActivePass)
	{
		return;
	}

	auto& frameResources = buffering_mechanism::get_current_resources();
	if (isComputePassActive())
	{
		if (frameResources.drawCmdBufferBegun)
		{
			perfSamplePassEnd(frameResources.drawCmdBuffer());
			frameResources.endDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::Pass);
		}
		setComputePassActive(false);
		_activePassDesc = nullptr;
		currentComputePSO = nullptr;
		hasActivePass = false;
		return;
	}
	frameResources.drawCmdBuffer().endRenderPass(vkDynLoader);
	perfSamplePassEnd(frameResources.drawCmdBuffer());
	gpuPassTimingEnd(frameResources.drawCmdBuffer());
	frameResources.endDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::Pass);
	_activeDynamicFramebuffer = vk::Framebuffer();
	if (_activePassTargetsSwapchain)
	{
		_frameLayoutTracker.noteSwapchainWrite();
		if (auto* swapchainColor = getPipelineSurface(gfx_api::PipelineSurfaceId::SwapchainColor))
		{
			setImageLayout(swapchainColor, vk::ImageLayout::eColorAttachmentOptimal);
		}
	}
	hasActivePass = false;
	_activePassTargetsSwapchain = false;
}

void VkRoot::sealDrawCommandBufferForPresent()
{
	auto& frameResources = buffering_mechanism::get_current_resources();
	if (!frameResources.drawCmdBufferBegun)
	{
		_screenshotReadback.cancelAwaitingRecord();
		return;
	}

	vk::CommandBuffer drawCmdBuffer = frameResources.drawCmdBuffer();
	auto* swapchainColor = getPipelineSurface(gfx_api::PipelineSurfaceId::SwapchainColor);

	frameResources.endAllDrawCmdDebugLabels();

	writeGpuTimingEndIfOpen(drawCmdBuffer);
	gpuPassTimingFinishFrame();

	if (_screenshotReadback.hasAwaitingRecord() && swapchainColor
		&& _frameLayoutTracker.swapchainTouchedThisFrame())
	{
		ASSERT(currentSwapchainIndex < swapchainImages.size(),
		       "Swapchain image index out of range for screenshot");
		const vk::Image swapchainImage = swapchainImages[currentSwapchainIndex];
		_screenshotReadback.recordCopy(*this, drawCmdBuffer, swapchainColor, swapchainImage);
	}
	else if (swapchainColor && _frameLayoutTracker.swapchainTouchedThisFrame())
	{
		_frameLayoutTracker.transitionSwapchainToPresent(*this, drawCmdBuffer, swapchainColor);
	}

	drawCmdBuffer.end(vkDynLoader);
	frameResources.drawCmdBufferBegun = false;
}

void VkRoot::beginScreenFrame()
{
	ASSERT(!_screenFrameOpen, "beginScreenFrame without prior finishScreenFrame");
	_screenFrameOpen = true;

	auto& frameResources = buffering_mechanism::get_current_resources();
	frameHasDrawCommands = false;
	ASSERT(!hasActivePass, "Active pass at screen frame open");

	// The per frame uniform allocator has rotated, so every reference handed out last frame is stale
	frameUniforms.clear();
	lightDataBuffers = {};
	advanceFrameUniformGeneration();

	frameResources.ensureTransferRecordingBegun(vkDynLoader);
	_framebufferCache.releaseAll();

	gpuTimingFrameOpen = false;
	if (_gpuFrameTimingEnabled)
	{
		pollGpuFrameTimings();
	}
	gpuPassTimingFrameOpen = false;
	gpuPassTimingFrameSkipped = false;
	if (_gpuPassTimingEnabled)
	{
		pollGpuPassTimings();
	}
}

void VkRoot::reconcileSwapchainAtFrameOpen()
{
	_screenFrameCoordinator.reconcileSwapchainAtFrameOpen();
}

void VkRoot::acquireSwapchainForFrameDraw()
{
	_screenFrameCoordinator.acquireSwapchainForFrameDraw();
}

bool VkRoot::canRecordSwapchainDraws() const
{
	return _screenFrameCoordinator.canRecordSwapchainDraws();
}

void VkRoot::finishScreenFrame()
{
	_screenFrameCoordinator.finishFrame();
}

bool VkRoot::buildPassLayoutKey(gfx_api::vk::PassLayoutKey& out, const gfx_api::RenderPassDesc& pass,
	const gfx_api::CompiledPass* compiledPass)
{
	gfx_api::vk::LayoutKeyBuildContext ctx;
	ctx.compiledPass = compiledPass;
	ctx.runtimeLayoutSource = this;
	return gfx_api::vk::buildPassLayoutKey(out, pass, ctx, *this);
}

void VkRoot::buildFramebufferKey(gfx_api::FramebufferResourceKey& out, size_t renderPassId, uint32_t passWidth,
	uint32_t passHeight, const std::vector<vk::ImageView>& fboAttachments)
{
	out.renderPassId = renderPassId;
	out.width = passWidth;
	out.height = passHeight;
	out.attachmentViewHandles.clear();
	out.attachmentViewHandles.reserve(fboAttachments.size());
	for (const vk::ImageView& attachmentView : fboAttachments)
	{
		const VkImageView imageViewHandle = attachmentView;
		out.attachmentViewHandles.push_back(gfx_api::vk::encodeHandle<VkImageView>(imageViewHandle));
	}
}

void VkRoot::warmCompiledRenderGraph(std::vector<gfx_api::RenderPassDesc>& passes,
	gfx_api::PassGraphCompileResult& compileResult)
{
	const uint64_t epoch = getRenderGraphEpoch();
	std::vector<gfx_api::CompiledPass>& compiledPasses = compileResult.passes;

	resizeWarmEntries(compiledPasses.size());
	invalidateWarmEntries();

	for (gfx_api::CompiledPass& compiledPass : compiledPasses)
	{
		if (compiledPass.skipped || compiledPass.desc.kind == gfx_api::PassKind::Compute)
		{
			continue;
		}

		ASSERT_OR_RETURN(, compiledPass.graphIndex < passes.size(),
			"warmCompiledRenderGraph: graphIndex out of range (%zu >= %zu)",
			compiledPass.graphIndex, passes.size());

		gfx_api::RenderPassDesc& passDesc = passes[compiledPass.graphIndex];

		ASSERT_OR_RETURN(, buildPassLayoutKey(_passLayoutScratch, passDesc, &compiledPass),
			"Failed to build pass layout key for warm-up");
		gfx_api::vk::VulkanWarmEntry& warm = warmEntry(compiledPass.graphIndex);
		warm.renderPassLayoutId = getOrCreatePassRenderPassId(_passLayoutScratch);
		warm.warmEpoch = epoch;
	}
}

bool VkRoot::beginPipelinePrewarm(const gfx_api::RenderPassDesc& pass, const gfx_api::CompiledPass& compiledPass)
{
	ASSERT_OR_RETURN(false, !hasActivePass && !renderGraphExecuting() && !prewarmingPipelines,
		"beginPipelinePrewarm: only between frames' recording");
	// (the layout the graph's own frames will find for this pass: compiled the same way)
	if (!buildPassLayoutKey(_passLayoutScratch, pass, &compiledPass))
	{
		return false;
	}
	currentRenderPassId = getOrCreatePassRenderPassId(_passLayoutScratch);
	prewarmingPipelines = true;
	return true;
}

void VkRoot::prewarmPipeline(gfx_api::pipeline_state_object* pso)
{
	ASSERT_OR_RETURN(, prewarmingPipelines, "prewarmPipeline: outside beginPipelinePrewarm / endPipelinePrewarm");
	VkPSOId* psoId = static_cast<VkPSOId*>(pso);
	ASSERT_OR_RETURN(, psoId != nullptr && psoId->psoID < createdPipelines.size(), "prewarmPipeline: unknown pipeline");
	auto& pipelineInfo = createdPipelines[psoId->psoID];
	if (pipelineInfo.renderPassPSO.size() <= currentRenderPassId)
	{
		pipelineInfo.renderPassPSO.resize(currentRenderPassId + 1, nullptr);
	}
	if (pipelineInfo.renderPassPSO[currentRenderPassId] != nullptr)
	{
		return; // (built for this render pass already: as it was first created, or in an earlier frame)
	}
	auto& renderPass = renderPasses[currentRenderPassId];
	try
	{
		pipelineInfo.renderPassPSO[currentRenderPassId] = new VkPSO(dev, physDeviceProps.limits, pipelineInfo.createInfo, renderPass.rp, renderPass.rp_compat_info, renderPass.msaaSamples, vkDynLoader, *this);
	}
	catch (const std::exception& e)
	{
		// (not fatal here: its first bind builds it again, and reports)
		debug(LOG_ERROR, "Failed to prewarm a pipeline: %s", e.what());
	}
}

void VkRoot::endPipelinePrewarm()
{
	prewarmingPipelines = false;
	currentRenderPassId = INVALID_RENDER_PASS_ID;
}

void VkRoot::resizeWarmEntries(size_t passCount)
{
	_warmEntries.resize(passCount);
}

void VkRoot::invalidateWarmEntries()
{
	for (gfx_api::vk::VulkanWarmEntry& entry : _warmEntries)
	{
		entry.renderPassLayoutId = gfx_api::vk::VulkanWarmEntry::INVALID_LAYOUT_ID;
		entry.warmEpoch = 0;
	}
}

gfx_api::vk::VulkanWarmEntry& VkRoot::warmEntry(size_t graphIndex)
{
	ASSERT_OR_RETURN(gfx_api::vk::VulkanWarmEntry::invalid(), graphIndex < _warmEntries.size(),
		"Warm entry graphIndex out of range");
	return _warmEntries[graphIndex];
}

const gfx_api::vk::VulkanWarmEntry& VkRoot::warmEntry(size_t graphIndex) const
{
	ASSERT_OR_RETURN(gfx_api::vk::VulkanWarmEntry::invalid(), graphIndex < _warmEntries.size(),
		"Warm entry graphIndex out of range");
	return _warmEntries[graphIndex];
}

void VkRoot::beginPass(const gfx_api::RenderPassDesc& pass, const gfx_api::CompiledPass* compiledPass)
{
	ASSERT_OR_RETURN(, !hasActivePass, "beginPass called while another pass is active");
	if (pass.kind == gfx_api::PassKind::Compute)
	{
		ASSERT_OR_RETURN(, pass.colorAttachments.empty() && !pass.depthAttachment.has_value() && !pass.resolveAttachment.has_value(),
			"Compute pass cannot have graphics attachments");
		setComputePassActive(true);
		_activePassDesc = &pass;
		hasActivePass = true;
		auto& frameResources = buffering_mechanism::get_current_resources();
		frameResources.ensureDrawCmdBufferBegun();
		frameHasDrawCommands = true;
		vk::CommandBuffer drawCmdBuffer = frameResources.drawCmdBuffer();
		writeGpuTimingBeginIfNeeded(drawCmdBuffer);
		frameResources.beginDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::Pass,
			(!pass.debugName.empty()) ? pass.debugName.c_str() : "Compute pass");
		perfSamplePassBegin(drawCmdBuffer, pass.debugName);
		return;
	}
	setComputePassActive(false);
	_activePassDesc = &pass;
	ASSERT_OR_RETURN(, pass.viewportSize.has_value(), "Pass requires resolved viewportSize");
	ASSERT_OR_RETURN(, !pass.colorAttachments.empty()
		|| (pass.depthAttachment.has_value() && pass.depthAttachment->texture != nullptr),
		"Pass requires at least one color or depth attachment");

	hasActivePass = true;
	_activePassTargetsSwapchain = gfx_api::passTargetsSwapchainColor(pass);

	const uint32_t passWidth = pass.viewportSize->first;
	const uint32_t passHeight = pass.viewportSize->second;
	_activePassExtent = vk::Extent2D(passWidth, passHeight);

	size_t renderPassId = INVALID_RENDER_PASS_ID;
	if (compiledPass != nullptr)
	{
		const gfx_api::vk::VulkanWarmEntry& warm = warmEntry(compiledPass->graphIndex);
		if (warm.renderPassLayoutId != gfx_api::vk::VulkanWarmEntry::INVALID_LAYOUT_ID
			&& warm.warmEpoch == getRenderGraphEpoch())
		{
			renderPassId = warm.renderPassLayoutId;
		}
	}
	if (renderPassId == INVALID_RENDER_PASS_ID)
	{
		ASSERT_OR_RETURN(, buildPassLayoutKey(_passLayoutScratch, pass, compiledPass),
			"Failed to build pass layout key");
		renderPassId = getOrCreatePassRenderPassId(_passLayoutScratch);
	}

	buffering_mechanism::get_current_resources().ensureDrawCmdBufferBegun();
	frameHasDrawCommands = true;

	vk::CommandBuffer drawCmdBuffer = buffering_mechanism::get_current_resources().drawCmdBuffer();

	writeGpuTimingBeginIfNeeded(drawCmdBuffer);

	// Named after the execution batch's first graph pass (the others appear as markers inside it)
	buffering_mechanism::get_current_resources().beginDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::Pass,
		(!pass.debugName.empty()) ? pass.debugName.c_str() : "Render pass");
	perfSamplePassBegin(drawCmdBuffer, pass.debugName);
	gpuPassTimingBegin(drawCmdBuffer);

	_fboAttachmentsScratch.clear();
	const size_t resolveAttachmentCount = pass.resolveAttachment.has_value() ? 1 : 0;
	_fboAttachmentsScratch.reserve(pass.colorAttachments.size()
		+ (pass.depthAttachment.has_value() ? 1 : 0)
		+ resolveAttachmentCount);
	for (const auto& colorAttachment : pass.colorAttachments)
	{
		_fboAttachmentsScratch.push_back(getAttachmentImageView(colorAttachment));
	}
	if (pass.depthAttachment.has_value() && pass.depthAttachment->texture != nullptr)
	{
		_fboAttachmentsScratch.push_back(getAttachmentImageView(pass.depthAttachment.value()));
	}
	if (pass.resolveAttachment.has_value() && pass.resolveAttachment->texture != nullptr)
	{
		_fboAttachmentsScratch.push_back(getAttachmentImageView(pass.resolveAttachment.value()));
	}

	buildFramebufferKey(_framebufferKeyScratch, renderPassId, passWidth, passHeight, _fboAttachmentsScratch);

	const vk::RenderPass renderPass = renderPasses[renderPassId].rp;
	const uint64_t cachedFramebufferHandle = _framebufferCache.acquire(_framebufferKeyScratch, [&]() -> uint64_t {
		const vk::Framebuffer framebuffer = dev.createFramebuffer(
			vk::FramebufferCreateInfo()
				.setAttachmentCount(static_cast<uint32_t>(_fboAttachmentsScratch.size()))
				.setPAttachments(_fboAttachmentsScratch.data())
				.setWidth(passWidth)
				.setHeight(passHeight)
				.setLayers(1)
				.setRenderPass(renderPass),
			nullptr, vkDynLoader);
		const VkFramebuffer framebufferHandle = framebuffer;
		return gfx_api::vk::encodeHandle<VkFramebuffer>(framebufferHandle);
	});
	_activeDynamicFramebuffer = vk::Framebuffer(gfx_api::vk::decodeHandle<VkFramebuffer>(cachedFramebufferHandle));

	_clearValuesScratch.clear();
	_clearValuesScratch.reserve(pass.colorAttachments.size() + 1);
	for (const auto& colorAttachment : pass.colorAttachments)
	{
		const auto& c = colorAttachment.clearValue.color;
		_clearValuesScratch.push_back(vk::ClearColorValue(std::array<float, 4> {c[0], c[1], c[2], c[3]}));
	}
	if (pass.depthAttachment.has_value() && pass.depthAttachment->texture != nullptr)
	{
		_clearValuesScratch.push_back(vk::ClearDepthStencilValue(
			pass.depthAttachment->clearValue.depth,
			pass.depthAttachment->clearValue.stencil));
	}

	drawCmdBuffer.beginRenderPass(
		vk::RenderPassBeginInfo()
			.setFramebuffer(_activeDynamicFramebuffer)
			.setClearValueCount(static_cast<uint32_t>(_clearValuesScratch.size()))
			.setPClearValues(_clearValuesScratch.data())
			.setRenderPass(renderPasses[renderPassId].rp)
			.setRenderArea(vk::Rect2D(vk::Offset2D(), vk::Extent2D(passWidth, passHeight))),
		vk::SubpassContents::eInline,
		vkDynLoader);

	applyViewport(drawCmdBuffer, passWidth, passHeight,
		_activePassTargetsSwapchain ? _viewportMinDepth : 0.f,
		_activePassTargetsSwapchain ? _viewportMaxDepth : 1.f);

	currentRenderPassId = renderPassId;
	currentPSO = nullptr;
}

void VkRoot::endPass(const gfx_api::CompiledPass* compiledPass)
{
	ASSERT_OR_RETURN(, hasActivePass, "endPass called without an active pass");
	if (isComputePassActive())
	{
		auto& frameResources = buffering_mechanism::get_current_resources();
		if (frameResources.drawCmdBufferBegun)
		{
			perfSamplePassEnd(frameResources.drawCmdBuffer());
			frameResources.endDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::Pass);
			// Attachment writes get no pre-pass barrier, and the render passes' incoming dependencies don't cover compute.
			if (_activePassDesc != nullptr && !_activePassDesc->sampledInputs.empty())
			{
				frameResources.drawCmdBuffer().pipelineBarrier(vk::PipelineStageFlagBits::eComputeShader,
					vk::PipelineStageFlagBits::eEarlyFragmentTests | vk::PipelineStageFlagBits::eLateFragmentTests
						| vk::PipelineStageFlagBits::eColorAttachmentOutput,
					vk::DependencyFlags(), nullptr, nullptr, nullptr, vkDynLoader);
			}
		}
		if (compiledPass != nullptr)
		{
			applyCompiledPostPassLayouts(*compiledPass);
		}
		setComputePassActive(false);
		_activePassDesc = nullptr;
		hasActivePass = false;
		currentComputePSO = nullptr;
		return;
	}

	buffering_mechanism::get_current_resources().drawCmdBuffer().endRenderPass(vkDynLoader);
	perfSamplePassEnd(buffering_mechanism::get_current_resources().drawCmdBuffer());
	gpuPassTimingEnd(buffering_mechanism::get_current_resources().drawCmdBuffer());
	buffering_mechanism::get_current_resources().endDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::Pass);
	_activeDynamicFramebuffer = vk::Framebuffer();
	if (_activePassTargetsSwapchain)
	{
		_frameLayoutTracker.noteSwapchainWrite();
	}
	if (compiledPass != nullptr)
	{
		applyCompiledPostPassLayouts(*compiledPass);
	}
	if (_activePassTargetsSwapchain)
	{
		if (auto* swapchainColor = getPipelineSurface(gfx_api::PipelineSurfaceId::SwapchainColor))
		{
			// Render passes leave the swapchain in ColorAttachmentOptimal; mirror finishScreenFrame force-end
			// so present transition never no-ops with a stale PresentSrcKHR tracker entry.
			setImageLayout(swapchainColor, vk::ImageLayout::eColorAttachmentOptimal);
#if defined(DEBUG)
			if (compiledPass != nullptr)
			{
				const vk::ImageLayout trackedLayout = _frameLayoutTracker.get(swapchainColor);
				ASSERT(trackedLayout == vk::ImageLayout::eColorAttachmentOptimal,
					"Swapchain tracker not ColorAttachmentOptimal after graph pass end");
			}
#endif
		}
	}
	currentRenderPassId = INVALID_RENDER_PASS_ID;
	currentPSO = nullptr;
	hasActivePass = false;
	_activePassDesc = nullptr;
	_activePassTargetsSwapchain = false;
}

size_t VkRoot::numDepthPasses()
{
	return depthPassCount;
}

bool VkRoot::setDepthPassProperties(size_t _numDepthPasses, size_t _depthBufferResolution)
{
	const size_t clampedDepthPasses = std::min<size_t>(_numDepthPasses, WZ_MAX_SHADOW_CASCADES);
	const uint32_t clampedDepthMapSize = static_cast<uint32_t>(_depthBufferResolution);
	if (depthPassCount == clampedDepthPasses
		&& depthMapSize == clampedDepthMapSize)
	{
		// nothing to do
		return true;
	}

	const size_t previousDepthPassCount = depthPassCount;
	const uint32_t previousDepthMapSize = depthMapSize;
	depthPassCount = clampedDepthPasses;
	depthMapSize = clampedDepthMapSize;

	invalidateWarmEntries();
	if (!syncPipelineSurfaces())
	{
		depthPassCount = previousDepthPassCount;
		depthMapSize = previousDepthMapSize;
		invalidateWarmEntries();
		if (!syncPipelineSurfaces())
		{
			debug(LOG_ERROR, "Failed to restore previous depth pass surfaces after sync failure");
		}
		return false;
	}

	return true;
}

bool VkRoot::initGpuTimestampSupport()
{
	ASSERT_OR_RETURN(false, physicalDevice, "No physical device");
	ASSERT_OR_RETURN(false, queueFamilyIndices.graphicsFamily.has_value(), "No graphics queue family");
	const auto queueFamilies = physicalDevice.getQueueFamilyProperties(vkDynLoader);
	const uint32_t graphicsFamily = queueFamilyIndices.graphicsFamily.value();
	if (graphicsFamily >= queueFamilies.size())
	{
		return false;
	}
	const uint32_t timestampValidBits = queueFamilies[graphicsFamily].timestampValidBits;
	gpuTimestampPeriod = physDeviceProps.limits.timestampPeriod;
	if (timestampValidBits == 0 || !(gpuTimestampPeriod > 0.f))
	{
		return false;
	}
	gpuTimestampMask = (timestampValidBits >= 64) ? ~uint64_t(0) : ((uint64_t(1) << timestampValidBits) - 1);
	return true;
}

bool VkRoot::supportsGpuFrameTiming() const
{
	return hasGpuTimestampSupport;
}

bool VkRoot::setGpuFrameTimingEnabled(bool enabled)
{
	if (!hasGpuTimestampSupport || !dev)
	{
		_gpuFrameTimingEnabled = false;
		return !enabled;
	}
	if (enabled == _gpuFrameTimingEnabled)
	{
		return true;
	}
	if (enabled && !gpuTimingQueryPool)
	{
		try {
			gpuTimingQueryPool = dev.createQueryPool(
				vk::QueryPoolCreateInfo()
					.setQueryType(vk::QueryType::eTimestamp)
					.setQueryCount(static_cast<uint32_t>(2 * GPU_TIMING_SLOTS))
				, nullptr, vkDynLoader);
		}
		catch (const vk::SystemError& e)
		{
			debug(LOG_ERROR, "Failed to create timestamp query pool: %s", e.what());
			return false;
		}
	}
	// the pool is kept until shutdown when disabling, since in flight
	// command buffers may still reference it
	_gpuFrameTimingEnabled = enabled;
	return true;
}

void VkRoot::destroyGpuTimingQueryPool()
{
	if (gpuTimingQueryPool && dev)
	{
		dev.destroyQueryPool(gpuTimingQueryPool, nullptr, vkDynLoader);
		gpuTimingQueryPool = vk::QueryPool();
	}
	for (auto& slot : gpuTimingSlots)
	{
		slot = GpuTimingSlot();
	}
	gpuTimingWriteIdx = 0;
	gpuTimingReadIdx = 0;
	gpuTimingFrameOpen = false;
	_gpuFrameTimingEnabled = false;
}

// MARK: GPU pass timing (setGpuPassTimingEnabled)
//
// Every frame: a timestamp at the start and end of each render pass (execution batch), read back a few frames
// later without waiting. The slot's queries are reset in the copy stream, which is submitted ahead of the frame's
// draw command buffer (as for the performance sample).

bool VkRoot::setGpuPassTimingEnabled(bool enabled)
{
	if (!hasGpuTimestampSupport || !dev)
	{
		_gpuPassTimingEnabled = false;
		return !enabled;
	}
	if (enabled == _gpuPassTimingEnabled)
	{
		return true;
	}
	if (enabled && !gpuPassTimingQueryPool)
	{
		try {
			gpuPassTimingQueryPool = dev.createQueryPool(
				vk::QueryPoolCreateInfo()
					.setQueryType(vk::QueryType::eTimestamp)
					.setQueryCount(static_cast<uint32_t>(2 * GPU_PASS_TIMING_MAX_PASSES * GPU_PASS_TIMING_SLOTS))
				, nullptr, vkDynLoader);
		}
		catch (const vk::SystemError& e)
		{
			debug(LOG_ERROR, "Failed to create the pass timing query pool: %s", e.what());
			return false;
		}
	}
	if (!enabled)
	{
		// (the pool is kept until shutdown: in flight command buffers may still reference it)
		for (auto& slot : gpuPassTimingSlots)
		{
			slot = GpuPassTimingSlot();
		}
		gpuPassTimingWriteIdx = 0;
		gpuPassTimingReadIdx = 0;
		gpuPassTimingFrameOpen = false;
		_lastGpuPassTimings = nullopt;
	}
	_gpuPassTimingEnabled = enabled;
	return true;
}

void VkRoot::destroyGpuPassTimingQueryPool()
{
	if (gpuPassTimingQueryPool && dev)
	{
		dev.destroyQueryPool(gpuPassTimingQueryPool, nullptr, vkDynLoader);
	}
	gpuPassTimingQueryPool = vk::QueryPool();
	for (auto& slot : gpuPassTimingSlots)
	{
		slot = GpuPassTimingSlot();
	}
	gpuPassTimingWriteIdx = 0;
	gpuPassTimingReadIdx = 0;
	gpuPassTimingFrameOpen = false;
	_gpuPassTimingEnabled = false;
}

void VkRoot::gpuPassTimingBegin(vk::CommandBuffer cmdBuffer)
{
	if (!_gpuPassTimingEnabled || !gpuPassTimingQueryPool || gpuPassTimingFrameSkipped || !_screenFrameOpen)
	{
		return;
	}
	auto& slot = gpuPassTimingSlots[gpuPassTimingWriteIdx];
	const uint32_t first = static_cast<uint32_t>(2 * GPU_PASS_TIMING_MAX_PASSES * gpuPassTimingWriteIdx);
	if (!gpuPassTimingFrameOpen)
	{
		if (slot.inFlight)
		{
			gpuPassTimingFrameSkipped = true; // the ring is full
			return;
		}
		transferRecorder().cmd().resetQueryPool(gpuPassTimingQueryPool, first, static_cast<uint32_t>(2 * GPU_PASS_TIMING_MAX_PASSES), vkDynLoader);
		slot.names.clear();
		slot.frameNum = frameNum;
		gpuPassTimingFrameOpen = true;
	}
	slot.passOpen = false;
	if (slot.names.size() >= GPU_PASS_TIMING_MAX_PASSES)
	{
		return;
	}
	cmdBuffer.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, gpuPassTimingQueryPool,
		first + static_cast<uint32_t>(2 * slot.names.size()), vkDynLoader);
	slot.names.push_back(_gpuPassTimingBatchName.empty() ? std::string("(unnamed pass)") : _gpuPassTimingBatchName);
	slot.passOpen = true;
}

void VkRoot::gpuPassTimingEnd(vk::CommandBuffer cmdBuffer)
{
	if (!gpuPassTimingFrameOpen)
	{
		return;
	}
	auto& slot = gpuPassTimingSlots[gpuPassTimingWriteIdx];
	if (!slot.passOpen)
	{
		return;
	}
	const uint32_t first = static_cast<uint32_t>(2 * GPU_PASS_TIMING_MAX_PASSES * gpuPassTimingWriteIdx);
	cmdBuffer.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, gpuPassTimingQueryPool,
		first + static_cast<uint32_t>(2 * slot.names.size() - 1), vkDynLoader);
	slot.passOpen = false;
}

void VkRoot::gpuPassTimingFinishFrame()
{
	if (!gpuPassTimingFrameOpen)
	{
		return;
	}
	auto& slot = gpuPassTimingSlots[gpuPassTimingWriteIdx];
	if (slot.passOpen)
	{
		// (a pass left open has no end timestamp: drop it, as waiting on an unwritten query never returns)
		slot.names.pop_back();
		slot.passOpen = false;
	}
	gpuPassTimingFrameOpen = false;
	if (slot.names.empty())
	{
		return;
	}
	slot.inFlight = true;
	gpuPassTimingWriteIdx = (gpuPassTimingWriteIdx + 1) % GPU_PASS_TIMING_SLOTS;
}

void VkRoot::pollGpuPassTimings()
{
	if (!gpuPassTimingQueryPool)
	{
		return;
	}
	std::vector<uint64_t> results;
	while (gpuPassTimingSlots[gpuPassTimingReadIdx].inFlight)
	{
		auto& slot = gpuPassTimingSlots[gpuPassTimingReadIdx];
		const uint32_t first = static_cast<uint32_t>(2 * GPU_PASS_TIMING_MAX_PASSES * gpuPassTimingReadIdx);
		const uint32_t count = static_cast<uint32_t>(2 * slot.names.size());
		// per query: its value, and its availability (non zero once the result has landed)
		results.assign(2 * count, 0);
		const vk::Result queryResult = dev.getQueryPoolResults(gpuPassTimingQueryPool, first, count,
			results.size() * sizeof(uint64_t), results.data(), 2 * sizeof(uint64_t),
			vk::QueryResultFlagBits::e64 | vk::QueryResultFlagBits::eWithAvailability, vkDynLoader);
		bool available = (queryResult == vk::Result::eSuccess);
		for (uint32_t q = 0; available && q < count; ++q)
		{
			available = results[2 * q + 1] != 0;
		}
		if (!available)
		{
			// drop very old measurements so a frame that was never submitted cannot wedge the ring
			if (frameNum > slot.frameNum + 64)
			{
				slot.inFlight = false;
				gpuPassTimingReadIdx = (gpuPassTimingReadIdx + 1) % GPU_PASS_TIMING_SLOTS;
				continue;
			}
			break;
		}
		gfx_api::context::GpuPassTimings timings;
		timings.frameNum = slot.frameNum;
		timings.names = slot.names;
		timings.durationsNs.reserve(slot.names.size());
		timings.startsNs.reserve(slot.names.size());
		const uint64_t firstTicks = results.empty() ? 0 : (results[0] & gpuTimestampMask);
		for (size_t i = 0; i < slot.names.size(); ++i)
		{
			const uint64_t beginTicks = results[4 * i] & gpuTimestampMask;
			const uint64_t endTicks = results[4 * i + 2] & gpuTimestampMask;
			const uint64_t deltaTicks = (endTicks - beginTicks) & gpuTimestampMask;
			timings.durationsNs.push_back(static_cast<uint64_t>(static_cast<double>(deltaTicks) * static_cast<double>(gpuTimestampPeriod)));
			const uint64_t sinceFirstTicks = (beginTicks - firstTicks) & gpuTimestampMask;
			timings.startsNs.push_back(static_cast<uint64_t>(static_cast<double>(sinceFirstTicks) * static_cast<double>(gpuTimestampPeriod)));
		}
		_lastGpuPassTimings = std::move(timings);
		slot.inFlight = false;
		gpuPassTimingReadIdx = (gpuPassTimingReadIdx + 1) % GPU_PASS_TIMING_SLOTS;
	}
}

bool VkRoot::supportsPresentationTiming() const
{
	return presentTimingMode != PresentTimingMode::None;
}

void VkRoot::logPresentTimingMode()
{
	static PresentTimingMode lastLogged = PresentTimingMode::None;
	static bool loggedOnce = false;
	if (loggedOnce && presentTimingMode == lastLogged)
	{
		return;
	}
	loggedOnce = true;
	lastLogged = presentTimingMode;
	switch (presentTimingMode)
	{
		case PresentTimingMode::PresentTimingEXT:
		{
#if WZ_VK_PRESENT_TIMING_EXT
			const char *stage = (presentTimingStage == VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_VISIBLE_BIT_EXT) ? "first pixel visible"
				: (presentTimingStage == VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT) ? "first pixel out" : "request dequeued";
			debug(LOG_INFO, "Presentation timing feedback: VK_EXT_present_timing (%s)", stage);
#endif
			break;
		}
		case PresentTimingMode::DisplayTimingGOOGLE:
			debug(LOG_INFO, "Presentation timing feedback: VK_GOOGLE_display_timing");
			break;
		case PresentTimingMode::None:
			debug(LOG_INFO, "Presentation timing feedback: not available (frame pacing uses measured times only)");
			break;
	}
}

#if WZ_VK_PRESENT_TIMING_EXT
static constexpr uint32_t kPresentTimingQueueSize = 16;  ///< result slots on the swapchain
static constexpr size_t kPresentTimingResultsMax = 256;  ///< results kept when nobody collects them

/// Whether the surface supports VK_EXT_present_timing with a stage that tells when frames reach the display.
/// If so, picks the stage and returns the swapchain create flags it needs.
bool VkRoot::queryPresentTimingSurfaceSupport(vk::SwapchainCreateFlagsKHR& flags)
{
	if (!vkDynLoader.vkGetPhysicalDeviceSurfaceCapabilities2KHR)
	{
		return false;
	}
	VkPhysicalDeviceSurfaceInfo2KHR surfaceInfo = {};
	surfaceInfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR;
	surfaceInfo.surface = static_cast<VkSurfaceKHR>(surface);
	VkSurfaceCapabilitiesPresentId2KHR presentId2Caps = {};
	presentId2Caps.sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_PRESENT_ID_2_KHR;
	VkPresentTimingSurfaceCapabilitiesEXT timingCaps = {};
	timingCaps.sType = VK_STRUCTURE_TYPE_PRESENT_TIMING_SURFACE_CAPABILITIES_EXT;
	timingCaps.pNext = &presentId2Caps;
	VkSurfaceCapabilities2KHR caps2 = {};
	caps2.sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR;
	caps2.pNext = &timingCaps;
	if (vkDynLoader.vkGetPhysicalDeviceSurfaceCapabilities2KHR(static_cast<VkPhysicalDevice>(physicalDevice), &surfaceInfo, &caps2) != VK_SUCCESS)
	{
		return false;
	}
	if (!timingCaps.presentTimingSupported || !presentId2Caps.presentId2Supported)
	{
		return false;
	}
	// The stage nearest the display.
	// QUEUE_OPERATIONS_END (always supported) only says when the GPU finished.
	presentTimingStage = 0;
	for (VkPresentStageFlagsEXT stage : {VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_VISIBLE_BIT_EXT, VK_PRESENT_STAGE_IMAGE_FIRST_PIXEL_OUT_BIT_EXT, VK_PRESENT_STAGE_REQUEST_DEQUEUED_BIT_EXT})
	{
		if (timingCaps.presentStageQueries & stage)
		{
			presentTimingStage = stage;
			break;
		}
	}
	if (presentTimingStage == 0)
	{
		return false;
	}
	flags = vk::SwapchainCreateFlagsKHR(VK_SWAPCHAIN_CREATE_PRESENT_TIMING_BIT_EXT | VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR);
	return true;
}

/// Allocates the result queue on the new swapchain and picks the time domain.
/// On success, switches presentTimingMode to VK_EXT_present_timing for this swapchain.
void VkRoot::setupPresentTimingSwapchain()
{
	if (!vkDynLoader.vkSetSwapchainPresentTimingQueueSizeEXT || !vkDynLoader.vkGetSwapchainTimeDomainPropertiesEXT
		|| !vkDynLoader.vkGetPastPresentationTimingEXT || !vkDynLoader.vkGetSwapchainTimingPropertiesEXT)
	{
		return;
	}
	const VkDevice device = static_cast<VkDevice>(dev);
	const VkSwapchainKHR chain = static_cast<VkSwapchainKHR>(swapchain);
	if (vkDynLoader.vkSetSwapchainPresentTimingQueueSizeEXT(device, chain, kPresentTimingQueueSize) != VK_SUCCESS)
	{
		debug(LOG_3D, "vkSetSwapchainPresentTimingQueueSizeEXT failed");
		return;
	}
	presentTimingQueueSize = kPresentTimingQueueSize;

	VkSwapchainTimeDomainPropertiesEXT domainProps = {};
	domainProps.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_TIME_DOMAIN_PROPERTIES_EXT;
	if (vkDynLoader.vkGetSwapchainTimeDomainPropertiesEXT(device, chain, &domainProps, nullptr) != VK_SUCCESS || domainProps.timeDomainCount == 0)
	{
		debug(LOG_3D, "vkGetSwapchainTimeDomainPropertiesEXT reported no time domains");
		return;
	}
	std::vector<VkTimeDomainKHR> domains(domainProps.timeDomainCount);
	std::vector<uint64_t> domainIds(domainProps.timeDomainCount);
	domainProps.pTimeDomains = domains.data();
	domainProps.pTimeDomainIds = domainIds.data();
	const VkResult result = vkDynLoader.vkGetSwapchainTimeDomainPropertiesEXT(device, chain, &domainProps, nullptr);
	if ((result != VK_SUCCESS && result != VK_INCOMPLETE) || domainProps.timeDomainCount == 0)
	{
		return;
	}
	// Only differences between reports are used, so any domain that stays the same will do.
	// Prefer the one shared by all stages of the swapchain.
	size_t chosen = 0;
	for (VkTimeDomainKHR preferred : {VK_TIME_DOMAIN_SWAPCHAIN_LOCAL_EXT, VK_TIME_DOMAIN_PRESENT_STAGE_LOCAL_EXT})
	{
		const auto it = std::find(domains.begin(), domains.begin() + domainProps.timeDomainCount, preferred);
		if (it != domains.begin() + domainProps.timeDomainCount)
		{
			chosen = static_cast<size_t>(it - domains.begin());
			break;
		}
	}
	presentTimingDomainId = domainIds[chosen];
	presentTimingMode = PresentTimingMode::PresentTimingEXT;
}

/// Reads the complete results into presentTimingResults, freeing their slots in the swapchain's result queue.
/// Called before every present.
void VkRoot::readPastPresentationTimingsEXT()
{
	if (presentTimingMode != PresentTimingMode::PresentTimingEXT || !swapchain || presentTimingOutstanding == 0)
	{
		return;
	}
	VkPastPresentationTimingInfoEXT info = {};
	info.sType = VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_INFO_EXT;
	info.swapchain = static_cast<VkSwapchainKHR>(swapchain);

	VkPastPresentationTimingEXT timings[kPresentTimingQueueSize];
	VkPresentStageTimeEXT stages[kPresentTimingQueueSize];
	for (int round = 0; round < 4; ++round)
	{
		for (uint32_t i = 0; i < kPresentTimingQueueSize; ++i)
		{
			timings[i] = {};
			timings[i].sType = VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_EXT;
			timings[i].presentStageCount = 1; // one stage is queried per present
			timings[i].pPresentStages = &stages[i];
			stages[i] = {};
		}
		VkPastPresentationTimingPropertiesEXT props = {};
		props.sType = VK_STRUCTURE_TYPE_PAST_PRESENTATION_TIMING_PROPERTIES_EXT;
		props.presentationTimingCount = kPresentTimingQueueSize;
		props.pPresentationTimings = timings;
		const VkResult result = vkDynLoader.vkGetPastPresentationTimingEXT(static_cast<VkDevice>(dev), &info, &props);
		if (result != VK_SUCCESS && result != VK_INCOMPLETE)
		{
			return;
		}
		presentTimingPropertiesCounter = props.timingPropertiesCounter;
		const uint32_t count = std::min(props.presentationTimingCount, kPresentTimingQueueSize);
		for (uint32_t i = 0; i < count; ++i)
		{
			const VkPastPresentationTimingEXT& timing = timings[i];
			if (!timing.reportComplete)
			{
				continue;
			}
			if (presentTimingOutstanding > 0)
			{
				--presentTimingOutstanding;
			}
			// A stage the present never reached (ex. a frame replaced before it was shown) reports 0
			if (timing.presentId == 0 || timing.timeDomainId != presentTimingDomainId || timing.presentStageCount == 0 || stages[i].time == 0)
			{
				continue;
			}
			if (presentTimingResults.size() >= kPresentTimingResultsMax)
			{
				presentTimingResults.erase(presentTimingResults.begin());
			}
			presentTimingResults.push_back(gfx_api::context::PresentationTiming{timing.presentId, stages[i].time});
		}
		if (result != VK_INCOMPLETE)
		{
			break;
		}
	}
}
#endif // WZ_VK_PRESENT_TIMING_EXT

void VkRoot::attachPresentTiming(vk::PresentInfoKHR& presentInfo, PresentTimingChain& chain)
{
	switch (presentTimingMode)
	{
		case PresentTimingMode::None:
			return;
		case PresentTimingMode::DisplayTimingGOOGLE:
			++presentIdCounter;
			// desiredPresentTime 0: present as soon as possible, as without the extension
			chain.timeGOOGLE = vk::PresentTimeGOOGLE(static_cast<uint32_t>(presentIdCounter), 0);
			chain.timesGOOGLE = vk::PresentTimesInfoGOOGLE(1, &chain.timeGOOGLE);
			chain.timesGOOGLE.setPNext(presentInfo.pNext);
			presentInfo.setPNext(&chain.timesGOOGLE);
			return;
		case PresentTimingMode::PresentTimingEXT:
		{
#if WZ_VK_PRESENT_TIMING_EXT
			// Read the completed results first, which frees their slots, and only ask for this present's timing if a
			// slot is left: presenting with a full result queue is an error
			readPastPresentationTimingsEXT();
			const bool query = presentTimingOutstanding < presentTimingQueueSize;
			chain.presentId = ++presentIdCounter;
			chain.presentId2 = {};
			chain.presentId2.sType = VK_STRUCTURE_TYPE_PRESENT_ID_2_KHR;
			chain.presentId2.pNext = presentInfo.pNext;
			chain.presentId2.swapchainCount = 1;
			chain.presentId2.pPresentIds = &chain.presentId;
			chain.timingInfo = {};
			chain.timingInfo.sType = VK_STRUCTURE_TYPE_PRESENT_TIMING_INFO_EXT;
			chain.timingInfo.targetTime = 0; // present as soon as possible, as without the extension
			chain.timingInfo.timeDomainId = presentTimingDomainId;
			chain.timingInfo.presentStageQueries = query ? presentTimingStage : 0;
			chain.timingsInfo = {};
			chain.timingsInfo.sType = VK_STRUCTURE_TYPE_PRESENT_TIMINGS_INFO_EXT;
			chain.timingsInfo.pNext = &chain.presentId2;
			chain.timingsInfo.swapchainCount = 1;
			chain.timingsInfo.pTimingInfos = &chain.timingInfo;
			presentInfo.setPNext(&chain.timingsInfo);
			if (query)
			{
				++presentTimingOutstanding;
			}
#endif
			return;
		}
	}
}

uint64_t VkRoot::lastPresentId() const
{
	return presentIdCounter;
}

void VkRoot::getPresentationTimings(std::vector<gfx_api::context::PresentationTiming>& out)
{
	if (!swapchain || !dev)
	{
		return;
	}
#if WZ_VK_PRESENT_TIMING_EXT
	if (presentTimingMode == PresentTimingMode::PresentTimingEXT)
	{
		readPastPresentationTimingsEXT();
		out.insert(out.end(), presentTimingResults.begin(), presentTimingResults.end());
		presentTimingResults.clear();
		return;
	}
#endif
	if (presentTimingMode != PresentTimingMode::DisplayTimingGOOGLE)
	{
		return;
	}
	uint32_t count = 0;
	vk::Result result = dev.getPastPresentationTimingGOOGLE(swapchain, &count, nullptr, vkDynLoader);
	if (result != vk::Result::eSuccess || count == 0)
	{
		return;
	}
	std::vector<vk::PastPresentationTimingGOOGLE> timings(count);
	result = dev.getPastPresentationTimingGOOGLE(swapchain, &count, timings.data(), vkDynLoader);
	if (result != vk::Result::eSuccess && result != vk::Result::eIncomplete)
	{
		return;
	}
	timings.resize(count);
	for (const auto& timing : timings)
	{
		// The presentation engine has the low 32 bits of the id, so restore the rest from the counter
		uint64_t id = (presentIdCounter & ~static_cast<uint64_t>(0xFFFFFFFFu)) | timing.presentID;
		if (id > presentIdCounter)
		{
			id -= static_cast<uint64_t>(1) << 32;
		}
		if (id == 0 || timing.actualPresentTime == 0)
		{
			continue;
		}
		out.push_back(gfx_api::context::PresentationTiming{id, timing.actualPresentTime});
	}
}

uint64_t VkRoot::refreshDurationNs()
{
	if (!swapchain || !dev)
	{
		return 0;
	}
#if WZ_VK_PRESENT_TIMING_EXT
	if (presentTimingMode == PresentTimingMode::PresentTimingEXT)
	{
		// Unknown until the first present on some platforms, and may change: re-query until known, and whenever the
		// results report a new timingPropertiesCounter
		if (refreshDurationSwapchain != swapchain || !refreshTimingKnown || refreshDurationCounter != presentTimingPropertiesCounter)
		{
			VkSwapchainTimingPropertiesEXT props = {};
			props.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_TIMING_PROPERTIES_EXT;
			uint64_t counter = 0;
			const VkResult result = vkDynLoader.vkGetSwapchainTimingPropertiesEXT(static_cast<VkDevice>(dev), static_cast<VkSwapchainKHR>(swapchain), &props, &counter);
			refreshTimingKnown = (result == VK_SUCCESS && props.refreshDuration != 0);
			// With variable refresh, refreshDuration is only the shortest possible interval
			const bool fixedRate = props.refreshInterval != UINT64_MAX;
			refreshDurationCachedNs = (refreshTimingKnown && fixedRate) ? props.refreshDuration : 0;
			refreshDurationCounter = presentTimingPropertiesCounter;
			refreshDurationSwapchain = swapchain;
		}
		return refreshDurationCachedNs;
	}
#endif
	if (presentTimingMode != PresentTimingMode::DisplayTimingGOOGLE)
	{
		return 0;
	}
	if (refreshDurationSwapchain != swapchain)
	{
		vk::RefreshCycleDurationGOOGLE duration;
		const vk::Result result = dev.getRefreshCycleDurationGOOGLE(swapchain, &duration, vkDynLoader);
		refreshDurationCachedNs = (result == vk::Result::eSuccess) ? duration.refreshDuration : 0;
		refreshDurationSwapchain = swapchain;
	}
	return refreshDurationCachedNs;
}

void VkRoot::disablePresentTimingEXT()
{
#if WZ_VK_PRESENT_TIMING_EXT
	hasPresentTimingEXT = false;
	if (presentTimingMode == PresentTimingMode::PresentTimingEXT)
	{
		presentTimingMode = hasDisplayTiming ? PresentTimingMode::DisplayTimingGOOGLE : PresentTimingMode::None;
		logPresentTimingMode();
	}
#endif
}

void VkRoot::pollGpuFrameTimings()
{
	if (!gpuTimingQueryPool)
	{
		return;
	}
	while (gpuTimingSlots[gpuTimingReadIdx].inFlight)
	{
		auto& slot = gpuTimingSlots[gpuTimingReadIdx];
		// per query pair: value and availability (non zero when the result has landed)
		uint64_t results[4] = {0, 0, 0, 0};
		const vk::Result queryResult = dev.getQueryPoolResults(
			gpuTimingQueryPool, static_cast<uint32_t>(2 * gpuTimingReadIdx), 2,
			sizeof(results), results, 2 * sizeof(uint64_t),
			vk::QueryResultFlagBits::e64 | vk::QueryResultFlagBits::eWithAvailability, vkDynLoader);
		const bool available = (queryResult == vk::Result::eSuccess) && results[1] != 0 && results[3] != 0;
		if (!available)
		{
			// drop very old measurements so a frame that was never submitted cannot wedge the ring
			if (frameNum > slot.frameNum + 64)
			{
				slot.inFlight = false;
				gpuTimingReadIdx = (gpuTimingReadIdx + 1) % GPU_TIMING_SLOTS;
				continue;
			}
			break;
		}
		const uint64_t beginTicks = results[0] & gpuTimestampMask;
		const uint64_t endTicks = results[2] & gpuTimestampMask;
		const uint64_t deltaTicks = (endTicks - beginTicks) & gpuTimestampMask;
		_lastGpuFrameTiming = gfx_api::context::GpuFrameTiming{
			slot.frameNum,
			static_cast<uint64_t>(static_cast<double>(deltaTicks) * static_cast<double>(gpuTimestampPeriod))};
		slot.inFlight = false;
		gpuTimingReadIdx = (gpuTimingReadIdx + 1) % GPU_TIMING_SLOTS;
	}
}

void VkRoot::writeGpuTimingBeginIfNeeded(vk::CommandBuffer cmdBuffer)
{
	if (!_gpuFrameTimingEnabled || !gpuTimingQueryPool || gpuTimingFrameOpen)
	{
		return;
	}
	auto& slot = gpuTimingSlots[gpuTimingWriteIdx];
	if (slot.inFlight)
	{
		// the ring is full, skip measuring this frame
		return;
	}
	const uint32_t firstQuery = static_cast<uint32_t>(2 * gpuTimingWriteIdx);
	cmdBuffer.resetQueryPool(gpuTimingQueryPool, firstQuery, 2, vkDynLoader);
	cmdBuffer.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, gpuTimingQueryPool, firstQuery, vkDynLoader);
	gpuTimingFrameOpen = true;
}

void VkRoot::writeGpuTimingEndIfOpen(vk::CommandBuffer cmdBuffer)
{
	if (!gpuTimingFrameOpen)
	{
		return;
	}
	auto& slot = gpuTimingSlots[gpuTimingWriteIdx];
	cmdBuffer.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, gpuTimingQueryPool,
		static_cast<uint32_t>(2 * gpuTimingWriteIdx + 1), vkDynLoader);
	slot.frameNum = frameNum;
	slot.inFlight = true;
	gpuTimingWriteIdx = (gpuTimingWriteIdx + 1) % GPU_TIMING_SLOTS;
	gpuTimingFrameOpen = false;
}

bool VkRoot::setSceneUpscalingMode(gfx_api::context::scene_upscaling_mode mode)
{
	if (mode == getSceneUpscalingMode())
	{
		return true;
	}
	gfx_api::context::setSceneUpscalingMode(mode);
	if (!dev || swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		// no surfaces exist yet, the mode applies when they are created
		return true;
	}
	invalidateWarmEntries();
	return syncPipelineSurfaces();
}

bool VkRoot::setSmaaEnabled(bool enabled)
{
	if (enabled == smaaEnabled())
	{
		return true;
	}
	gfx_api::context::setSmaaEnabled(enabled);
	if (!dev || swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		// no surfaces exist yet, the setting applies when they are created
		return true;
	}
	invalidateWarmEntries();
	return syncPipelineSurfaces();
}

bool VkRoot::floatSceneColorSupported() const
{
	if (!physicalDevice)
	{
		return false;
	}
	// Same candidates and feature checks as findSceneColorBufferFormat
	for (vk::Format format : { vk::Format::eB10G11R11UfloatPack32, vk::Format::eR16G16B16A16Sfloat })
	{
		if (checkFormatSupport(physicalDevice, format, vk::ImageTiling::eOptimal,
			vk::FormatFeatureFlags{vk::FormatFeatureFlagBits::eColorAttachment | vk::FormatFeatureFlagBits::eColorAttachmentBlend | vk::FormatFeatureFlagBits::eSampledImage},
			vkDynLoader))
		{
			return true;
		}
	}
	return false;
}

bool VkRoot::setHdrSceneEnabled(bool enabled)
{
	if (enabled == hdrSceneEnabled())
	{
		return true;
	}
	gfx_api::context::setHdrSceneEnabled(enabled);
	if (!dev || swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		// no surfaces exist yet, the setting applies when they are created
		return true;
	}
	// createSwapchain() picked the scene color format using the old setting
	sceneColorVkFormat = findSceneColorBufferFormat(physicalDevice, vkDynLoader, enabled);
	debug(LOG_3D, "Using scene color format: %s", to_string(sceneColorVkFormat).c_str());
	invalidateWarmEntries();
	return syncPipelineSurfaces();
}

bool VkRoot::setSceneEffectSurfaces(gfx_api::SceneEffectSurfaces cfg)
{
	cfg = normalizeSceneEffectSurfaces(cfg);
	if (storedSceneEffectSurfaces() == cfg)
	{
		return true;
	}
	storeSceneEffectSurfaces(cfg);
	if (!dev || swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		return true;
	}
	invalidateWarmEntries();
	return syncPipelineSurfaces();
}

bool VkRoot::setSceneDynamicResolution(bool enabled)
{
	if (enabled == sceneDynamicResolutionEnabled())
	{
		return true;
	}
	gfx_api::context::setSceneDynamicResolution(enabled);
	if (!dev || swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		return true;
	}
	invalidateWarmEntries();
	return syncPipelineSurfaces();
}

bool VkRoot::setSceneRenderScale(uint32_t scalePercent)
{
	const uint32_t oldScalePercent = getSceneRenderScalePercent();
	gfx_api::context::setSceneRenderScale(scalePercent);
	if (getSceneRenderScalePercent() == oldScalePercent)
	{
		return true;
	}
	if (!dev || swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		// no surfaces exist yet, the scale applies when they are created
		return true;
	}

	invalidateWarmEntries();
	if (!syncPipelineSurfaces())
	{
		debug(LOG_ERROR, "Failed to apply scene render scale %" PRIu32 "%% - restoring %" PRIu32 "%%", getSceneRenderScalePercent(), oldScalePercent);
		gfx_api::context::setSceneRenderScale(oldScalePercent);
		invalidateWarmEntries();
		if (!syncPipelineSurfaces())
		{
			debug(LOG_ERROR, "Failed to restore previous scene surfaces after sync failure");
		}
		return false;
	}
	return true;
}

size_t VkRoot::getDepthPassDimensions(size_t idx)
{
	return depthMapSize;
}

void VkRoot::set_polygon_offset(const float& factor, const float& units)
{
	// vkCmdSetDepthBias takes (constantFactor, clamp, slopeFactor) - the reverse
	// of this function's glPolygonOffset-style (factor, units) order
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->setDepthBias(units, (physDeviceFeatures.depthBiasClamp) ? 1.0f : 0.f, factor, vkDynLoader);
}

void VkRoot::set_ui_scissor(const optional<glm::vec4>& normalizedRect)
{
	if (!hasActivePass || _activePassExtent.width == 0 || _activePassExtent.height == 0)
	{
		return;
	}
	vk::Rect2D scissor = vk::Rect2D().setExtent(_activePassExtent);
	if (normalizedRect.has_value())
	{
		const glm::vec4 &rect = normalizedRect.value();
		const float width = static_cast<float>(_activePassExtent.width);
		const float height = static_cast<float>(_activePassExtent.height);
		const int32_t x0 = std::max(static_cast<int32_t>(std::floor(rect.x * width)), 0);
		const int32_t y0 = std::max(static_cast<int32_t>(std::floor(rect.y * height)), 0);
		const int32_t x1 = std::min(static_cast<int32_t>(std::ceil(rect.z * width)), static_cast<int32_t>(_activePassExtent.width));
		const int32_t y1 = std::min(static_cast<int32_t>(std::ceil(rect.w * height)), static_cast<int32_t>(_activePassExtent.height));
		scissor = vk::Rect2D(vk::Offset2D(x0, y0), vk::Extent2D(static_cast<uint32_t>(std::max(x1 - x0, 0)), static_cast<uint32_t>(std::max(y1 - y0, 0))));
	}
	const auto scissors = std::array<vk::Rect2D, 1> { scissor };
	buffering_mechanism::get_current_resources().currentDrawCmdBuffer()->setScissor(0, scissors, vkDynLoader);
}

void VkRoot::set_depth_range(const float& min, const float& max)
{
	_viewportMinDepth = min;
	_viewportMaxDepth = max;

	// Cache-only until a swapchain pass record callback applies it (see pie_Begin3DScene / pie_BeginInterface).
	if (!renderGraphExecuting() || !hasActivePass || !_activePassTargetsSwapchain)
	{
		return;
	}

	applyViewport(buffering_mechanism::get_current_resources().drawCmdBuffer(),
		swapchainSize.width, swapchainSize.height, min, max);
}

int32_t VkRoot::get_context_value(const gfx_api::context::context_value property)
{
	switch(property)
	{
		case gfx_api::context::context_value::MAX_TEXTURE_SIZE:
			return physDeviceProps.limits.maxImageDimension2D;
		case gfx_api::context::context_value::MAX_SAMPLES:
			// support MSAA: https://vulkan-tutorial.com/Multisampling
			return static_cast<std::underlying_type<vk::SampleCountFlagBits>::type>(getMaxUsableSampleCount(physDeviceProps));
		case gfx_api::context::context_value::MAX_ARRAY_TEXTURE_LAYERS:
			return physDeviceProps.limits.maxImageArrayLayers;
		case gfx_api::context::context_value::MAX_VERTEX_ATTRIBS:
			return physDeviceProps.limits.maxVertexInputAttributes;
		case gfx_api::context::context_value::MAX_VERTEX_OUTPUT_COMPONENTS:
			return std::min(physDeviceProps.limits.maxVertexOutputComponents, physDeviceProps.limits.maxFragmentInputComponents);
		case gfx_api::context::context_value::MAX_TESS_GEN_LEVEL:
			return (physDeviceFeatures.tessellationShader) ? static_cast<int32_t>(physDeviceProps.limits.maxTessellationGenerationLevel) : 0;
	}
	debug(LOG_FATAL, "Unsupported property");
	return 0;
}

static bool shouldTreatAsDedicatedGPU(const vk::PhysicalDeviceProperties &physicalDeviceProperties)
{
	if (physicalDeviceProperties.deviceType == vk::PhysicalDeviceType::eDiscreteGpu)
	{
		return true;
	}
	else if (physicalDeviceProperties.vendorID == 4203) // Apple GPU
	{
		return true;
	}

	return false;
}

uint64_t VkRoot::get_estimated_vram_mb(bool dedicatedOnly)
{
	optional<uint32_t> largestDeviceLocalMemoryHeap = getVKLargestDeviceLocalMemoryHeapIndex(memprops);
	ASSERT_OR_RETURN(0, largestDeviceLocalMemoryHeap.has_value(), "Couldn't find the largest device local memory heap?");
	auto largestDeviceLocalMemoryHeapSize = memprops.memoryHeaps[largestDeviceLocalMemoryHeap.value()].size;

	if (dedicatedOnly && !shouldTreatAsDedicatedGPU(physDeviceProps))
	{
		return 0;
	}

	return static_cast<uint64_t>(largestDeviceLocalMemoryHeapSize / 1048576);
}

// DEBUG-handling

// MARK: Debug labels (VK_EXT_debug_utils)
//
// Within a frame, labels go into the draw command buffer.
// Scenes, which span many frames, and markers issued outside the frame's draw recording go on the queue.

void VkRoot::initDebugLabelSupport()
{
	debugCmdLabelsEnabled = debugUtilsExtEnabled
		&& vkDynLoader.vkCmdBeginDebugUtilsLabelEXT != nullptr
		&& vkDynLoader.vkCmdEndDebugUtilsLabelEXT != nullptr
		&& vkDynLoader.vkCmdInsertDebugUtilsLabelEXT != nullptr;
	debugQueueLabelsEnabled = debugUtilsExtEnabled
		&& vkDynLoader.vkQueueBeginDebugUtilsLabelEXT != nullptr
		&& vkDynLoader.vkQueueEndDebugUtilsLabelEXT != nullptr
		&& vkDynLoader.vkQueueInsertDebugUtilsLabelEXT != nullptr;
	queueDebugLabelDepth = 0;
	debug(LOG_3D, "Debug labels: command buffer: %s, queue: %s",
		debugCmdLabelsEnabled ? "yes" : "no", debugQueueLabelsEnabled ? "yes" : "no");
}

void VkRoot::closeQueueDebugLabels()
{
	if (debugQueueLabelsEnabled && graphicsQueue)
	{
		for (; queueDebugLabelDepth > 0; --queueDebugLabelDepth)
		{
			graphicsQueue.endDebugUtilsLabelEXT(vkDynLoader);
		}
	}
	queueDebugLabelDepth = 0;
}

bool VkRoot::drawCmdBufferRecording() const
{
	return buffering_mechanism::isInitialized() && buffering_mechanism::get_current_resources().drawCmdBufferBegun;
}

void VkRoot::debugStringMarker(const char *str)
{
	if (str == nullptr)
	{
		return;
	}
	if (renderGraphExecuting() && !hasActivePass)
	{
		// The graph executor's marker for a batch's first pass (the render pass region that follows has its name)
		return;
	}
	if (debugCmdLabelsEnabled && drawCmdBufferRecording())
	{
		buffering_mechanism::get_current_resources().insertDrawCmdDebugLabel(str);
	}
	else if (debugQueueLabelsEnabled && graphicsQueue)
	{
		// (between queue submissions, so before the current frame's work)
		graphicsQueue.insertDebugUtilsLabelEXT(vk::DebugUtilsLabelEXT().setPLabelName(str), vkDynLoader);
	}
}

void VkRoot::debugSceneBegin(const char *descr)
{
	if (!debugQueueLabelsEnabled || !graphicsQueue)
	{
		return;
	}
	graphicsQueue.beginDebugUtilsLabelEXT(vk::DebugUtilsLabelEXT().setPLabelName((descr != nullptr) ? descr : ""), vkDynLoader);
	++queueDebugLabelDepth;
}

void VkRoot::debugSceneEnd(const char *descr)
{
	if (!debugQueueLabelsEnabled || !graphicsQueue || queueDebugLabelDepth == 0)
	{
		return;
	}
	graphicsQueue.endDebugUtilsLabelEXT(vkDynLoader);
	--queueDebugLabelDepth;
}

// MARK: Performance sample (debugPerf*)
//
// As in the GL backend, a perf point only times GPU work recorded between its begin and end
// (points outside the frame's draw recording read 0).

bool VkRoot::debugPerfAvailable()
{
	return hasGpuTimestampSupport && static_cast<bool>(dev);
}

bool VkRoot::debugPerfStart(size_t sample)
{
	if (!debugPerfAvailable())
	{
		return false;
	}
	if (perfSample.armed)
	{
		return true; // already sampling
	}
	if (!perfQueryPool)
	{
		try {
			perfQueryPool = dev.createQueryPool(
				vk::QueryPoolCreateInfo()
					.setQueryType(vk::QueryType::eTimestamp)
					.setQueryCount(2 * PERF_SAMPLE_QUERY_PAIRS)
				, nullptr, vkDynLoader);
		}
		catch (const vk::SystemError& e)
		{
			debug(LOG_ERROR, "Failed to create performance sample query pool: %s", e.what());
			return false;
		}
	}
	perfSample = PerfSample();
	perfSample.armed = true;

	char text[80];
	ssprintf(text, "Starting performance sample %02zu", sample);
	debugStringMarker(text);
	return true;
}

void VkRoot::debugPerfStop()
{
	// The pool is kept until shutdown, as a stopped sample's query reset may still be in flight
	perfSample = PerfSample();
}

bool VkRoot::perfSamplePrepareWrite()
{
	if (!perfSample.armed || !perfQueryPool || !_screenFrameOpen || !drawCmdBufferRecording())
	{
		return false;
	}
	if (perfSample.queriesReset)
	{
		// One frame per sample
		return perfSample.frameNum == frameNum && !perfSample.submitted;
	}
	if (perfLastResetFrameNum.has_value() && perfLastResetFrameNum.value() == frameNum)
	{
		// A sample restarted within this frame waits for the next one (its reset would follow the old timestamps)
		return false;
	}
	// The reset must be outside a render pass instance, so it goes into the copy stream,
	// which is submitted ahead of this frame's draw command buffer
	// (vkCmdResetQueryPool is ordered before later query commands in submission order)
	transferRecorder().cmd().resetQueryPool(perfQueryPool, 0, 2 * PERF_SAMPLE_QUERY_PAIRS, vkDynLoader);
	perfSample.queriesReset = true;
	perfSample.frameNum = frameNum;
	perfLastResetFrameNum = frameNum;
	return true;
}

void VkRoot::perfSamplePassBegin(vk::CommandBuffer cmdBuffer, const std::string& name)
{
	perfSample.passOpen = false;
	if (perfSample.passNames.size() >= PERF_SAMPLE_MAX_PASSES || !perfSamplePrepareWrite())
	{
		return;
	}
	const uint32_t pair = static_cast<uint32_t>(PERF_COUNT + perfSample.passNames.size());
	cmdBuffer.writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe, perfQueryPool, 2 * pair, vkDynLoader);
	perfSample.passNames.push_back(name);
	perfSample.passComplete.push_back(false);
	perfSample.passOpen = true;
}

void VkRoot::perfSamplePassEnd(vk::CommandBuffer cmdBuffer)
{
	if (!perfSample.passOpen)
	{
		return;
	}
	perfSample.passOpen = false;
	if (!perfSamplePrepareWrite())
	{
		return;
	}
	const uint32_t pair = static_cast<uint32_t>(PERF_COUNT + perfSample.passNames.size() - 1);
	cmdBuffer.writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe, perfQueryPool, 2 * pair + 1, vkDynLoader);
	perfSample.passComplete.back() = true;
}

void VkRoot::perfSampleReadResults()
{
	if (perfSample.resultsRead)
	{
		return;
	}
	perfSample.resultsRead = true;
	if (!perfSample.queriesReset)
	{
		debug(LOG_INFO, "Performance sample: no GPU work was recorded while it was running");
		return;
	}
	if (!perfSample.submitted)
	{
		debug(LOG_INFO, "Performance sample: the sampled frame was not drawn, so it has no GPU timings");
		return;
	}

	// NOTE: only read pairs that were both written, as waiting on an unwritten query never returns
	const auto readPairNs = [this](uint32_t pair, uint64_t& outNs) -> bool {
		uint64_t ticks[2] = {0, 0};
		const vk::Result result = dev.getQueryPoolResults(perfQueryPool, 2 * pair, 2, sizeof(ticks), ticks, sizeof(uint64_t),
			vk::QueryResultFlagBits::e64 | vk::QueryResultFlagBits::eWait, vkDynLoader);
		if (result != vk::Result::eSuccess)
		{
			debug(LOG_ERROR, "Performance sample: reading GPU timestamps failed: %s", vk::to_string(result).c_str());
			return false;
		}
		const uint64_t deltaTicks = ((ticks[1] & gpuTimestampMask) - (ticks[0] & gpuTimestampMask)) & gpuTimestampMask;
		outNs = static_cast<uint64_t>(static_cast<double>(deltaTicks) * static_cast<double>(gpuTimestampPeriod));
		return true;
	};

	for (size_t pp = 0; pp < perfSample.pointState.size(); ++pp)
	{
		if (perfSample.pointState[pp] == PerfPointState::Complete && !readPairNs(static_cast<uint32_t>(pp), perfSample.pointNs[pp]))
		{
			return;
		}
	}

	double totalMs = 0.0;
	size_t timedPasses = 0;
	debug(LOG_INFO, "Performance sample: GPU time per render pass (frame %zu):", perfSample.frameNum);
	for (size_t i = 0; i < perfSample.passNames.size(); ++i)
	{
		uint64_t ns = 0;
		if (!perfSample.passComplete[i])
		{
			debug(LOG_INFO, "  %10s  %s", "(not timed)", perfSample.passNames[i].c_str());
			continue;
		}
		if (!readPairNs(static_cast<uint32_t>(PERF_COUNT + i), ns))
		{
			return;
		}
		const double ms = static_cast<double>(ns) / 1e6;
		totalMs += ms;
		++timedPasses;
		debug(LOG_INFO, "  %7.3f ms  %s", ms, perfSample.passNames[i].c_str());
	}
	debug(LOG_INFO, "  %7.3f ms  total of %zu render passes%s", totalMs, timedPasses,
		(perfSample.passNames.size() >= PERF_SAMPLE_MAX_PASSES) ? " (limit reached: later passes not timed)" : "");
}

void VkRoot::destroyPerfQueryPool()
{
	if (perfQueryPool && dev)
	{
		dev.destroyQueryPool(perfQueryPool, nullptr, vkDynLoader);
	}
	perfQueryPool = vk::QueryPool();
	perfSample = PerfSample();
	perfLastResetFrameNum = nullopt;
}

void VkRoot::debugPerfBegin(PERF_POINT pp, const char *descr)
{
	// Each perf point is also a label region, as in the GL backend
	if (debugCmdLabelsEnabled && drawCmdBufferRecording())
	{
		buffering_mechanism::get_current_resources().beginDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::User, descr);
	}
	const size_t point = static_cast<size_t>(pp);
	if (point >= perfSample.pointState.size() || perfSample.pointState[point] != PerfPointState::NotWritten || !perfSamplePrepareWrite())
	{
		// Only a point's first occurrence in the frame is timed (its queries can't be rewritten without a reset)
		return;
	}
	buffering_mechanism::get_current_resources().drawCmdBuffer().writeTimestamp(vk::PipelineStageFlagBits::eTopOfPipe,
		perfQueryPool, static_cast<uint32_t>(2 * point), vkDynLoader);
	perfSample.pointState[point] = PerfPointState::BeginWritten;
}

void VkRoot::debugPerfEnd(PERF_POINT pp)
{
	if (debugCmdLabelsEnabled && drawCmdBufferRecording())
	{
		buffering_mechanism::get_current_resources().endDrawCmdDebugLabel(perFrameResources_t::DebugLabelKind::User);
	}
	const size_t point = static_cast<size_t>(pp);
	if (point >= perfSample.pointState.size() || perfSample.pointState[point] != PerfPointState::BeginWritten || !perfSamplePrepareWrite())
	{
		return;
	}
	buffering_mechanism::get_current_resources().drawCmdBuffer().writeTimestamp(vk::PipelineStageFlagBits::eBottomOfPipe,
		perfQueryPool, static_cast<uint32_t>(2 * point + 1), vkDynLoader);
	perfSample.pointState[point] = PerfPointState::Complete;
}

uint64_t VkRoot::debugGetPerfValue(PERF_POINT pp)
{
	const size_t point = static_cast<size_t>(pp);
	if (point >= perfSample.pointNs.size())
	{
		return 0;
	}
	perfSampleReadResults();
	return perfSample.pointNs[point];
}

std::map<std::string, std::string> VkRoot::getBackendGameInfo()
{
	std::map<std::string, std::string> backendGameInfo;
	backendGameInfo["vulkan_vendor"] = std::to_string(physDeviceProps.vendorID);
	backendGameInfo["vulkan_deviceID"] = std::to_string(physDeviceProps.deviceID);
	backendGameInfo["vulkan_deviceType"] = to_string(physDeviceProps.deviceType);
	backendGameInfo["vulkan_deviceName"] = static_cast<const char*>(physDeviceProps.deviceName);
	backendGameInfo["vulkan_apiversion"] = VkhInfo::vulkan_apiversion_to_string(physDeviceProps.apiVersion);
	backendGameInfo["vulkan_driverversion"] = std::to_string(physDeviceProps.driverVersion);
	return backendGameInfo;
}

const std::string& VkRoot::getFormattedRendererInfoString() const
{
	return formattedRendererInfoString;
}

std::string VkRoot::calculateFormattedRendererInfoString() const
{
	return std::string("Vulkan ") + VkhInfo::vulkan_apiversion_to_string(physDeviceProps.apiVersion) + " (" + static_cast<const char*>(physDeviceProps.deviceName) + ")";
}

gfx_api::BackendInfoForDisplay VkRoot::getBackendInfoForDisplay()
{
	gfx_api::BackendInfoForDisplay info;
	info.backend = "Vulkan";
	info.version = std::to_string(VK_VERSION_MAJOR(physDeviceProps.apiVersion)) + "." + std::to_string(VK_VERSION_MINOR(physDeviceProps.apiVersion));
	info.renderer = static_cast<const char*>(physDeviceProps.deviceName);
	info.estimatedVRAMinMiB = get_estimated_vram_mb(false);
	return info;
}

bool VkRoot::getScreenshot(std::function<void (std::unique_ptr<CapturedFrame>)> callback)
{
	if (!callback)
	{
		return false;
	}
	if (!_swapchainSupportsScreenshotReadback)
	{
		debug(LOG_3D, "getScreenshot: swapchain lacks TRANSFER_SRC support");
		return false;
	}

	auto& frameResources = buffering_mechanism::get_current_resources();
	if (!frameResources.swapchainImageAcquired)
	{
		debug(LOG_3D, "getScreenshot: no swapchain image acquired");
		return false;
	}
	if (!_frameLayoutTracker.swapchainTouchedThisFrame())
	{
		debug(LOG_3D, "getScreenshot: swapchain not written this frame");
		return false;
	}
	if (swapchainSize.width == 0 || swapchainSize.height == 0)
	{
		return false;
	}
	if (currentSwapchainIndex >= swapchainImages.size())
	{
		return false;
	}

	return _screenshotReadback.requestCapture(
		std::move(callback),
		allocator,
		swapchainSize,
		surfaceFormat.format,
		currentSwapchainIndex,
		static_cast<uint32_t>(buffering_mechanism::get_current_frame_num()));
}

const size_t& VkRoot::current_FrameNum() const
{
	return frameNum;
}

bool VkRoot::supportsMipLodBias() const
{
	// the bias is delivered to shaders as a uniform
	return true;
}

bool VkRoot::supports2DTextureArrays() const
{
	return true;
}

bool VkRoot::supportsIntVertexAttributes() const
{
	return true;
}

size_t VkRoot::maxFramesInFlight() const
{
	return MAX_FRAMES_IN_FLIGHT;
}

gfx_api::lighting_constants VkRoot::getShadowConstants()
{
	return shadowConstants;
}

bool VkRoot::setShadowConstants(gfx_api::lighting_constants newValues)
{
	if (shadowConstants == newValues)
	{
		return true;
	}

	shadowConstants = newValues;

	// Must rebuild any shaders that used these values
	for (auto& pipelineInfo : createdPipelines)
	{
		const size_t numRenderPasses = std::min(pipelineInfo.renderPassPSO.size(), renderPasses.size());
		for (size_t renderPassId = 0; renderPassId < numRenderPasses; ++renderPassId)
		{
			auto pipeline = pipelineInfo.renderPassPSO[renderPassId];
			if (pipeline == nullptr)
			{
				continue;
			}

			auto& renderPass = renderPasses[renderPassId];

			ASSERT(pipeline->renderpass_compat, "Pipeline has no associated renderpass compat structure");
			if (pipeline->hasSpecializationConstant_ShadowConstants || pipeline->hasSpecializationConstant_PointLightConstants)
			{
				buffering_mechanism::get_current_resources().pso_to_delete.emplace_back(pipeline);
				pipelineInfo.renderPassPSO[renderPassId] = new VkPSO(dev, physDeviceProps.limits, pipelineInfo.createInfo, renderPass.rp, renderPass.rp_compat_info, renderPass.msaaSamples, vkDynLoader, *this);
			}
		}
	}

	for (auto& entry : createdComputePipelines)
	{
		if (entry.pso == nullptr || entry.createInfo == nullptr)
		{
			continue;
		}
		if (gfx_api::shader_catalog(entry.createInfo->shader_mode).spec_constants == 0)
		{
			continue;
		}
		retireComputePSO(entry.pso);
		entry.pso = new VkComputePSO(dev, physDeviceProps.limits, *entry.createInfo, vkDynLoader, *this);
	}

	return true;
}

bool VkRoot::debugRecompileAllPipelines()
{
	for (auto& pipelineInfo : createdPipelines)
	{
		const size_t numRenderPasses = std::min(pipelineInfo.renderPassPSO.size(), renderPasses.size());
		for (size_t renderPassId = 0; renderPassId < numRenderPasses; ++renderPassId)
		{
			auto pipeline = pipelineInfo.renderPassPSO[renderPassId];
			if (pipeline == nullptr)
			{
				continue;
			}

			auto& renderPass = renderPasses[renderPassId];

			ASSERT(pipeline->renderpass_compat, "Pipeline has no associated renderpass compat structure");
			buffering_mechanism::get_current_resources().pso_to_delete.emplace_back(pipeline);
			pipelineInfo.renderPassPSO[renderPassId] = new VkPSO(dev, physDeviceProps.limits, pipelineInfo.createInfo, renderPass.rp, renderPass.rp_compat_info, renderPass.msaaSamples, vkDynLoader, *this);
		}
	}
	for (auto& entry : createdComputePipelines)
	{
		if (entry.pso == nullptr || entry.createInfo == nullptr)
		{
			continue;
		}
		retireComputePSO(entry.pso);
		entry.pso = new VkComputePSO(dev, physDeviceProps.limits, *entry.createInfo, vkDynLoader, *this);
	}
	return true;
}

#endif // defined(WZ_VULKAN_ENABLED)
