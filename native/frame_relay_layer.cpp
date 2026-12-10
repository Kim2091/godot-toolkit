// A Vulkan layer for the Linux editor's Windows renderer worker.
//
// Remix Plus's runtime is a Windows d3d9.dll, so on Linux its worker runs under
// Wine. Wine gives a Windows program no way to hand a Vulkan image to a Linux
// process: its frames would have to leave as file descriptors, which only the
// host side of the process can reach. This layer is that host side. The Vulkan
// loader Wine uses loads it into the worker process, below Wine's own Vulkan
// translation, where it sees the real device.
//
// On the first device with a swapchain it creates the image and the two
// semaphores of EditorSharedFrame (shared_frame.h), exactly as the native
// runtime's remixapi_EditorConfigureSharedFrame does, and sends their file
// descriptors to the editor's frame channel. At a present for which the worker
// asked for a frame (the counters in <socket>.frames) it copies the presented
// image into the shared image: the copy waits on "released" (the editor is done
// with the previous frame) and signals "ready".
//
// It is enabled by the editor only, for the worker it starts:
//   VK_INSTANCE_LAYERS=VK_LAYER_OPENTOOLKIT_frame_relay, VK_ADD_LAYER_PATH=<folder of the manifest>
//   OPENTOOLKIT_FRAME_CHANNEL=<Unix socket the editor listens on>
//   OPENTOOLKIT_FRAME_SIZE=<width>x<height>
// The result is written beside the socket as <socket>.status: "ok", or the
// reason there is no shared frame. OPENTOOLKIT_FRAME_RELAY_LOG=1 reports the
// cost of the copies on stderr.
#include "shared_frame.h"
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
constexpr const char* layer_name = "VK_LAYER_OPENTOOLKIT_frame_relay";

struct InstanceData {
  VkInstance instance = VK_NULL_HANDLE;
  PFN_vkGetInstanceProcAddr next = nullptr;
  PFN_vkDestroyInstance destroy = nullptr;
  PFN_vkEnumerateDeviceExtensionProperties extensions = nullptr;
  PFN_vkGetPhysicalDeviceMemoryProperties memory_properties = nullptr;
  PFN_vkGetPhysicalDeviceProperties2 properties2 = nullptr;
  PFN_vkGetPhysicalDeviceQueueFamilyProperties queue_families = nullptr;
};

struct Swapchain {
  VkFormat format = VK_FORMAT_UNDEFINED;
  VkExtent2D extent{};
  std::vector<VkImage> images;
};

// The shared image, its semaphores and what a copy needs.
struct Relay {
  bool active = false;
  bool written = false;
  bool frames_warned = false;
  uint32_t width = 0, height = 0;
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkSemaphore ready = VK_NULL_HANDLE, released = VK_NULL_HANDLE, presentable = VK_NULL_HANDLE;
  VkCommandPool pool = VK_NULL_HANDLE;
  uint32_t pool_family = UINT32_MAX;
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
  uint64_t frames = 0;
  double record_ms = 0, wait_ms = 0;
  // "<channel>.frames": the worker's count of frames it asked for (8 bytes), then this layer's count of frames it
  // copied (8 bytes). A present is copied only when the worker asked for one more frame than was copied, so the
  // editor's waits on "ready" and the signals here stay paired whatever the runtime presents by itself.
  int counters = -1;
  uint64_t copied = 0;
};

struct DeviceData {
  VkDevice device = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  InstanceData* instance = nullptr;
  PFN_vkGetDeviceProcAddr next = nullptr;
  PFN_vkSetDeviceLoaderData set_loader_data = nullptr;
  std::mutex mutex;
  std::unordered_map<VkQueue, uint32_t> queues;
  std::unordered_map<VkSwapchainKHR, Swapchain> swapchains;
  Relay relay;
#define RELAY_DEVICE_FUNCTIONS(X) \
  X(DestroyDevice) X(GetDeviceQueue) X(GetDeviceQueue2) X(CreateSwapchainKHR) X(DestroySwapchainKHR) \
  X(GetSwapchainImagesKHR) X(QueuePresentKHR) X(QueueSubmit) X(DeviceWaitIdle) X(CreateImage) X(DestroyImage) \
  X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindImageMemory) X(CreateSemaphore) \
  X(DestroySemaphore) X(GetMemoryFdKHR) X(GetSemaphoreFdKHR) X(CreateCommandPool) X(DestroyCommandPool) \
  X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) X(ResetCommandBuffer) \
  X(CmdPipelineBarrier) X(CmdBlitImage) X(CmdCopyImage) X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences)
