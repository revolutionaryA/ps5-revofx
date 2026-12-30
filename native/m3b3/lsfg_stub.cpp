// SPDX-FileCopyrightText: Copyright 2026 RevoFX contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// RevoFX pure 30fps FSR4 build (REVO_QUALITY_ONLY=1, G6_FSR4_F4=1, G6_FSR4_FG=0, G6_FSR4_LSFG=0, G6_ZEROCOPY=0):
// Minimal link-time stub replacing the 13 unused third_party/lsfg-vk translation units in vk.bin.
// In FSR4-only builds g_backend is always nullptr and LSFG / Lossless.dll are never initialized; only dead-code
// references in shared .inc files require these symbols to resolve at PIE link time.

#include "g6_build_config.h"
#include "lsfg_backend.h"
#include "lossless_dll.h"

namespace lsfg
{
class LsfgChain
{
};
class LsfgShaders
{
};
class LsfgImage
{
};

// ---- lsfg_vk.h minimal definitions ----
const char* VkResultName(VkResult)
{
	return "VK_RESULT";
}

void Device::Fail(const std::string& what, VkResult) const
{
	if (error.empty())
		error = what;
}

void DestroyImageView(VkDevice, VkImageView) {}
void DestroySampler(VkDevice, VkSampler) {}
void DestroyShaderModule(VkDevice, VkShaderModule) {}
void DestroyDescriptorSetLayout(VkDevice, VkDescriptorSetLayout) {}
void DestroyPipelineLayout(VkDevice, VkPipelineLayout) {}
void DestroyPipeline(VkDevice, VkPipeline) {}
void DestroyDescriptorPool(VkDevice, VkDescriptorPool) {}

Image& Image::operator=(Image&& other) noexcept
{
	if (this != &other)
	{
		Reset();
		allocator = std::exchange(other.allocator, VmaAllocator{VK_NULL_HANDLE});
		image = std::exchange(other.image, VkImage{VK_NULL_HANDLE});
		allocation = std::exchange(other.allocation, VmaAllocation{VK_NULL_HANDLE});
	}
	return *this;
}

void Image::Reset()
{
	image = VK_NULL_HANDLE;
	allocation = VK_NULL_HANDLE;
}

Buffer& Buffer::operator=(Buffer&& other) noexcept
{
	if (this != &other)
	{
		Reset();
		allocator = std::exchange(other.allocator, VmaAllocator{VK_NULL_HANDLE});
		buffer = std::exchange(other.buffer, VkBuffer{VK_NULL_HANDLE});
		allocation = std::exchange(other.allocation, VmaAllocation{VK_NULL_HANDLE});
		mapped = std::exchange(other.mapped, nullptr);
		size = std::exchange(other.size, VkDeviceSize{0});
	}
	return *this;
}

void Buffer::Reset()
{
	buffer = VK_NULL_HANDLE;
	allocation = VK_NULL_HANDLE;
	mapped = nullptr;
	size = 0;
}

void Buffer::Flush() const {}

// ---- lossless_dll.h minimal definitions ----
const char* LosslessStatusText(LosslessStatus)
{
	return "LSFG stripped in RevoFX pure 30fps FSR4 build";
}

std::vector<u32> PerformanceShaderIds()
{
	return {};
}

std::string FindLosslessDll(const std::string&)
{
	return {};
}

LosslessStatus ParseShaderModules(std::span<const u8>, ShaderModules&)
{
	return LosslessStatus::NotInstalled;
}

LosslessStatus LoadShaderModules(const std::string&, ShaderModules&, u64* out_size)
{
	if (out_size)
		*out_size = 0;
	return LosslessStatus::NotInstalled;
}

std::string FindLosslessDllAny(const std::string&, const std::string&)
{
	return {};
}

bool ShadersFromCache()
{
	return false;
}

// ---- lsfg_backend.h minimal definitions (patched by host + multigen + mvfg) ----
Backend::Backend() = default;
Backend::~Backend() = default;

bool Backend::Create(VkPhysicalDevice, VkDevice, VmaAllocator, const ShaderModules&, u32, u32, VkFormat, f32,
	std::string& error, int)
{
	error = "LSFG stripped in RevoFX pure 30fps FSR4 build";
	return false;
}

void Backend::Destroy()
{
	m_chain.reset();
	m_output.reset();
	for (auto& set : m_outs)
		for (auto& o : set)
			o.reset();
	m_shaders.reset();
	m_width = 0;
	m_height = 0;
	m_count = 0;
}

VkImage Backend::FrameImage() const
{
	return VK_NULL_HANDLE;
}

VkImage Backend::FrameImage(u32) const
{
	return VK_NULL_HANDLE;
}

VkImage Backend::OutputImage() const
{
	return VK_NULL_HANDLE;
}

void* Backend::FrameMapped() const
{
	return nullptr;
}

void* Backend::OutputMapped() const
{
	return nullptr;
}

const LsfgImage* Backend::Out(u32, u32) const
{
	return nullptr;
}

VkImage Backend::OutputImage(u32, u32) const
{
	return VK_NULL_HANDLE;
}

void* Backend::OutputMapped(u32, u32) const
{
	return nullptr;
}

#if defined(G6_MVFG) && G6_MVFG
VkImageView Backend::FrameView(u64) const
{
	return VK_NULL_HANDLE;
}

VkImageView Backend::OutputView(u32, u32) const
{
	return VK_NULL_HANDLE;
}

void* Backend::FrameMappedAt(u64) const
{
	return nullptr;
}
#endif

bool Backend::Record(VkCommandBuffer)
{
	return false;
}

bool Backend::Record(VkCommandBuffer, u32, u32)
{
	return false;
}
} // namespace lsfg