#define X(name) PFN_vk##name name = nullptr;
  RELAY_DEVICE_FUNCTIONS(X)
#undef X
};

std::mutex g_mutex;
std::unordered_map<void*, InstanceData*> g_instances;
std::unordered_map<void*, DeviceData*> g_devices;
// One worker shares one frame: the first device with a swapchain takes it.
std::atomic<bool> g_claimed{false};

// Dispatchable handles start with a pointer to the loader's dispatch table: an
// instance and its physical devices share one, a device and its queues another.
void* key(const void* handle) { return *reinterpret_cast<void* const*>(handle); }
InstanceData* instance_of(const void* handle) {
  std::lock_guard lock(g_mutex);
  const auto found = g_instances.find(key(handle));
  return found == g_instances.end() ? nullptr : found->second;
}
DeviceData* device_of(const void* handle) {
  std::lock_guard lock(g_mutex);
  const auto found = g_devices.find(key(handle));
  return found == g_devices.end() ? nullptr : found->second;
}
bool logging() {
  static const bool enabled = [] { const char* value = getenv("OPENTOOLKIT_FRAME_RELAY_LOG"); return value && *value && *value != '0'; }();
  return enabled;
}
// OPENTOOLKIT_FRAME_RELAY_LOG=2: one line per present and per swapchain, to find a present that went missing.
bool tracing() {
  static const bool enabled = [] { const char* value = getenv("OPENTOOLKIT_FRAME_RELAY_LOG"); return value && *value == '2'; }();
  return enabled;
}
double clock_seconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
double milliseconds(std::chrono::steady_clock::time_point since) {
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - since).count();
}
void write_status(const std::string& text) {
  const char* channel = getenv("OPENTOOLKIT_FRAME_CHANNEL");
  if (!channel || !*channel) return;
  // Written under another name first, so the worker never reads half of it.
  const auto path = std::string(channel) + ".status", partial = path + ".part";
  if (FILE* file = fopen(partial.c_str(), "w")) {
    fputs(text.c_str(), file); fputc('\n', file); fclose(file);
    rename(partial.c_str(), path.c_str());
  }
  if (text != "ok" || logging()) fprintf(stderr, "Frame relay: %s\n", text.c_str());
}

bool send_frame(const char* channel, const EditorSharedFrame& frame, std::string& error) {
  sockaddr_un address{}; address.sun_family = AF_UNIX;
  if (strlen(channel) >= sizeof(address.sun_path)) { error = "the frame channel path is too long"; return false; }
  strcpy(address.sun_path, channel);
  const int connection = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (connection < 0) { error = "could not create the frame channel socket"; return false; }
  bool sent = false;
  if (connect(connection, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) error = "could not connect to the editor's frame channel";
  else {
    auto copy = frame;
    iovec payload{&copy, sizeof(copy)};
    alignas(cmsghdr) char control[CMSG_SPACE(3 * sizeof(int))]{};
    msghdr message{}; message.msg_iov = &payload; message.msg_iovlen = 1;
    message.msg_control = control; message.msg_controllen = sizeof(control);
    auto* header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET; header->cmsg_type = SCM_RIGHTS; header->cmsg_len = CMSG_LEN(3 * sizeof(int));
    const int descriptors[]{frame.memory_fd, frame.ready_fd, frame.released_fd};
    memcpy(CMSG_DATA(header), descriptors, sizeof(descriptors));
    sent = sendmsg(connection, &message, MSG_NOSIGNAL) == ssize_t(sizeof(copy));
    if (!sent) error = "could not send the frame handles to the editor";
  }
  close(connection);
  return sent;
}

void destroy_relay(DeviceData& d) {
  auto& r = d.relay;
  if (r.fence) d.DestroyFence(d.device, r.fence, nullptr);
  if (r.pool) d.DestroyCommandPool(d.device, r.pool, nullptr);
  for (auto semaphore : {r.ready, r.released, r.presentable}) if (semaphore) d.DestroySemaphore(d.device, semaphore, nullptr);
  if (r.image) d.DestroyImage(d.device, r.image, nullptr);
  if (r.memory) d.FreeMemory(d.device, r.memory, nullptr);
  if (r.counters >= 0) close(r.counters);
  r = Relay{};
}

// Creates what remixapi_EditorConfigureSharedFrame creates in the native runtime
// (patches/remix-editor-frame.patch) and sends it to the editor.
void create_relay(DeviceData& d) {
  const char* channel = getenv("OPENTOOLKIT_FRAME_CHANNEL");
  const char* size = getenv("OPENTOOLKIT_FRAME_SIZE");
  if (!channel || !*channel) return;
  if (g_claimed.exchange(true)) return;
  auto& r = d.relay;
  EditorSharedFrame frame;
  std::string error;
  const auto fail = [&](const std::string& reason) {
    for (int fd : {frame.memory_fd, frame.ready_fd, frame.released_fd}) if (fd >= 0) close(fd);
    destroy_relay(d);
    write_status(reason);
  };
  if (!size || sscanf(size, "%ux%u", &r.width, &r.height) != 2 || r.width < 16 || r.height < 16 || r.width > 8192 || r.height > 8192)
    return fail("OPENTOOLKIT_FRAME_SIZE must be <width>x<height>");
  if (!d.GetMemoryFdKHR || !d.GetSemaphoreFdKHR) return fail("this GPU driver cannot share Vulkan memory and semaphores as file descriptors");
  VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
  external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
  VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; image.pNext = &external;
  image.imageType = VK_IMAGE_TYPE_2D; image.format = VK_FORMAT_R8G8B8A8_UNORM;
  image.extent = {r.width, r.height, 1}; image.mipLevels = 1; image.arrayLayers = 1;
  image.samples = VK_SAMPLE_COUNT_1_BIT; image.tiling = VK_IMAGE_TILING_OPTIMAL;
  // The editor imports the memory with these exact parameters (gpu_bridge.cpp).
  image.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (d.CreateImage(d.device, &image, nullptr, &r.image) != VK_SUCCESS) return fail("could not create the shared image");
  VkMemoryRequirements requirements; d.GetImageMemoryRequirements(d.device, r.image, &requirements);
  VkPhysicalDeviceMemoryProperties memory; d.instance->memory_properties(d.physical, &memory);
  frame.memory_type = UINT32_MAX;
  for (uint32_t i = 0; i < memory.memoryTypeCount; ++i)
    if ((requirements.memoryTypeBits & (1u << i)) && (memory.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) { frame.memory_type = i; break; }
  if (frame.memory_type == UINT32_MAX) return fail("no GPU memory type fits the shared image");
  frame.allocation_size = requirements.size;
  VkExportMemoryAllocateInfo exported{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO};
  exported.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
  VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO}; dedicated.pNext = &exported; dedicated.image = r.image;
  VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocation.pNext = &dedicated; allocation.allocationSize = requirements.size; allocation.memoryTypeIndex = frame.memory_type;
  if (d.AllocateMemory(d.device, &allocation, nullptr, &r.memory) != VK_SUCCESS || d.BindImageMemory(d.device, r.image, r.memory, 0) != VK_SUCCESS)
    return fail("could not allocate the shared image");
  VkExportSemaphoreCreateInfo exported_semaphore{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
  exported_semaphore.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
  VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}; semaphore.pNext = &exported_semaphore;
  VkSemaphoreCreateInfo local{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  if (d.CreateSemaphore(d.device, &semaphore, nullptr, &r.ready) != VK_SUCCESS || d.CreateSemaphore(d.device, &semaphore, nullptr, &r.released) != VK_SUCCESS ||
      d.CreateSemaphore(d.device, &local, nullptr, &r.presentable) != VK_SUCCESS)
    return fail("could not create the frame semaphores");
  VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  if (d.CreateFence(d.device, &fence, nullptr, &r.fence) != VK_SUCCESS) return fail("could not create the copy fence");
  VkMemoryGetFdInfoKHR memory_info{VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR};
  memory_info.memory = r.memory; memory_info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
  VkSemaphoreGetFdInfoKHR semaphore_info{VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR};
  semaphore_info.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
  if (d.GetMemoryFdKHR(d.device, &memory_info, &frame.memory_fd) != VK_SUCCESS) return fail("could not export the shared image");
  semaphore_info.semaphore = r.ready;
  if (d.GetSemaphoreFdKHR(d.device, &semaphore_info, &frame.ready_fd) != VK_SUCCESS) return fail("could not export the ready semaphore");
  semaphore_info.semaphore = r.released;
  if (d.GetSemaphoreFdKHR(d.device, &semaphore_info, &frame.released_fd) != VK_SUCCESS) return fail("could not export the released semaphore");
  VkPhysicalDeviceIDProperties identity{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
  VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2}; properties.pNext = &identity;
  d.instance->properties2(d.physical, &properties);
  memcpy(frame.device_uuid, identity.deviceUUID, sizeof(frame.device_uuid));
  frame.width = r.width; frame.height = r.height;
  if (!send_frame(channel, frame, error)) return fail(error);
  // The editor holds its own copies now.
  for (int fd : {frame.memory_fd, frame.ready_fd, frame.released_fd}) close(fd);
  const auto counters = std::string(channel) + ".frames";
  r.counters = open(counters.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  const uint64_t zeros[2]{};
  if (r.counters < 0 || pwrite(r.counters, zeros, sizeof(zeros), 0) != sizeof(zeros)) return fail("could not create the frame counter file");
  r.active = true;
  write_status("ok");
}

// A blit into R8G8B8A8_UNORM keeps the presented values only from formats that
// store them the same way: from an sRGB format it decodes them, and the
// viewport comes out too dark. R8G8B8A8_SRGB of the same size is copied instead.
bool decoded_by_blit(VkFormat format) {
  switch (format) {
    case VK_FORMAT_B8G8R8A8_SRGB: case VK_FORMAT_A8B8G8R8_SRGB_PACK32: case VK_FORMAT_R8G8B8A8_SRGB: return true;
    default: return false;
  }
}

// The worker reads the reason from the status file when its frames stop being copied.
void stop_relay(DeviceData& d, const char* reason) {
  d.relay.active = false;
  write_status(std::string("stopped: ") + reason);
}

// The frame the worker asked for and that is not copied yet, or 0.
uint64_t frame_wanted(const Relay& r) {
  uint64_t requested = 0;
  if (r.counters < 0 || pread(r.counters, &requested, sizeof(requested), 0) != sizeof(requested)) return 0;
  return requested > r.copied ? requested : 0;
}

// Records and submits the copy of a presented image. On success the present
// waits on relay.presentable instead of the application's semaphores.
bool copy_frame(DeviceData& d, VkQueue queue, const VkPresentInfoKHR& present, uint64_t wanted) {
  auto& r = d.relay;
  const auto started = std::chrono::steady_clock::now();
  const auto swapchain = d.swapchains.find(present.pSwapchains[0]);
  const auto family = d.queues.find(queue);
  if (swapchain == d.swapchains.end() || present.pImageIndices[0] >= swapchain->second.images.size()) { stop_relay(d, "unknown swapchain"); return false; }
  if (family == d.queues.end()) { stop_relay(d, "unknown present queue"); return false; }
  if (r.pool_family != family->second) {
    if (r.pool) d.DestroyCommandPool(d.device, r.pool, nullptr);
    r.pool = VK_NULL_HANDLE; r.commands = VK_NULL_HANDLE; r.pool_family = UINT32_MAX;
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pool.queueFamilyIndex = family->second;
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocate.commandBufferCount = 1;
    if (d.CreateCommandPool(d.device, &pool, nullptr, &r.pool) != VK_SUCCESS) { stop_relay(d, "could not create a command pool"); return false; }
    allocate.commandPool = r.pool;
    if (d.AllocateCommandBuffers(d.device, &allocate, &r.commands) != VK_SUCCESS) { stop_relay(d, "could not allocate a command buffer"); return false; }
    // A dispatchable handle a layer creates needs the loader's dispatch table.
    if (d.set_loader_data) d.set_loader_data(d.device, r.commands);
    else *reinterpret_cast<void**>(r.commands) = key(d.device);
    r.pool_family = family->second;
  }
  const VkImage source = swapchain->second.images[present.pImageIndices[0]];
  const VkExtent2D extent = swapchain->second.extent;
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  d.ResetCommandBuffer(r.commands, 0);
  d.BeginCommandBuffer(r.commands, &begin);
  VkImageMemoryBarrier barriers[2]{};
  auto& from = barriers[0]; auto& to = barriers[1];
  from.sType = to.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  from.subresourceRange = to.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  from.image = source; from.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; from.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  from.srcQueueFamilyIndex = from.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  from.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  // The shared image stays in the general layout. After the first frame the
  // editor has it: acquire it, and hand it back after the copy.
  to.image = r.image; to.oldLayout = r.written ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_UNDEFINED; to.newLayout = VK_IMAGE_LAYOUT_GENERAL;
  to.srcQueueFamilyIndex = r.written ? VK_QUEUE_FAMILY_EXTERNAL : VK_QUEUE_FAMILY_IGNORED;
  to.dstQueueFamilyIndex = r.written ? family->second : VK_QUEUE_FAMILY_IGNORED;
  to.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  d.CmdPipelineBarrier(r.commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);
  const VkImageSubresourceLayers layers{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  const bool same_bytes = swapchain->second.format == VK_FORMAT_R8G8B8A8_SRGB && extent.width == r.width && extent.height == r.height;
  if (!same_bytes && decoded_by_blit(swapchain->second.format) && !r.frames_warned) {
    r.frames_warned = true;
    fprintf(stderr, "Frame relay: the runtime presents in an sRGB format (%d); the viewport shows it darker than it is\n", int(swapchain->second.format));
  }
  if (same_bytes) {
    // The same bytes, kept encoded.
    VkImageCopy region{}; region.srcSubresource = region.dstSubresource = layers; region.extent = {r.width, r.height, 1};
    d.CmdCopyImage(r.commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
  } else {
    VkImageBlit region{}; region.srcSubresource = region.dstSubresource = layers;
    region.srcOffsets[1] = {int32_t(extent.width), int32_t(extent.height), 1};
    region.dstOffsets[1] = {int32_t(r.width), int32_t(r.height), 1};
    d.CmdBlitImage(r.commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r.image, VK_IMAGE_LAYOUT_GENERAL, 1, &region,
      extent.width == r.width && extent.height == r.height ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
  }
  from.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; from.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  from.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT; from.dstAccessMask = 0;
  to.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
  to.srcQueueFamilyIndex = family->second; to.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
  to.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; to.dstAccessMask = 0;
  d.CmdPipelineBarrier(r.commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 2, barriers);
  d.EndCommandBuffer(r.commands);
  std::vector<VkSemaphore> waits(present.pWaitSemaphores, present.pWaitSemaphores + present.waitSemaphoreCount);
  if (r.written) waits.push_back(r.released);
  const std::vector<VkPipelineStageFlags> stages(waits.size(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
  const VkSemaphore signals[]{r.ready, r.presentable};
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.waitSemaphoreCount = uint32_t(waits.size()); submit.pWaitSemaphores = waits.data(); submit.pWaitDstStageMask = stages.data();
  submit.commandBufferCount = 1; submit.pCommandBuffers = &r.commands;
  submit.signalSemaphoreCount = 2; submit.pSignalSemaphores = signals;
  if (d.QueueSubmit(queue, 1, &submit, r.fence) != VK_SUCCESS) { stop_relay(d, "could not submit the frame copy"); return false; }
  r.written = true;
  const auto submitted = std::chrono::steady_clock::now();
  // The worker reports a frame only once "ready" is signaled, as the native
  // runtime does: a worker that dies never leaves the editor waiting on the GPU.
  // The editor asks for a frame only after it released the last one, so this
  // returns as soon as the GPU has drawn and copied the frame.
  const auto waited = d.WaitForFences(d.device, 1, &r.fence, VK_TRUE, 30ull * 1000 * 1000 * 1000);
  if (waited != VK_SUCCESS) stop_relay(d, "the frame copy did not finish; the editor did not release the previous frame");
  else {
    d.ResetFences(d.device, 1, &r.fence);
    r.copied = wanted;
    if (pwrite(r.counters, &r.copied, sizeof(r.copied), sizeof(uint64_t)) != sizeof(r.copied)) stop_relay(d, "could not write the frame counter");
  }
  if (logging()) {
    r.record_ms += std::chrono::duration<double, std::milli>(submitted - started).count(); r.wait_ms += milliseconds(submitted);
    if (++r.frames % 100 == 0) {
      fprintf(stderr, "Frame relay: %llu frames, %ux%u from %ux%u, record and submit %.3f ms, wait for the GPU %.3f ms (averages of the last 100)\n",
        static_cast<unsigned long long>(r.frames), r.width, r.height, extent.width, extent.height, r.record_ms / 100, r.wait_ms / 100);
      r.record_ms = r.wait_ms = 0;
    }
  }
  return true;
}

VKAPI_ATTR VkResult VKAPI_CALL relay_QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* present) {
  auto* d = device_of(queue);
  std::lock_guard lock(d->mutex);
  VkPresentInfoKHR patched = *present;
  static uint64_t presents = 0;
  const uint64_t number = ++presents;
  if (tracing()) fprintf(stderr, "Frame relay trace %.3f: present %llu begins (relay %s, %u swapchains)\n", clock_seconds(),
    static_cast<unsigned long long>(number), d->relay.active ? "on" : "off", present->swapchainCount);
  const uint64_t wanted = d->relay.active && present->swapchainCount >= 1 ? frame_wanted(d->relay) : 0;
  const bool copied = wanted && copy_frame(*d, queue, *present, wanted);
  if (copied) { patched.waitSemaphoreCount = 1; patched.pWaitSemaphores = &d->relay.presentable; }
  const auto result = d->QueuePresentKHR(queue, &patched);
  if (tracing()) fprintf(stderr, "Frame relay trace %.3f: present %llu %s, result %d\n", clock_seconds(),
    static_cast<unsigned long long>(number), copied ? "copied" : wanted ? "not copied" : "not asked for", int(result));
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL relay_CreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* info, const VkAllocationCallbacks* allocator, VkSwapchainKHR* swapchain) {
  auto* d = device_of(device);
  VkSwapchainCreateInfoKHR patched = *info;
  // The copy reads the presented image.
  if (d->relay.active) patched.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  auto result = d->CreateSwapchainKHR(device, &patched, allocator, swapchain);
  if (result != VK_SUCCESS && patched.imageUsage != info->imageUsage) {
    result = d->CreateSwapchainKHR(device, info, allocator, swapchain);
    if (result == VK_SUCCESS) { std::lock_guard lock(d->mutex); stop_relay(*d, "the swapchain's images cannot be copied"); }
  }
  if (result != VK_SUCCESS) return result;
  Swapchain entry; entry.format = info->imageFormat; entry.extent = info->imageExtent;
  uint32_t count = 0;
  if (d->GetSwapchainImagesKHR(device, *swapchain, &count, nullptr) == VK_SUCCESS) {
    entry.images.resize(count);
    if (d->GetSwapchainImagesKHR(device, *swapchain, &count, entry.images.data()) != VK_SUCCESS) entry.images.clear();
  }
  if (tracing()) fprintf(stderr, "Frame relay trace %.3f: swapchain created, %ux%u, format %d, %zu images\n", clock_seconds(),
    entry.extent.width, entry.extent.height, int(entry.format), entry.images.size());
  std::lock_guard lock(d->mutex);
  d->swapchains[*swapchain] = std::move(entry);
  return result;
}

VKAPI_ATTR void VKAPI_CALL relay_DestroySwapchainKHR(VkDevice device, VkSwapchainKHR swapchain, const VkAllocationCallbacks* allocator) {
  auto* d = device_of(device);
  { std::lock_guard lock(d->mutex); d->swapchains.erase(swapchain); }
  d->DestroySwapchainKHR(device, swapchain, allocator);
}

VKAPI_ATTR void VKAPI_CALL relay_GetDeviceQueue(VkDevice device, uint32_t family, uint32_t index, VkQueue* queue) {
  auto* d = device_of(device);
  d->GetDeviceQueue(device, family, index, queue);
  if (*queue) { std::lock_guard lock(d->mutex); d->queues[*queue] = family; }
}

VKAPI_ATTR void VKAPI_CALL relay_GetDeviceQueue2(VkDevice device, const VkDeviceQueueInfo2* info, VkQueue* queue) {
  auto* d = device_of(device);
  d->GetDeviceQueue2(device, info, queue);
  if (*queue) { std::lock_guard lock(d->mutex); d->queues[*queue] = info->queueFamilyIndex; }
}

VKAPI_ATTR void VKAPI_CALL relay_DestroyDevice(VkDevice device, const VkAllocationCallbacks* allocator) {
  DeviceData* d = nullptr;
  {
    std::lock_guard lock(g_mutex);
    const auto found = g_devices.find(key(device));
    if (found == g_devices.end()) return;
    d = found->second; g_devices.erase(found);
  }
  if (d->relay.image) { d->DeviceWaitIdle(device); destroy_relay(*d); }
  d->DestroyDevice(device, allocator);
  delete d;
}

template <typename Info> Info* layer_info(const void* chain, VkStructureType type, VkLayerFunction function) {
  for (auto* item = static_cast<const VkBaseInStructure*>(chain); item; item = item->pNext) {
    auto* info = reinterpret_cast<const Info*>(item);
    if (item->sType == type && info->function == function) return const_cast<Info*>(info);
  }
  return nullptr;
}

VKAPI_ATTR VkResult VKAPI_CALL relay_CreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info, const VkAllocationCallbacks* allocator, VkDevice* device) {
  auto* instance = instance_of(physical);
  auto* link = layer_info<VkLayerDeviceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO, VK_LAYER_LINK_INFO);
  if (!instance || !link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
  const auto next_instance = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  const auto next_device = link->u.pLayerInfo->pfnNextGetDeviceProcAddr;
  link->u.pLayerInfo = link->u.pLayerInfo->pNext;
  const auto create = reinterpret_cast<PFN_vkCreateDevice>(next_instance(instance->instance, "vkCreateDevice"));
  if (!create) return VK_ERROR_INITIALIZATION_FAILED;
  const auto enabled = [&](const char* name) {
    for (uint32_t i = 0; i < info->enabledExtensionCount; ++i) if (!strcmp(info->ppEnabledExtensionNames[i], name)) return true;
    return false;
  };
  // The shared frame needs two extensions the Windows runtime never asks for.
  const char* channel = getenv("OPENTOOLKIT_FRAME_CHANNEL");
  const bool wanted = channel && *channel && !g_claimed && enabled(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
  std::vector<const char*> names(info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);
  if (wanted) {
    uint32_t count = 0;
    instance->extensions(physical, nullptr, &count, nullptr);
    std::vector<VkExtensionProperties> available(count);
    instance->extensions(physical, nullptr, &count, available.data());
    for (const char* name : {VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME}) {
      bool found = false;
      for (uint32_t i = 0; i < count; ++i) found = found || !strcmp(available[i].extensionName, name);
      if (found && !enabled(name)) names.push_back(name);
    }
  }
  VkDeviceCreateInfo patched = *info;
  patched.enabledExtensionCount = uint32_t(names.size()); patched.ppEnabledExtensionNames = names.data();
  auto result = create(physical, &patched, allocator, device);
  if (result != VK_SUCCESS) return result;
  auto* d = new DeviceData;
  d->device = *device; d->physical = physical; d->instance = instance; d->next = next_device;
  if (auto* callback = layer_info<VkLayerDeviceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO, VK_LOADER_DATA_CALLBACK))
    d->set_loader_data = callback->u.pfnSetDeviceLoaderData;
#define X(name) d->name = reinterpret_cast<PFN_vk##name>(next_device(*device, "vk" #name));
  RELAY_DEVICE_FUNCTIONS(X)
#undef X
  { std::lock_guard lock(g_mutex); g_devices[key(*device)] = d; }
  if (wanted) create_relay(*d);
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL relay_CreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* allocator, VkInstance* instance) {
  auto* link = layer_info<VkLayerInstanceCreateInfo>(info->pNext, VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO, VK_LAYER_LINK_INFO);
  if (!link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
  const auto next = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  link->u.pLayerInfo = link->u.pLayerInfo->pNext;
  const auto create = reinterpret_cast<PFN_vkCreateInstance>(next(VK_NULL_HANDLE, "vkCreateInstance"));
  if (!create) return VK_ERROR_INITIALIZATION_FAILED;
  const auto result = create(info, allocator, instance);
  if (result != VK_SUCCESS) return result;
  auto* data = new InstanceData;
  data->instance = *instance; data->next = next;
  data->destroy = reinterpret_cast<PFN_vkDestroyInstance>(next(*instance, "vkDestroyInstance"));
  data->extensions = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(next(*instance, "vkEnumerateDeviceExtensionProperties"));
  data->memory_properties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(next(*instance, "vkGetPhysicalDeviceMemoryProperties"));
  data->queue_families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(next(*instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
  data->properties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(next(*instance, "vkGetPhysicalDeviceProperties2"));
  if (!data->properties2) data->properties2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(next(*instance, "vkGetPhysicalDeviceProperties2KHR"));
  std::lock_guard lock(g_mutex);
  g_instances[key(*instance)] = data;
  return result;
}

VKAPI_ATTR void VKAPI_CALL relay_DestroyInstance(VkInstance instance, const VkAllocationCallbacks* allocator) {
  InstanceData* data = nullptr;
  {
    std::lock_guard lock(g_mutex);
    const auto found = g_instances.find(key(instance));
    if (found == g_instances.end()) return;
    data = found->second; g_instances.erase(found);
  }
  data->destroy(instance, allocator);
  delete data;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL relay_GetDeviceProcAddr(VkDevice device, const char* name);
PFN_vkVoidFunction device_function(const char* name) {
#define INTERCEPT(function) if (!strcmp(name, "vk" #function)) return reinterpret_cast<PFN_vkVoidFunction>(relay_##function);
  INTERCEPT(GetDeviceProcAddr) INTERCEPT(DestroyDevice) INTERCEPT(GetDeviceQueue) INTERCEPT(GetDeviceQueue2)
  INTERCEPT(CreateSwapchainKHR) INTERCEPT(DestroySwapchainKHR) INTERCEPT(QueuePresentKHR)
  return nullptr;
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL relay_GetDeviceProcAddr(VkDevice device, const char* name) {
  if (auto function = device_function(name)) return function;
  auto* d = device_of(device);
  return d ? d->next(device, name) : nullptr;
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL relay_GetInstanceProcAddr(VkInstance instance, const char* name) {
  INTERCEPT(GetInstanceProcAddr) INTERCEPT(CreateInstance) INTERCEPT(DestroyInstance) INTERCEPT(CreateDevice)
#undef INTERCEPT
  if (auto function = device_function(name)) return function;
  auto* data = instance ? instance_of(instance) : nullptr;
  return data ? data->next(instance, name) : nullptr;
}
}

extern "C" {
__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char* name) {
  return relay_GetInstanceProcAddr(instance, name);
}
__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char* name) {
  return relay_GetDeviceProcAddr(device, name);
}
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* version) {
  if (!version || version->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) return VK_ERROR_INITIALIZATION_FAILED;
  if (version->loaderLayerInterfaceVersion > 2) version->loaderLayerInterfaceVersion = 2;
  version->pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
  version->pfnGetDeviceProcAddr = vkGetDeviceProcAddr;
  version->pfnGetPhysicalDeviceProcAddr = nullptr;
  return VK_SUCCESS;
}
}
